#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace scrpc {

inline constexpr const char* kDefaultClientId = "1536241216063152148";
inline constexpr double kPollIntervalSec = 1.5;
inline constexpr double kDiscordCheckSec = 15.0;
inline constexpr double kPauseClearSec = 900.0;
inline constexpr double kSeekDriftSec = 2.5;
inline constexpr int kMaxCacheEntries = 1200;
inline constexpr double kTempArtTtlSec = 7200.0;

inline constexpr const char* kUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
    "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";

inline constexpr const char* kSoundCloudIcon =
    "https://a-v2.sndcdn.com/assets/images/sc-icons/ios-a62dfc8fe7.png";

double now_unix_sec();
std::string current_time_hms();

std::string get_data_dir();
void log_line(const std::string& msg);

std::string trim(const std::string& s);
std::string normalize_nfkc(const std::string& s);
std::string utf8_casefold(const std::string& s);
std::vector<uint32_t> utf8_to_codepoints(const std::string& s);
std::string codepoints_to_utf8(const std::vector<uint32_t>& cps);
size_t utf8_char_len(const std::string& s);

std::string clamp_text(const std::string& s, size_t min_len = 2, size_t max_len = 128,
                       const std::string& fallback = "SoundCloud");
std::string safe_url(const std::string& url, size_t max_len = 512);
bool is_valid_image_url(const std::string& url);

std::string url_encode(const std::string& s, bool plus_for_space = false);
std::string build_sc_search_url(const std::string& artist, const std::string& title);
std::string strip_brackets(const std::string& s);
std::string norm_cmp(const std::string& s);
double similarity_ratio(const std::string& a, const std::string& b);

std::pair<std::string, bool> detect_app_platform(const std::string& app_id_raw);
bool looks_like_non_music(const std::string& title, const std::string& artist);

std::pair<std::string, std::string> detect_image_ext_mime(const std::vector<uint8_t>& data,
                                                          const std::string& fallback_mime = "");

}  // namespace scrpc
