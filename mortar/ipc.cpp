#include "ipc.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <fcntl.h>
#ifdef __linux__
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#include <linux/unix_diag.h>
#include <sys/sysmacros.h>
#endif
#include <limits>
#include <stdexcept>
#include <system_error>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#ifdef __FreeBSD__
#include <sys/wait.h>
#include <signal.h>
#endif
#include <unistd.h>

namespace mortar {
namespace {
[[noreturn]] void fail(const char* operation) {
    throw std::system_error(errno, std::generic_category(), operation);
}

enum class Association { unknown, match, mismatch };

#ifdef __linux__
Association listener_matches(int listener, const struct stat& path) {
    struct stat sock {};
    if (fstat(listener, &sock) < 0 || sock.st_ino == 0 ||
        sock.st_ino > std::numeric_limits<std::uint32_t>::max() ||
        path.st_ino > std::numeric_limits<std::uint32_t>::max() ||
        major(path.st_dev) >= (1U << 12) || minor(path.st_dev) >= (1U << 20)) return Association::unknown;
    const auto device = (major(path.st_dev) << 20) | minor(path.st_dev);
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_SOCK_DIAG);
    if (fd < 0) return Association::unknown;
    struct Request { nlmsghdr header; unix_diag_req query; } request {};
    request.header.nlmsg_len = sizeof(request);
    request.header.nlmsg_type = SOCK_DIAG_BY_FAMILY;
    request.header.nlmsg_flags = NLM_F_REQUEST;
    request.header.nlmsg_seq = 1;
    request.query.sdiag_family = AF_UNIX;
    request.query.udiag_ino = static_cast<std::uint32_t>(sock.st_ino);
    request.query.udiag_show = UDIAG_SHOW_VFS;
    request.query.udiag_cookie[0] = request.query.udiag_cookie[1] = ~0U;
    sockaddr_nl kernel {};
    kernel.nl_family = AF_NETLINK;
    Association result = Association::unknown;
    if (sendto(fd, &request, sizeof(request), 0, reinterpret_cast<sockaddr*>(&kernel), sizeof(kernel)) == sizeof(request)) {
        pollfd ready {fd, POLLIN, 0};
        if (poll(&ready, 1, 1000) == 1 && ready.revents == POLLIN) {
            alignas(nlmsghdr) std::array<char, 4096> buffer {};
            sockaddr_nl sender {};
            iovec iov {buffer.data(), buffer.size()};
            msghdr message {};
            message.msg_name = &sender;
            message.msg_namelen = sizeof(sender);
            message.msg_iov = &iov;
            message.msg_iovlen = 1;
            auto length = recvmsg(fd, &message, 0);
            if (length >= static_cast<ssize_t>(NLMSG_LENGTH(sizeof(unix_diag_msg))) &&
                !(message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) && message.msg_namelen == sizeof(sender) &&
                sender.nl_family == AF_NETLINK && sender.nl_pid == 0 && sender.nl_groups == 0) {
                auto* header = reinterpret_cast<const nlmsghdr*>(buffer.data());
                if (header->nlmsg_len == static_cast<std::size_t>(length) &&
                    header->nlmsg_type == SOCK_DIAG_BY_FAMILY && header->nlmsg_seq == 1 &&
                    !(header->nlmsg_flags & (NLM_F_MULTI | NLM_F_DUMP_INTR))) {
                    auto* diag = reinterpret_cast<const unix_diag_msg*>(NLMSG_DATA(header));
                    std::size_t offset = NLMSG_LENGTH(sizeof(*diag));
                    bool found = false, matches = false, valid = diag->udiag_family == AF_UNIX &&
                        diag->udiag_type == SOCK_STREAM && diag->udiag_ino == request.query.udiag_ino;
                    while (valid && offset < header->nlmsg_len) {
                        if (header->nlmsg_len - offset < sizeof(nlattr)) { valid = false; break; }
                        nlattr attr {};
                        std::memcpy(&attr, buffer.data() + offset, sizeof(attr));
                        if (attr.nla_len < sizeof(attr) || attr.nla_len > header->nlmsg_len - offset ||
                            static_cast<std::size_t>(NLA_ALIGN(attr.nla_len)) > header->nlmsg_len - offset) { valid = false; break; }
                        if (attr.nla_type == UNIX_DIAG_VFS) {
                            unix_diag_vfs vfs {};
                            if (found || attr.nla_len != sizeof(attr) + sizeof(vfs)) { valid = false; break; }
                            std::memcpy(&vfs, buffer.data() + offset + sizeof(attr), sizeof(vfs));
                            found = true;
                            matches = vfs.udiag_vfs_ino == path.st_ino && vfs.udiag_vfs_dev == device;
                        }
                        offset += NLA_ALIGN(attr.nla_len);
                    }
                    if (valid && offset == header->nlmsg_len)
                        result = found && matches ? Association::match : Association::mismatch;
                }
            }
        }
    }
    close(fd);
    return result;
}
#else
Association listener_matches(int, const struct stat&) { return Association::unknown; }
#endif
}

