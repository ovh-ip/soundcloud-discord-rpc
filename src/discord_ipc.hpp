#pragma once

#include "media_source.hpp"
#include "resolver.hpp"

#include <cstdint>
#include <memory>
#include <string>

namespace scrpc {

struct ActivityPayload {
    int activity_type = 2;          // LISTENING
    int status_display_type = 2;    // 0=NAME, 1=STATE, 2=DETAILS
    std::string name = "SoundCloud";
    std::string details;
    std::string state;
    std::string details_url;
    std::string state_url;
    std::string large_image;
    std::string large_text;
    std::string large_url;
    std::string small_image;
    std::string small_text;
    std::string button_label;
    std::string button_url;
    bool has_start = false;
    bool has_end = false;
    int64_t start_ts = 0;
    int64_t end_ts = 0;
};

struct ActivityBuildResult {
    ActivityPayload payload;
    double used_dur = 0.0;
};

ActivityBuildResult build_activity(const MediaSessionInfo& cur, const TrackInfo& info);

bool is_discord_running();

class DiscordIpcTransport {
public:
    virtual ~DiscordIpcTransport() = default;
    virtual bool open_pipe() = 0;
    virtual void close_pipe() = 0;
    virtual bool is_open() const = 0;
    virtual bool write_all(const void* data, size_t len) = 0;
    virtual bool read_exact(void* data, size_t len, int timeout_ms) = 0;
    virtual int current_pid() const = 0;
};

std::unique_ptr<DiscordIpcTransport> create_ipc_transport();

class DiscordClient {
public:
    explicit DiscordClient(std::string client_id);
    ~DiscordClient();

    bool is_connected() const { return connected_ && transport_ && transport_->is_open(); }
    bool connect();
    void close();
    bool update(const ActivityPayload& activity);
    bool ping_idle();
    void clear();

private:
    bool send_frame(uint32_t op, const std::string& json_body);
    bool read_frame(uint32_t& op, std::string& json_body, int timeout_ms = 3000);
    bool send_activity_json(const std::string& activity_json, bool* validation_err = nullptr);
    std::string next_nonce();

    std::string client_id_;
    std::unique_ptr<DiscordIpcTransport> transport_;
    bool connected_ = false;
    uint64_t nonce_seq_ = 0;
};

}  // namespace scrpc
