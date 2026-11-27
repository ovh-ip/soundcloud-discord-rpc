#pragma once

#include "media_source.hpp"

#include <string>

namespace scrpc {

struct TrackInfo {
    std::string art;
    std::string track_url;
    std::string artist_url;
    std::string genre;
    double sc_dur = 0.0;
    bool temp = false;
    double ts = 0.0;
};

class TrackResolver {
public:
    TrackResolver();
    TrackInfo resolve(const MediaSessionInfo& cur);

private:
    void load_cache();
    void save_cache();
    std::string get_sc_client_id(bool force_refresh = false);
    bool search_soundcloud(const std::string& artist, const std::string& title,
                           double dur, TrackInfo& out);

    std::string cache_path_;
    std::string sc_client_id_;
};

}  // namespace scrpc