Ipc::Ipc(const std::string& path) : path_(path) {
    const auto separator = path_.rfind('/');
    if (path_.empty() || path_[0] != '/' || separator == std::string::npos ||
        separator + 1 == path_.size() || path_.find('\0') != std::string::npos)
        throw std::runtime_error("IPC path must be absolute and name a socket");
    directory_ = separator == 0 ? "/" : path_.substr(0, separator);
    name_ = path_.substr(separator + 1);
    if (name_ == "." || name_ == "..") throw std::runtime_error("invalid IPC socket name");
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    if (path_.size() >= sizeof(address.sun_path)) throw std::runtime_error("IPC path too long");
    struct stat st {};
    std::string staging;
    int stage = -1;
    bool bound = false;
    bool published = false;
    try {
        dir_ = open(directory_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (dir_ < 0) fail("open IPC directory");
        if (fstat(dir_, &st) < 0) fail("stat IPC directory");
        if (!S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077) != 0)
            throw std::runtime_error("IPC directory must be private and owned by the current user");
        staging = directory_ + "/.mortar-XXXXXX";
        if (!mkdtemp(staging.data())) fail("create IPC staging directory");
        stage = open(staging.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (stage < 0) fail("open IPC staging directory");
#ifdef __FreeBSD__
        std::string staged_path = "socket";
#else
        std::string staged_path = "/proc/self/fd/" + std::to_string(stage) + "/socket";
#endif
        std::memcpy(address.sun_path, staged_path.c_str(), staged_path.size() + 1);
        listener_ = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (listener_ < 0) fail("socket");
#ifdef __FreeBSD__
        if (bindat(stage, listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) fail("bind");
#else
        if (bind(listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) fail("bind");
#endif
        bound = true;
        if (fstatat(stage, "socket", &st, AT_SYMLINK_NOFOLLOW) < 0) fail("stat socket");
        socket_inode_ = st.st_ino;
        if (listen(listener_, 32) < 0) fail("listen");
        if (linkat(stage, "socket", dir_, name_.c_str(), 0) < 0) fail("publish socket");
        published = true;
        if (unlinkat(stage, "socket", 0) < 0) fail("unlink staged socket");
        bound = false;
        if (rmdir(staging.c_str()) < 0) fail("remove IPC staging directory");
        close(stage);
        stage = -1;
        staging.clear();
    } catch (...) {
        if (bound) unlinkat(stage, "socket", 0);
        if (stage >= 0) close(stage);
        if (!staging.empty()) rmdir(staging.c_str());
        if (listener_ >= 0) close(listener_);
        if (dir_ >= 0) {
            if (published && fstatat(dir_, name_.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 &&
                S_ISSOCK(st.st_mode) && st.st_ino == socket_inode_) unlinkat(dir_, name_.c_str(), 0);
            close(dir_);
        }
        throw;
    }
}

Ipc::Handoff Ipc::handoff() const {
    struct stat st {};
    if (fstatat(dir_, name_.c_str(), &st, AT_SYMLINK_NOFOLLOW) < 0) fail("stat IPC socket");
    if (!S_ISSOCK(st.st_mode) || st.st_uid != geteuid() || st.st_ino != socket_inode_)
        throw std::runtime_error("IPC socket was replaced");
    int fd = fcntl(listener_, F_DUPFD, 3);
    if (fd < 0) fail("duplicate IPC listener");
    return {fd, socket_inode_, path_};
}

#ifdef __FreeBSD__
bool Ipc::finish_restart_helper(int fd, int pid, bool authorize, bool& pending) {
    char request = 'R', response = 0;
    bool success = false;
    if (authorize && ::send(fd, &request, 1, MSG_NOSIGNAL | MSG_DONTWAIT) == 1) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        pollfd ready {fd, POLLIN, 0};
        for (;;) {
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0) break;
            int result = poll(&ready, 1, static_cast<int>(remaining));
            if (result < 0 && errno == EINTR) continue;
            if (result > 0) success = recv(fd, &response, 1, MSG_DONTWAIT) == 1 && response == 'K';
            break;
        }
    }
    close(fd);
    int status = 0;
    pid_t waited;
    do { waited = waitpid(pid, &status, WNOHANG); } while (waited < 0 && errno == EINTR);
    if (waited == 0) {
        kill(pid, SIGKILL);
        do { waited = waitpid(pid, &status, WNOHANG); } while (waited < 0 && errno == EINTR);
    }
    pending = waited == 0;
    return success;
}

Ipc::Handoff Ipc::restart_helper() const {
    Handoff handoff{-1, 0, path_};
    int channel[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, channel) < 0) fail("create IPC restart channel");
    int flags = fcntl(channel[0], F_GETFD);
    if (flags < 0 || fcntl(channel[0], F_SETFD, flags & ~FD_CLOEXEC) < 0) {
        int error = errno;
        close(channel[0]); close(channel[1]); errno = error;
        fail("prepare IPC restart channel");
    }
    pid_t child = fork();
    if (child < 0) {
        int error = errno;
        close(channel[0]); close(channel[1]); errno = error;
        fail("fork IPC restart helper");
    }
    if (child == 0) {
        close(channel[0]);
        int control = fcntl(channel[1], F_DUPFD_CLOEXEC, 5);
        int directory = fcntl(dir_, F_DUPFD_CLOEXEC, 5);
        if (control < 0 || directory < 0 || dup2(control, 3) < 0 || dup2(directory, 4) < 0) _exit(1);
        closefrom(5);
        close(0); close(1); close(2);
        char request = 0;
        ssize_t n;
        do { n = read(3, &request, 1); } while (n < 0 && errno == EINTR);
        struct stat st {};
        char result = 0;
        if (n == 1 && request == 'R' && fstatat(4, name_.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISSOCK(st.st_mode) && st.st_uid == geteuid() && st.st_ino == socket_inode_ &&
            unlinkat(4, name_.c_str(), 0) == 0) result = 'K';
        if (n == 1) {
            do { n = ::send(3, &result, 1, MSG_NOSIGNAL); } while (n < 0 && errno == EINTR);
        }
        _exit(result == 'K' ? 0 : 1);
    }
    close(channel[1]);
    handoff.fd = channel[0];
    handoff.inode = static_cast<std::uint64_t>(child);
    return handoff;
}
#endif

Ipc::Ipc(const Handoff& handoff) : path_(handoff.path) {
    const auto separator = path_.rfind('/');
    sockaddr_un address {};
    if (path_.empty() || path_[0] != '/' || separator == std::string::npos ||
        separator + 1 == path_.size() || path_.find('\0') != std::string::npos ||
        path_.size() >= sizeof(address.sun_path))
        throw std::runtime_error("invalid inherited IPC path");
    directory_ = separator == 0 ? "/" : path_.substr(0, separator);
    name_ = path_.substr(separator + 1);
    if (name_ == "." || name_ == "..") throw std::runtime_error("invalid inherited IPC socket name");
    struct stat st {};
    int type = 0, accepting = 0;
    socklen_t size = sizeof(type);
    int flags = fcntl(handoff.fd, F_GETFL);
    int fd_flags = fcntl(handoff.fd, F_GETFD);
    if (flags < 0 || fd_flags < 0 || !(flags & O_NONBLOCK) ||
        fstat(handoff.fd, &st) < 0 || !S_ISSOCK(st.st_mode) || st.st_uid != geteuid() ||
        getsockopt(handoff.fd, SOL_SOCKET, SO_TYPE, &type, &size) < 0 || size != sizeof(type) || type != SOCK_STREAM)
        throw std::runtime_error("invalid inherited IPC listener");
    size = sizeof(accepting);
    socklen_t address_size = sizeof(address);
    if (getsockopt(handoff.fd, SOL_SOCKET, SO_ACCEPTCONN, &accepting, &size) < 0 ||
        size != sizeof(accepting) || !accepting ||
        getsockname(handoff.fd, reinterpret_cast<sockaddr*>(&address), &address_size) < 0 ||
        address.sun_family != AF_UNIX)
        throw std::runtime_error("invalid inherited IPC listener");
    dir_ = open(directory_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dir_ < 0) fail("open IPC directory");
    try {
        if (fstat(dir_, &st) < 0) fail("stat IPC directory");
        if (!S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077) != 0)
            throw std::runtime_error("IPC directory must be private and owned by the current user");
        if (fstatat(dir_, name_.c_str(), &st, AT_SYMLINK_NOFOLLOW) < 0) fail("stat IPC socket");
        if (!S_ISSOCK(st.st_mode) || st.st_uid != geteuid() || st.st_ino != handoff.inode)
            throw std::runtime_error("inherited IPC socket was replaced");
        auto association = listener_matches(handoff.fd, st);
#ifdef __FreeBSD__
        if (association != Association::match) throw std::runtime_error("cannot verify inherited IPC listener");
#else
        if (association == Association::mismatch) throw std::runtime_error("inherited IPC listener does not match socket");
#endif
        if (fcntl(handoff.fd, F_SETFD, fd_flags | FD_CLOEXEC) < 0) fail("secure IPC listener");
        socket_inode_ = handoff.inode;
        listener_ = handoff.fd;
        owns_path_ = association == Association::match;
        if (!owns_path_) std::fputs("mortar: cannot verify inherited IPC socket; leaving path on shutdown\n", stderr);
    } catch (...) {
        close(dir_);
        dir_ = -1;
        throw;
    }
}

Ipc::~Ipc() {
    for (const auto& client : clients_) close(client.fd);
    if (listener_ >= 0) close(listener_);
    struct stat st {};
    if (dir_ >= 0) {
        if (owns_path_ && fstatat(dir_, name_.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISSOCK(st.st_mode) && st.st_ino == socket_inode_)
            unlinkat(dir_, name_.c_str(), 0);
        close(dir_);
    }
}

std::vector<pollfd> Ipc::poll_fds() const {
    std::vector<pollfd> result;
    if (std::chrono::steady_clock::now() >= accept_retry_) result.push_back({listener_, POLLIN, 0});
    for (const auto& client : clients_)
        result.push_back({client.fd, static_cast<short>((client.eof ? 0 : POLLIN) | (client.output.empty() ? 0 : POLLOUT)), 0});
    return result;
}

void Ipc::close_client(int fd) {
    auto it = std::find_if(clients_.begin(), clients_.end(), [fd](const Client& c) { return c.fd == fd; });
    if (it != clients_.end()) {
        close(it->fd);
        clients_.erase(it);
        if (on_close) on_close(fd);
    }
}

void Ipc::subscribe(int fd) {
    auto it = std::find_if(clients_.begin(), clients_.end(), [fd](const Client& c) { return c.fd == fd; });
    if (it != clients_.end()) {
        it->subscribed = true;
        if (it->input.empty()) it->deadline = {};
    }
}

bool Ipc::send(int fd, std::string_view frame) {
    auto it = std::find_if(clients_.begin(), clients_.end(), [fd](const Client& c) { return c.fd == fd; });
    if (it == clients_.end()) return false;
    if (frame.size() > max_frame || it->output.size() + 4 + frame.size() > max_queue) {
        close_client(fd);
        return false;
    }
    const auto size = static_cast<std::uint32_t>(frame.size());
    for (int shift = 24; shift >= 0; shift -= 8) it->output.push_back(static_cast<char>((size >> shift) & 255));
    it->output.append(frame);
    return true;
}

void Ipc::broadcast(std::string_view frame) {
    std::vector<int> fds;
    for (const auto& client : clients_) fds.push_back(client.fd);
    for (int fd : fds) send(fd, frame);
}

void Ipc::dispatch(const std::vector<pollfd>& ready, const Handler& handler) {
    const auto now = std::chrono::steady_clock::now();
    std::vector<int> expired;
    for (const auto& client : clients_)
        if (client.deadline != std::chrono::steady_clock::time_point{} && now >= client.deadline)
            expired.push_back(client.fd);
    for (int fd : expired) close_client(fd);
    std::vector<pollfd> ordered;
    for (const auto& event : ready) if (event.fd == listener_) ordered.push_back(event);
    if (!clients_.empty()) {
        next_client_ %= clients_.size();
        for (std::size_t i = 0; i < clients_.size(); ++i) {
            int fd = clients_[(next_client_ + i) % clients_.size()].fd;
            auto it = std::find_if(ready.begin(), ready.end(), [fd](const pollfd& event) { return event.fd == fd; });
            if (it != ready.end()) ordered.push_back(*it);
        }
        next_client_ = (next_client_ + 1) % clients_.size();
    }
    bool evaluated = false;
    for (const auto& event : ordered) {
        if (event.fd == listener_) {
            if (event.revents & (POLLERR | POLLHUP | POLLNVAL)) throw std::runtime_error("IPC listener failed");
            if (!(event.revents & POLLIN)) continue;
            for (std::size_t i = 0; i < max_clients; ++i) {
                int fd = accept4(listener_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
                if (fd < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    if (errno == EINTR) continue;
                    if (errno == EMFILE || errno == ENFILE || errno == ENOBUFS || errno == ENOMEM || errno == ECONNABORTED) {
                        accept_retry_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
                        break;
                    }
                    fail("accept");
                }
#ifdef __FreeBSD__
                uid_t uid;
                gid_t gid;
                if (clients_.size() >= max_clients || getpeereid(fd, &uid, &gid) < 0 || uid != geteuid()) close(fd);
#else
                ucred cred {};
                socklen_t length = sizeof(cred);
                if (clients_.size() >= max_clients || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &length) < 0 ||
                    length != sizeof(cred) || cred.uid != geteuid()) close(fd);
#endif
                else clients_.push_back({fd, {}, {}});
            }
            continue;
        }
        auto find = [&] { return std::find_if(clients_.begin(), clients_.end(), [&](const Client& c) { return c.fd == event.fd; }); };
        auto it = find();
        if (it == clients_.end()) continue;
        if (event.revents & (POLLERR | POLLNVAL)) { close_client(event.fd); continue; }
        if ((event.revents & POLLOUT) && !it->output.empty()) {
            auto n = ::send(event.fd, it->output.data(), it->output.size(), MSG_NOSIGNAL);
            if (n > 0) it->output.erase(0, static_cast<std::size_t>(n));
            else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) { close_client(event.fd); continue; }
        }
        if (it->eof && it->output.empty()) { close_client(event.fd); continue; }
        if (!evaluated && !it->eof && (event.revents & (POLLIN | POLLHUP))) {
            std::array<char, 4096> buffer {};
            const std::size_t needed = it->input.size() < 4 ? 4 - it->input.size() : [&] {
                std::uint32_t size = 0;
                for (int i = 0; i < 4; ++i) size = (size << 8) | static_cast<unsigned char>(it->input[i]);
                return static_cast<std::size_t>(4 + size) - it->input.size();
            }();
            auto n = recv(event.fd, buffer.data(), std::min(buffer.size(), needed), 0);
            if (n == 0) {
                it->eof = true;
                if (it->output.empty()) close_client(event.fd);
                continue;
            }
            if (n < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) close_client(event.fd);
                continue;
            }
            if (it->input.empty() && it->deadline == std::chrono::steady_clock::time_point{})
                it->deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            it->input.append(buffer.data(), static_cast<std::size_t>(n));
            while ((it = find()) != clients_.end() && it->input.size() >= 4) {
                std::uint32_t size = 0;
                for (int i = 0; i < 4; ++i) size = (size << 8) | static_cast<unsigned char>(it->input[i]);
                if (size > max_frame) { close_client(event.fd); break; }
                if (it->input.size() < 4 + size) break;
                std::string frame = it->input.substr(4, size);
                it->input.erase(0, 4 + size);
                it->deadline = it->subscribed && it->input.empty()
                    ? std::chrono::steady_clock::time_point{}
                    : std::chrono::steady_clock::now() + std::chrono::seconds(5);
                evaluated = true;
                handler(event.fd, frame);
            }
        }
    }
}

}
