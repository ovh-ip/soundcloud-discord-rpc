#include "common.hpp"
#include "discord_ipc.hpp"
#include "media_source.hpp"
#include "resolver.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace {

std::atomic<bool> g_stop{false};

#ifdef _WIN32
HANDLE g_lock_mutex = nullptr;

BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            g_stop.store(true);
            return TRUE;
        default:
            return FALSE;
    }
}

bool acquire_instance_lock() {
    g_lock_mutex = CreateMutexW(nullptr, TRUE, L"Local\\SoundCloudDiscordRPC_CppLock");
    if (!g_lock_mutex) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(g_lock_mutex);
        g_lock_mutex = nullptr;
        return false;
    }
    return true;
}

void release_instance_lock() {
    if (g_lock_mutex) {
        ReleaseMutex(g_lock_mutex);
        CloseHandle(g_lock_mutex);
        g_lock_mutex = nullptr;
    }
}
#else
int g_lock_fd = -1;

void signal_handler(int) {
    g_stop.store(true);
}

bool acquire_instance_lock() {
    const char* rt = std::getenv("XDG_RUNTIME_DIR");
    std::string lock_path = (rt && *rt)
        ? (std::string(rt) + "/soundcloud-discord-rpc.lock")
        : ("/tmp/soundcloud-discord-rpc-" + std::to_string(getuid()) + ".lock");
    g_lock_fd = open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
    if (g_lock_fd < 0) return true;
    if (flock(g_lock_fd, LOCK_EX | LOCK_NB) != 0) {
        close(g_lock_fd);
        g_lock_fd = -1;
        return false;
    }
    return true;
}

void release_instance_lock() {
    if (g_lock_fd >= 0) {
        flock(g_lock_fd, LOCK_UN);
        close(g_lock_fd);
        g_lock_fd = -1;
    }
}
#endif

