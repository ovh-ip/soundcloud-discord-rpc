#include "discord_ipc.hpp"
#include "common.hpp"
#include "json.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

using json = nlohmann::json;

namespace scrpc {

namespace {

std::string json_str(const json& obj, const char* key) {
    if (!obj.is_object() || !obj.contains(key)) return "";
    const auto& v = obj[key];
    return v.is_string() ? v.get<std::string>() : "";
}

}  // namespace

ActivityBuildResult build_activity(const MediaSessionInfo& cur, const TrackInfo& info) {
    double dur = cur.dur_sec > 0.0 ? cur.dur_sec : info.sc_dur;
    bool is_playing = cur.status == PlaybackState::Playing;

    std::string track_url = safe_url(info.track_url, 512);
    if (track_url.empty()) track_url = safe_url(cur.track_hint_url, 512);
    if (track_url.empty()) track_url = build_sc_search_url(cur.artist, cur.title);

    std::string clickable_track = safe_url(info.track_url, 256);
    if (clickable_track.empty()) clickable_track = safe_url(cur.track_hint_url, 256);
    std::string artist_url = safe_url(info.artist_url, 256);

    std::string art_url = info.art;
    if (!is_valid_image_url(art_url)) art_url = kSoundCloudIcon;

    std::string large_text;
    if (!cur.album.empty()) {
        large_text = clamp_text(cur.album, 2, 128, cur.platform);
    } else if (!info.genre.empty() && cur.platform == "SoundCloud") {
        large_text = clamp_text("SoundCloud • " + info.genre, 2, 128, "SoundCloud");
    } else {
        large_text = clamp_text(cur.platform, 2, 128, "SoundCloud");
    }

    ActivityPayload act;
    act.activity_type = 2;  // LISTENING
    act.name = clamp_text(cur.platform, 2, 128, "SoundCloud");
    act.details = clamp_text(cur.title.empty() ? cur.platform : cur.title, 2, 128, cur.platform);
    act.large_image = art_url;
    act.small_image = kSoundCloudIcon;
    act.details_url = clickable_track;
    act.large_url = clickable_track;
    act.state_url = artist_url;
    act.button_label = (cur.platform == "SoundCloud") ? "Слушать в SoundCloud" : "Найти в SoundCloud";
    act.button_url = track_url;

    if (is_playing) {
        act.status_display_type = 2;  // DETAILS
        act.state = clamp_text(cur.artist.empty() ? cur.platform : cur.artist, 2, 128, cur.platform);
        act.small_text = clamp_text(cur.platform, 2, 128, "SoundCloud");
        act.large_text = large_text;
    } else {
        act.status_display_type = 0;  // NAME
        act.state = clamp_text(
            cur.artist.empty() ? "⏸ На паузе" : ("⏸ На паузе • " + cur.artist), 2, 128, "Пауза");
        act.small_text = "На паузе";
        act.large_text = "На паузе";
    }

    if (is_playing && dur > 0.0) {
        double now = now_unix_sec();
        double st = cur.start_ts;
        if (st + dur < now) st = now - dur;
        if (st > now + 2.0) st = now;
        act.has_start = true;
        act.has_end = true;
        act.start_ts = static_cast<int64_t>(std::llround(st));
        act.end_ts = static_cast<int64_t>(std::llround(st + dur));
    } else if (is_playing) {
        double now = now_unix_sec();
        act.has_start = true;
        act.start_ts = static_cast<int64_t>(std::llround(std::min(cur.start_ts, now)));
    }

    return {std::move(act), dur};
}

DiscordClient::DiscordClient(std::string client_id)
    : client_id_(std::move(client_id)) {}

DiscordClient::~DiscordClient() {
    close();
}

std::string DiscordClient::next_nonce() {
    return std::to_string(++nonce_seq_) + "-" + std::to_string(static_cast<int64_t>(now_unix_sec() * 1000.0));
}

bool DiscordClient::send_frame(uint32_t op, const std::string& json_body) {
    if (!transport_ || !transport_->is_open()) return false;
    uint32_t header[2] = {op, static_cast<uint32_t>(json_body.size())};
    if (!transport_->write_all(header, sizeof(header))) return false;
    if (!json_body.empty() && !transport_->write_all(json_body.data(), json_body.size())) return false;
    return true;
}

bool DiscordClient::read_frame(uint32_t& op, std::string& json_body, int timeout_ms) {
    if (!transport_ || !transport_->is_open()) return false;
    uint32_t header[2] = {0, 0};
    if (!transport_->read_exact(header, sizeof(header), timeout_ms)) return false;
    op = header[0];
    uint32_t len = header[1];
    if (len > 4 * 1024 * 1024) return false;
    json_body.resize(len);
    if (len > 0 && !transport_->read_exact(json_body.data(), len, timeout_ms)) return false;
    return true;
}

bool DiscordClient::connect() {
    close();
    if (!is_discord_running()) return false;

    auto tr = create_ipc_transport();
    if (!tr || !tr->open_pipe()) return false;
    transport_ = std::move(tr);

    json hs = {{"v", 1}, {"client_id", client_id_}};
    if (!send_frame(0, hs.dump())) {
        close();
        return false;
    }

    uint32_t op = 0;
    std::string reply;
    if (!read_frame(op, reply, 3000)) {
        close();
        return false;
    }
    try {
        auto parsed = json::parse(reply);
        if (parsed.contains("code") || json_str(parsed, "evt") == "ERROR") {
            close();
            return false;
        }
    } catch (...) {
        close();
        return false;
    }

    connected_ = true;
    return true;
}

void DiscordClient::close() {
    connected_ = false;
    if (transport_) {
        transport_->close_pipe();
        transport_.reset();
    }
}

bool DiscordClient::send_activity_json(const std::string& payload_str, bool* validation_err) {
    if (validation_err) *validation_err = false;
    if (!is_connected()) return false;
    if (!send_frame(1, payload_str)) {
        close();
        return false;
    }
    uint32_t op = 0;
    std::string reply;
    if (!read_frame(op, reply, 3000)) {
        close();
        return false;
    }
    try {
        auto parsed = json::parse(reply);
        if (json_str(parsed, "evt") == "ERROR") {
            std::string msg = parsed.contains("data") ? json_str(parsed["data"], "message") : "";
            if (msg.find("Child \"activity\" fails") != std::string::npos) {
                if (validation_err) *validation_err = true;
                log_line("Ошибка параметров активности: " + msg);
                return false;
            }
            close();
            return false;
        }
    } catch (...) {
        close();
        return false;
    }
    return true;
}

bool DiscordClient::update(const ActivityPayload& act) {
    if (!is_connected()) {
        if (!connect()) return false;
        log_line("Discord подключен");
    }

    json activity = {
        {"type", act.activity_type},
        {"status_display_type", act.status_display_type},
        {"name", act.name},
        {"details", act.details},
        {"state", act.state},
        {"instance", true},
        {"assets", {
            {"large_image", act.large_image},
            {"large_text", act.large_text},
            {"small_image", act.small_image},
            {"small_text", act.small_text},
        }},
        {"buttons", json::array({
            {{"label", act.button_label}, {"url", act.button_url}}
        })},
    };
    if (!act.details_url.empty()) activity["details_url"] = act.details_url;
    if (!act.state_url.empty()) activity["state_url"] = act.state_url;
    if (!act.large_url.empty()) activity["assets"]["large_url"] = act.large_url;

    if (act.has_start) {
        json ts = {{"start", act.start_ts}};
        if (act.has_end) ts["end"] = act.end_ts;
        activity["timestamps"] = std::move(ts);
    }

    json payload = {
        {"cmd", "SET_ACTIVITY"},
        {"args", {
            {"pid", transport_->current_pid()},
            {"activity", std::move(activity)},
        }},
        {"nonce", next_nonce()},
    };
    std::string dumped = payload.dump();

    bool validation_err = false;
    if (send_activity_json(dumped, &validation_err)) return true;
    if (validation_err) return false;

    log_line("Discord отвалился, переподключаюсь...");
    if (connect()) {
        payload["args"]["pid"] = transport_->current_pid();
        payload["nonce"] = next_nonce();
        if (send_activity_json(payload.dump(), &validation_err)) {
            log_line("Discord переподключен");
            return true;
        }
    }
    return false;
}

bool DiscordClient::ping_idle() {
    if (!is_discord_running()) {
        if (is_connected()) {
            log_line("Discord закрыт — жду перезапуска");
            close();
        }
        return false;
    }
    if (!is_connected()) {
        if (connect()) {
            log_line("Discord подключен");
            return true;
        }
        return false;
    }

    json payload = {
        {"cmd", "SET_ACTIVITY"},
        {"args", {{"pid", transport_->current_pid()}, {"activity", nullptr}}},
        {"nonce", next_nonce()},
    };
    if (send_activity_json(payload.dump())) return true;

    log_line("Discord отвалился (idle), переподключаюсь...");
    if (connect()) {
        log_line("Discord переподключен");
        return true;
    }
    return false;
}

void DiscordClient::clear() {
    if (!is_connected()) return;
    json payload = {
        {"cmd", "SET_ACTIVITY"},
        {"args", {{"pid", transport_->current_pid()}, {"activity", nullptr}}},
        {"nonce", next_nonce()},
    };
    if (!send_activity_json(payload.dump())) {
        close();
    }
}

}  // namespace scrpc
