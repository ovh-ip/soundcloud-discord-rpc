#include "common.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#include <winnls.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace scrpc {

namespace {
std::mutex g_log_mutex;
}  // namespace

double now_unix_sec() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}

std::string current_time_hms() {
    std::time_t t = std::time(nullptr);
    std::tm tm_now{};
#ifdef _WIN32
    localtime_s(&tm_now, &t);
#else
    localtime_r(&t, &tm_now);
#endif
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d",
                  tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
    return std::string(buf);
}

std::string get_data_dir() {
    fs::path dir;
#ifdef _WIN32
    const char* local = std::getenv("LOCALAPPDATA");
    if (local && *local) {
        dir = fs::path(local) / "soundcloud-discord-rpc";
    } else {
        dir = fs::current_path();
    }
#else
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    const char* home = std::getenv("HOME");
    if (xdg && *xdg) {
        dir = fs::path(xdg) / "soundcloud-discord-rpc";
    } else if (home && *home) {
        dir = fs::path(home) / ".cache" / "soundcloud-discord-rpc";
    } else {
        dir = fs::path("/tmp") / "soundcloud-discord-rpc";
    }
#endif
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir.string();
}

void log_line(const std::string& msg) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    std::string line = "[" + current_time_hms() + "] " + msg;
    std::cout << line << std::endl;

    std::error_code ec;
    fs::path dir(get_data_dir());
    fs::path log_path = dir / "rpc.log";
    fs::path old_path = dir / "rpc.log.old";
    constexpr uintmax_t kMaxBytes = 512 * 1024;
    if (fs::exists(log_path, ec) && fs::file_size(log_path, ec) >= kMaxBytes) {
        fs::remove(old_path, ec);
        fs::rename(log_path, old_path, ec);
    }
    std::ofstream out(log_path, std::ios::app | std::ios::binary);
    if (out) {
        out << line << "\n";
    }
}

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::vector<uint32_t> utf8_to_codepoints(const std::string& s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        uint32_t cp = 0;
        size_t len = 1;
        if (c < 0x80) {
            cp = c;
            len = 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3F);
            len = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = ((c & 0x0F) << 12) |
                 ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 6) |
                 (static_cast<uint8_t>(s[i + 2]) & 0x3F);
            len = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = ((c & 0x07) << 18) |
                 ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 12) |
                 ((static_cast<uint8_t>(s[i + 2]) & 0x3F) << 6) |
                 (static_cast<uint8_t>(s[i + 3]) & 0x3F);
            len = 4;
        } else {
            cp = c;
            len = 1;
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

std::string codepoints_to_utf8(const std::vector<uint32_t>& cps) {
    std::string out;
    out.reserve(cps.size() * 2);
    for (uint32_t cp : cps) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

size_t utf8_char_len(const std::string& s) {
    size_t count = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) {
            ++count;
        }
    }
    return count;
}

std::string normalize_nfkc(const std::string& s) {
    std::string t = trim(s);
    if (t.empty()) return t;
#ifdef _WIN32
    int wlen = MultiByteToWideChar(CP_UTF8, 0, t.c_str(), static_cast<int>(t.size()), nullptr, 0);
    if (wlen <= 0) return t;
    std::wstring w(wlen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, t.c_str(), static_cast<int>(t.size()), w.data(), wlen);
    int nlen = NormalizeString(NormalizationKC, w.c_str(), wlen, nullptr, 0);
    if (nlen <= 0) return t;
    std::wstring nw(nlen, L'\0');
    int res = NormalizeString(NormalizationKC, w.c_str(), wlen, nw.data(), nlen);
    if (res <= 0) return t;
    nw.resize(res);
    int ulen = WideCharToMultiByte(CP_UTF8, 0, nw.c_str(), static_cast<int>(nw.size()), nullptr, 0, nullptr, nullptr);
    if (ulen <= 0) return t;
    std::string out(ulen, '\0');
    WideCharToMultiByte(CP_UTF8, 0, nw.c_str(), static_cast<int>(nw.size()), out.data(), ulen, nullptr, nullptr);
    return trim(out);
#else
    auto cps = utf8_to_codepoints(t);
    std::vector<uint32_t> out;
    out.reserve(cps.size());
    for (size_t i = 0; i < cps.size(); ++i) {
        if (i + 1 < cps.size()) {
            uint32_t a = cps[i], b = cps[i + 1];
            if (a == 0x0438 && b == 0x0306) { out.push_back(0x0439); ++i; continue; }
            if (a == 0x0418 && b == 0x0306) { out.push_back(0x0419); ++i; continue; }
            if (a == 0x0435 && b == 0x0308) { out.push_back(0x0451); ++i; continue; }
            if (a == 0x0415 && b == 0x0308) { out.push_back(0x0401); ++i; continue; }
        }
        out.push_back(cps[i]);
    }
    return trim(codepoints_to_utf8(out));
#endif
}