void sleep_interruptible_ms(int total_ms) {
    int elapsed = 0;
    while (!g_stop.load() && elapsed < total_ms) {
        int chunk = (total_ms - elapsed > 200) ? 200 : (total_ms - elapsed);
        std::this_thread::sleep_for(std::chrono::milliseconds(chunk));
        elapsed += chunk;
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::string client_id = scrpc::kDefaultClientId;
    if (const char* env_cid = std::getenv("SC_RPC_CLIENT_ID"); env_cid && *env_cid) {
        client_id = env_cid;
    }
    bool hidden = false;
    bool once = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--hidden" || arg == "--silent") {
            hidden = true;
        } else if (arg == "--once") {
            once = true;
        } else if (arg == "--client-id" && i + 1 < argc) {
            client_id = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "SoundCloud Discord RPC (C++20)\n"
                      << "Usage: soundcloud-rpc [--hidden] [--client-id <id>] [--once]\n";
            return 0;
        }
    }

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    if (hidden) {
        if (HWND hwnd = GetConsoleWindow()) {
            ShowWindow(hwnd, SW_HIDE);
        }
    }
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
#else
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
#endif

    scrpc::init_media_backend();

    if (once) {
        auto cur = scrpc::read_media_session();
        if (!cur) {
            std::cout << "No active music session detected.\n";
        } else {
            scrpc::TrackResolver resolver;
            auto info = resolver.resolve(*cur);
            auto built = scrpc::build_activity(*cur, info);
            std::cout << "Platform: " << cur->platform << "\n"
                      << "Title: " << cur->title << "\n"
                      << "Artist: " << cur->artist << "\n"
                      << "Status: " << (cur->status == scrpc::PlaybackState::Playing ? "Playing" : "Paused") << "\n"
                      << "Duration: " << built.used_dur << "s\n"
                      << "Artwork: " << built.payload.large_image << "\n"
                      << "URL: " << built.payload.button_url << "\n";
        }
        scrpc::shutdown_media_backend();
        return 0;
    }

    if (!acquire_instance_lock()) {
        scrpc::log_line("Уже запущен в другом окне — выхожу");
        scrpc::shutdown_media_backend();
        return 0;
    }

    scrpc::DiscordClient client(client_id);
    if (client.connect()) {
        scrpc::log_line("Discord подключен (App ID " + client_id + ")");
    } else {
        scrpc::log_line("Discord пока не запущен — проверяю каждые 15 сек");
    }

    scrpc::TrackResolver resolver;
    std::string last_track_id;
    std::string last_mode;
    double last_raw_start = 0.0;
    bool has_last_raw_start = false;
    double last_dur = 0.0;
    bool has_pause_started = false;
    double pause_started_at = 0.0;
    bool has_cached_info = false;
    scrpc::TrackInfo cached_info;
    std::optional<scrpc::ActivityPayload> last_activity;
    double last_discord_check = scrpc::now_unix_sec();

    while (!g_stop.load()) {
        try {
            double now = scrpc::now_unix_sec();
            bool due_healthcheck = (now - last_discord_check) >= scrpc::kDiscordCheckSec;
            bool reconnected = false;

            if (due_healthcheck) {
                last_discord_check = now;
                if (!scrpc::is_discord_running()) {
                    if (client.is_connected() || !last_mode.empty()) {
                        scrpc::log_line("Discord закрыт — жду перезапуска");
                    }
                    client.close();
                    last_mode.clear();
                    last_activity.reset();
                    sleep_interruptible_ms(static_cast<int>(scrpc::kPollIntervalSec * 1000));
                    continue;
                }
                if (!client.is_connected()) {
                    if (client.connect()) {
                        scrpc::log_line("Discord подключен");
                        reconnected = true;
                    } else {
                        sleep_interruptible_ms(static_cast<int>(scrpc::kPollIntervalSec * 1000));
                        continue;
                    }
                }
            }

            if (!client.is_connected()) {
                sleep_interruptible_ms(static_cast<int>(scrpc::kPollIntervalSec * 1000));
                continue;
            }

            auto cur_opt = scrpc::read_media_session();
            if (!cur_opt) {
                if (!last_mode.empty()) {
                    client.clear();
                    scrpc::log_line("Ничего не играет — статус снят");
                    last_track_id.clear();
                    last_mode.clear();
                    has_last_raw_start = false;
                    last_dur = 0.0;
                    has_pause_started = false;
                    has_cached_info = false;
                    last_activity.reset();
                } else if (due_healthcheck) {
                    client.ping_idle();
                }
            } else {
                const auto& cur = *cur_opt;
                std::string track_id = cur.platform + "|" + cur.artist + "|" + cur.title;
                std::string mode = (cur.status == scrpc::PlaybackState::Playing) ? "play" : "pause";

                if (mode == "pause") {
                    if (!has_pause_started) {
                        has_pause_started = true;
                        pause_started_at = now;
                    }
                    if (now - pause_started_at >= scrpc::kPauseClearSec) {
                        if (last_mode != "idle_cleared") {
                            client.clear();
                            scrpc::log_line("Пауза больше 15 мин — статус скрыт");
                            last_mode = "idle_cleared";
                            has_last_raw_start = false;
                            last_activity.reset();
                        } else if (due_healthcheck) {
                            client.ping_idle();
                        }
                        sleep_interruptible_ms(static_cast<int>(scrpc::kPollIntervalSec * 1000));
                        continue;
                    }
                } else {
                    has_pause_started = false;
                }

                bool need_resolve = (track_id != last_track_id) || !has_cached_info;
                if (need_resolve) {
                    cached_info = resolver.resolve(cur);
                    has_cached_info = true;
                }

                double eff_dur = cur.dur_sec > 0.0 ? cur.dur_sec : cached_info.sc_dur;
                bool need_update = need_resolve || (mode != last_mode) || reconnected;
                if (!need_update && mode == "play") {
                    if (std::abs(eff_dur - last_dur) >= 2.0) {
                        need_update = true;
                    } else if (eff_dur > 0.0) {
                        if (!has_last_raw_start || std::abs(cur.start_ts - last_raw_start) >= scrpc::kSeekDriftSec) {
                            need_update = true;
                        }
                    }
                }

                if (need_update) {
                    auto built = scrpc::build_activity(cur, cached_info);
                    if (client.update(built.payload)) {
                        if (mode == "play") {
                            scrpc::log_line("Сейчас играет [" + cur.platform + "]: " + cur.artist + " — " + cur.title);
                        } else {
                            scrpc::log_line("Пауза [" + cur.platform + "]: " + cur.artist + " — " + cur.title);
                        }
                        last_track_id = track_id;
                        last_mode = mode;
                        last_raw_start = cur.start_ts;
                        has_last_raw_start = true;
                        last_dur = built.used_dur;
                        last_activity = built.payload;
                    }
                } else if (due_healthcheck && last_activity.has_value()) {
                    if (!client.update(*last_activity)) {
                        last_mode.clear();
                        last_activity.reset();
                    }
                }
            }
        } catch (const std::exception& e) {
            scrpc::log_line(std::string("Ошибка цикла: ") + e.what());
        } catch (...) {
            scrpc::log_line("Неизвестная ошибка цикла опроса");
        }

        sleep_interruptible_ms(static_cast<int>(scrpc::kPollIntervalSec * 1000));
    }

    client.clear();
    client.close();
    scrpc::shutdown_media_backend();
    release_instance_lock();
    scrpc::log_line("Выключено, статус снят");
    return 0;
}
