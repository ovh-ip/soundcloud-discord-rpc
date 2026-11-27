#include "discord_ipc.hpp"
#include "common.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace scrpc {

bool is_discord_running() {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator("/proc", ec)) {
        std::string name = entry.path().filename().string();
        if (name.empty() || name[0] < '0' || name[0] > '9') continue;
        std::ifstream comm(entry.path() / "comm");
        if (comm) {
            std::string c;
            std::getline(comm, c);
            std::string low = utf8_casefold(c);
            if (low.find("discord") != std::string::npos || low.find("vesktop") != std::string::npos) {
                return true;
            }
        }
        std::ifstream cmdline(entry.path() / "cmdline", std::ios::binary);
        if (cmdline) {
            std::string cl;
            std::getline(cmdline, cl, '\0');
            std::string low = utf8_casefold(cl);
            if (low.find("discord") != std::string::npos || low.find("vesktop") != std::string::npos) {
                return true;
            }
        }
    }
    return false;
}

class LinuxUnixTransport : public DiscordIpcTransport {
public:
    ~LinuxUnixTransport() override { close_pipe(); }

    bool open_pipe() override {
        close_pipe();
        std::vector<std::string> dirs;
        if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg) {
            dirs.emplace_back(xdg);
            dirs.emplace_back(std::string(xdg) + "/app/com.discordapp.Discord");
            dirs.emplace_back(std::string(xdg) + "/snap.discord");
        }
        if (const char* tmp = std::getenv("TMPDIR"); tmp && *tmp) dirs.emplace_back(tmp);
        dirs.emplace_back("/tmp");

        for (const auto& d : dirs) {
            for (int i = 0; i < 10; ++i) {
                std::string path = d + "/discord-ipc-" + std::to_string(i);
                int fd = socket(AF_UNIX, SOCK_STREAM, 0);
                if (fd < 0) continue;

                sockaddr_un addr{};
                addr.sun_family = AF_UNIX;
                if (path.size() >= sizeof(addr.sun_path)) {
                    ::close(fd);
                    continue;
                }
                std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
                if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
                    fd_ = fd;
                    return true;
                }
                ::close(fd);
            }
        }
        return false;
    }

    void close_pipe() override {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    bool is_open() const override { return fd_ >= 0; }

    bool write_all(const void* data, size_t len) override {
        if (fd_ < 0) return false;
        const auto* ptr = static_cast<const uint8_t*>(data);
        size_t sent = 0;
        while (sent < len) {
            ssize_t n = ::send(fd_, ptr + sent, len - sent, MSG_NOSIGNAL);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                return false;
            }
            sent += static_cast<size_t>(n);
        }
        return true;
    }

    bool read_exact(void* data, size_t len, int timeout_ms) override {
        if (fd_ < 0) return false;
        auto* ptr = static_cast<uint8_t*>(data);
        size_t got = 0;
        while (got < len) {
            pollfd pfd{fd_, POLLIN, 0};
            int pr = ::poll(&pfd, 1, timeout_ms);
            if (pr <= 0) return false;
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                if (!(pfd.revents & POLLIN)) return false;
            }
            ssize_t n = ::recv(fd_, ptr + got, len - got, 0);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                return false;
            }
            got += static_cast<size_t>(n);
        }
        return true;
    }

    int current_pid() const override { return static_cast<int>(getpid()); }

private:
    int fd_ = -1;
};

std::unique_ptr<DiscordIpcTransport> create_ipc_transport() {
    return std::make_unique<LinuxUnixTransport>();
}

}  // namespace scrpc