std::string utf8_casefold(const std::string& s) {
    auto cps = utf8_to_codepoints(s);
    for (uint32_t& cp : cps) {
        if (cp >= 'A' && cp <= 'Z') {
            cp += 32;
        } else if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) {
            cp += 32;
        } else if (cp >= 0x410 && cp <= 0x42F) {
            cp += 32;
        } else if (cp == 0x401) {
            cp = 0x451;
        } else if (cp >= 0x402 && cp <= 0x40F) {
            cp += 0x50;
        }
    }
    return codepoints_to_utf8(cps);
}

std::string clamp_text(const std::string& s, size_t min_len, size_t max_len,
                       const std::string& fallback) {
    std::string norm = normalize_nfkc(s);
    auto cps = utf8_to_codepoints(norm);
    if (cps.size() > max_len) {
        size_t keep = max_len >= 3 ? max_len - 3 : max_len;
        cps.resize(keep);
        norm = trim(codepoints_to_utf8(cps));
        if (max_len >= 3) {
            norm += "...";
        }
    }
    size_t len = utf8_char_len(norm);
    if (len < min_len) {
        if (norm.empty()) return fallback;
        while (utf8_char_len(norm) < min_len) {
            norm.push_back(' ');
        }
    }
    return norm;
}

std::string safe_url(const std::string& url, size_t max_len) {
    std::string u = trim(url);
    if (u.empty() || u.size() > max_len) return "";
    if (u.rfind("https://", 0) != 0 && u.rfind("http://", 0) != 0) return "";
    return u;
}

bool is_valid_image_url(const std::string& url) {
    std::string u = safe_url(url, 512);
    if (u.empty()) return false;
    if (u.find("files.catbox.moe/") != std::string::npos) {
        std::string low = utf8_casefold(u);
        auto qpos = low.find('?');
        if (qpos != std::string::npos) low.resize(qpos);
        auto ends = [&](const char* ext) {
            size_t elen = std::char_traits<char>::length(ext);
            return low.size() >= elen && low.compare(low.size() - elen, elen, ext) == 0;
        };
        return ends(".png") || ends(".jpg") || ends(".jpeg") || ends(".webp") || ends(".gif");
    }
    return true;
}

std::string url_encode(const std::string& s, bool plus_for_space) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (plus_for_space && c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

std::string build_sc_search_url(const std::string& artist, const std::string& title) {
    std::string query = trim(artist + " " + title);
    auto cps = utf8_to_codepoints(query);
    for (size_t limit : {size_t{120}, size_t{80}, size_t{45}, size_t{25}}) {
        std::vector<uint32_t> sub = cps;
        if (sub.size() > limit) sub.resize(limit);
        std::string q = url_encode(trim(codepoints_to_utf8(sub)), true);
        std::string url = "https://soundcloud.com/search?q=" + q;
        if (url.size() <= 512) return url;
    }
    return "https://soundcloud.com/discover";
}

std::string strip_brackets(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    int paren = 0;
    int square = 0;
    for (char c : s) {
        if (c == '(') { ++paren; continue; }
        if (c == ')') { if (paren > 0) --paren; continue; }
        if (c == '[') { ++square; continue; }
        if (c == ']') { if (square > 0) --square; continue; }
        if (paren == 0 && square == 0) out.push_back(c);
    }
    return norm_cmp(out);
}

std::string norm_cmp(const std::string& s) {
    std::string folded = utf8_casefold(normalize_nfkc(s));
    std::string collapsed;
    collapsed.reserve(folded.size());
    bool prev_space = true;
    for (unsigned char c : folded) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!prev_space) {
                collapsed.push_back(' ');
                prev_space = true;
            }
        } else {
            collapsed.push_back(static_cast<char>(c));
            prev_space = false;
        }
    }
    if (!collapsed.empty() && collapsed.back() == ' ') collapsed.pop_back();
    return collapsed;
}

