#include "discord_ipc.hpp"
#include "common.hpp"

#include <windows.h>
#include <tlhelp32.h>

#include <cstring>
#include <string>

namespace scrpc {

bool is_discord_running() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;

    if (Process32FirstW(snap, &pe)) {
        do {
            wchar_t low[MAX_PATH]{};
            size_t i = 0;
            for (; i < MAX_PATH - 1 && pe.szExeFile[i]; ++i) {
                wchar_t c = pe.szExeFile[i];
                low[i] = (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + 32) : c;
            }
            low[i] = L'\0';
            if (wcscmp(low, L"discord.exe") == 0 ||
                wcscmp(low, L"discordptb.exe") == 0 ||
                wcscmp(low, L"discordcanary.exe") == 0 ||
                wcscmp(low, L"vesktop.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return found;
}

class WinPipeTransport : public DiscordIpcTransport {
public:
    ~WinPipeTransport() override { close_pipe(); }

    bool open_pipe() override {
        close_pipe();
        for (int i = 0; i < 10; ++i) {
            std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
            HANDLE h = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                handle_ = h;
                return true;
            }
        }
        return false;
    }

    void close_pipe() override {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

    bool is_open() const override { return handle_ != INVALID_HANDLE_VALUE; }

    bool write_all(const void* data, size_t len) override {
        if (handle_ == INVALID_HANDLE_VALUE) return false;
        const auto* ptr = static_cast<const uint8_t*>(data);
        size_t sent = 0;
        while (sent < len) {
            DWORD chunk = static_cast<DWORD>(len - sent);
            DWORD written = 0;
            if (!WriteFile(handle_, ptr + sent, chunk, &written, nullptr) || written == 0) {
                return false;
            }
            sent += written;
        }
        return true;
    }

    bool read_exact(void* data, size_t len, int timeout_ms) override {
        if (handle_ == INVALID_HANDLE_VALUE) return false;
        auto* ptr = static_cast<uint8_t*>(data);
        size_t got = 0;
        ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeout_ms);

        while (got < len) {
            DWORD avail = 0;
            if (!PeekNamedPipe(handle_, nullptr, 0, nullptr, &avail, nullptr)) {
                return false;
            }
            if (avail == 0) {
                if (GetTickCount64() >= deadline) return false;
                Sleep(10);
                continue;
            }
            DWORD want = static_cast<DWORD>(len - got);
            DWORD to_read = avail < want ? avail : want;
            DWORD rd = 0;
            if (!ReadFile(handle_, ptr + got, to_read, &rd, nullptr) || rd == 0) {
                return false;
            }
            got += rd;
        }
        return true;
    }

    int current_pid() const override { return static_cast<int>(GetCurrentProcessId()); }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

std::unique_ptr<DiscordIpcTransport> create_ipc_transport() {
    return std::make_unique<WinPipeTransport>();
}

}  // namespace scrpc
