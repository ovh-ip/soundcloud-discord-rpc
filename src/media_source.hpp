#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace scrpc {

enum class PlaybackState {
    None,
    Playing,
    Paused,
};

struct MediaSessionInfo {
    PlaybackState status = PlaybackState::None;
    std::string title;
    std::string artist;
    std::string album;
    std::string platform = "SoundCloud";
    std::string art_url;
    std::string track_hint_url;
    double pos_sec = 0.0;
    double dur_sec = 0.0;
    double start_ts = 0.0;
    std::function<bool(std::vector<uint8_t>&, std::string&)> load_thumbnail;
};

void init_media_backend();
void shutdown_media_backend();
std::optional<MediaSessionInfo> read_media_session();

}  // namespace scrpc