double similarity_ratio(const std::string& a, const std::string& b) {
    auto ca = utf8_to_codepoints(a);
    auto cb = utf8_to_codepoints(b);
    if (ca.empty() && cb.empty()) return 1.0;
    if (ca.empty() || cb.empty()) return 0.0;
    if (ca == cb) return 1.0;

    size_t n = ca.size();
    size_t m = cb.size();
    std::vector<size_t> prev(m + 1), cur(m + 1);
    for (size_t j = 0; j <= m; ++j) prev[j] = j;
    for (size_t i = 1; i <= n; ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= m; ++j) {
            size_t cost = (ca[i - 1] == cb[j - 1]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        std::swap(prev, cur);
    }
    size_t dist = prev[m];
    size_t denom = std::max(n, m);
    return 1.0 - static_cast<double>(dist) / static_cast<double>(denom);
}

std::pair<std::string, bool> detect_app_platform(const std::string& app_id_raw) {
    std::string low = utf8_casefold(app_id_raw);
    static const std::pair<const char*, const char*> kDedicated[] = {
        {"spotify", "Spotify"},
        {"yandex", "Яндекс Музыка"},
        {"soundcloud", "SoundCloud"},
        {"applemusic", "Apple Music"},
        {"itunes", "Apple Music"},
        {"aimp", "AIMP"},
        {"foobar", "foobar2000"},
        {"musicbee", "MusicBee"},
        {"tidal", "TIDAL"},
        {"deezer", "Deezer"},
        {"vk", "VK Музыка"},
        {"winamp", "Winamp"},
        {"strawberry", "Strawberry"},
        {"rhythmbox", "Rhythmbox"},
        {"clementine", "Clementine"},
        {"amberol", "Amberol"},
        {"elisa", "Elisa"},
        {"audacious", "Audacious"},
        {"ncspot", "Spotify"},
        {"spotifyd", "Spotify"},
    };
    for (const auto& kv : kDedicated) {
        if (low.find(kv.first) != std::string::npos) {
            return {kv.second, true};
        }
    }
    return {"SoundCloud", false};
}

bool looks_like_non_music(const std::string& title, const std::string& artist) {
    if (trim(artist).empty()) return true;
    std::string t = utf8_casefold(title);
    std::string a = utf8_casefold(artist);
    static const char* kPatterns[] = {
        "| tiktok", "tiktok search", "#shorts", "#reels", "#fyp", "log in |",
    };
    for (const char* pat : kPatterns) {
        if (t.find(pat) != std::string::npos || a.find(pat) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::pair<std::string, std::string> detect_image_ext_mime(const std::vector<uint8_t>& data,
                                                          const std::string& fallback_mime) {
    if (data.size() >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') {
        return {"png", "image/png"};
    }
    if (data.size() >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
        return {"jpg", "image/jpeg"};
    }
    if (data.size() >= 12 && data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F' &&
        data[8] == 'W' && data[9] == 'E' && data[10] == 'B' && data[11] == 'P') {
        return {"webp", "image/webp"};
    }
    if (data.size() >= 6 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F') {
        return {"gif", "image/gif"};
    }
    if (fallback_mime.find("png") != std::string::npos) {
        return {"png", "image/png"};
    }
    return {"jpg", "image/jpeg"};
}

}  // namespace scrpc
