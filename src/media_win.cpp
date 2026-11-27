#include "media_source.hpp"
#include "common.hpp"

#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

namespace winrt_ctrl = winrt::Windows::Media::Control;
namespace winrt_media = winrt::Windows::Media;
namespace winrt_streams = winrt::Windows::Storage::Streams;

namespace scrpc {

namespace {

std::string wide_to_utf8(const winrt::hstring& hs) {
    if (hs.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, hs.c_str(), static_cast<int>(hs.size()),
                                nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, hs.c_str(), static_cast<int>(hs.size()),
                        out.data(), n, nullptr, nullptr);
    return out;
}

bool read_winrt_thumbnail(const winrt_ctrl::GlobalSystemMediaTransportControlsSessionMediaProperties& props,
                          std::vector<uint8_t>& out_bytes, std::string& out_mime) {
    try {
        auto ref = props.Thumbnail();
        if (!ref) return false;
        auto stream = ref.OpenReadAsync().get();
        uint64_t sz64 = stream.Size();
        if (sz64 == 0 || sz64 > 10ULL * 1024ULL * 1024ULL) return false;
        uint32_t sz = static_cast<uint32_t>(sz64);

        winrt_streams::DataReader reader(stream);
        uint32_t loaded = reader.LoadAsync(sz).get();
        if (loaded == 0) return false;

        out_bytes.resize(loaded);
        reader.ReadBytes(out_bytes);
        out_mime = wide_to_utf8(stream.ContentType());
        if (out_mime.empty()) out_mime = "image/jpeg";
        return !out_bytes.empty();
    } catch (...) {
        return false;
    }
}

}  // namespace

void init_media_backend() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {}
}

void shutdown_media_backend() {
    // Let process exit clean up WinRT apartment safely
}

std::optional<MediaSessionInfo> read_media_session() {
    try {
        auto mgr = winrt_ctrl::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        auto sessions = mgr.GetSessions();
        if (!sessions || sessions.Size() == 0) return std::nullopt;

        std::string cur_id;
        try {
            if (auto cur = mgr.GetCurrentSession()) {
                cur_id = wide_to_utf8(cur.SourceAppUserModelId());
            }
        } catch (...) {}

        struct Candidate {
            std::tuple<int, int, int> priority;
            winrt_ctrl::GlobalSystemMediaTransportControlsSession session{nullptr};
            winrt_ctrl::GlobalSystemMediaTransportControlsSessionPlaybackInfo pb{nullptr};
            winrt_ctrl::GlobalSystemMediaTransportControlsSessionMediaProperties props{nullptr};
            PlaybackState st = PlaybackState::None;
            std::string platform;
            std::string title;
            std::string artist;
            std::string album;
        };

        std::vector<Candidate> cands;
        for (const auto& s : sessions) {
            try {
                auto pb = s.GetPlaybackInfo();
                auto raw_st = pb.PlaybackStatus();
                PlaybackState st = PlaybackState::None;
                if (raw_st == winrt_ctrl::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                    st = PlaybackState::Playing;
                } else if (raw_st == winrt_ctrl::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused) {
                    st = PlaybackState::Paused;
                } else {
                    continue;
                }

                std::string app_raw = wide_to_utf8(s.SourceAppUserModelId());
                auto [platform, is_dedicated] = detect_app_platform(app_raw);

                auto pb_type = winrt_media::MediaPlaybackType::Unknown;
                if (auto ref_type = pb.PlaybackType()) {
                    pb_type = ref_type.Value();
                }

                if (!is_dedicated && pb_type == winrt_media::MediaPlaybackType::Video) {
                    continue;
                }

                auto props = s.TryGetMediaPropertiesAsync().get();
                if (!props) continue;

                std::string title = normalize_nfkc(wide_to_utf8(props.Title()));
                std::string artist = normalize_nfkc(wide_to_utf8(props.Artist()));
                std::string album = normalize_nfkc(wide_to_utf8(props.AlbumTitle()));
                if (title.empty() && artist.empty()) continue;

                if (!is_dedicated && pb_type != winrt_media::MediaPlaybackType::Music) {
                    if (looks_like_non_music(title, artist)) continue;
                }

                int p0 = (st == PlaybackState::Playing) ? 0 : 1;
                int p1 = (is_dedicated || pb_type == winrt_media::MediaPlaybackType::Music) ? 0 : 1;
                int p2 = (!cur_id.empty() && app_raw == cur_id) ? 0 : 1;
                cands.push_back({{p0, p1, p2}, s, pb, props, st, platform, title, artist, album});
            } catch (...) {
                continue;
            }
        }

        if (cands.empty()) return std::nullopt;
        std::sort(cands.begin(), cands.end(),
                  [](const Candidate& a, const Candidate& b) { return a.priority < b.priority; });

        const auto& best = cands[0];
        MediaSessionInfo out;
        out.status = best.st;
        out.title = best.title;
        out.artist = best.artist;
        out.album = best.album;
        out.platform = best.platform;

        double now = now_unix_sec();
        out.start_ts = now;

        try {
            auto tl = best.session.GetTimelineProperties();
            constexpr double kTicksPerSec = 10000000.0;
            int64_t pos_ticks = (tl.Position() - tl.StartTime()).count();
            int64_t dur_ticks = (tl.EndTime() - tl.StartTime()).count();
            out.pos_sec = std::max(0.0, static_cast<double>(pos_ticks) / kTicksPerSec);
            out.dur_sec = std::max(0.0, static_cast<double>(dur_ticks) / kTicksPerSec);

            double rate = 1.0;
            if (auto r = best.pb.PlaybackRate()) {
                if (r.Value() > 0.0) rate = r.Value();
            }

            constexpr int64_t kUnixEpochTicks = 116444736000000000LL;
            int64_t upd_ticks = tl.LastUpdatedTime().time_since_epoch().count();
            double ref_ts = 0.0;
            if (upd_ticks > kUnixEpochTicks + 1000000000LL * 10000000LL) {
                ref_ts = static_cast<double>(upd_ticks - kUnixEpochTicks) / kTicksPerSec;
            }

            if (best.st == PlaybackState::Playing && ref_ts > 1e9) {
                out.start_ts = ref_ts - (out.pos_sec / rate);
            } else {
                out.start_ts = now - out.pos_sec;
            }
            if (out.dur_sec > 0.0) {
                out.dur_sec /= rate;
            }
        } catch (...) {}

        auto props_copy = best.props;
        out.load_thumbnail = [props_copy](std::vector<uint8_t>& bytes, std::string& mime) {
            return read_winrt_thumbnail(props_copy, bytes, mime);
        };

        return out;
    } catch (...) {
        return std::nullopt;
    }
}

}  // namespace scrpc
