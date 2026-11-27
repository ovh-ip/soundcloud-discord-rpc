#include "resolver.hpp"
#include "common.hpp"
#include "http_client.hpp"
#include "json.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace scrpc {

namespace {

std::string jstr(const json& obj, const char* key) {
    if (!obj.is_object() || !obj.contains(key)) return "";
    const auto& v = obj[key];
    return v.is_string() ? v.get<std::string>() : "";
}

double jnum(const json& obj, const char* key, double def = 0.0) {
    if (!obj.is_object() || !obj.contains(key)) return def;
    const auto& v = obj[key];
    return v.is_number() ? v.get<double>() : def;
}

bool jbool(const json& obj, const char* key, bool def = false) {
    if (!obj.is_object() || !obj.contains(key)) return def;
    const auto& v = obj[key];
    return v.is_boolean() ? v.get<bool>() : def;
}

std::string upgrade_sc_art(const std::string& url) {
    if (url.empty()) return "";
    size_t pos = url.rfind("-large.");
    if (pos != std::string::npos) {
        return url.substr(0, pos) + "-t500x500.jpg";
    }
    return url;
}

double score_sc_track(const json& item, const std::string& artist,
                      const std::string& title, double dur) {
    std::string t_title = norm_cmp(jstr(item, "title"));
    std::string t_user;
    if (item.contains("user") && item["user"].is_object()) {
        t_user = norm_cmp(jstr(item["user"], "username"));
    }
    std::string q_title = norm_cmp(title);
    std::string q_artist = norm_cmp(artist);
    if (t_title.empty() || q_title.empty()) return 0.0;

    double title_sim = similarity_ratio(q_title, t_title);
    double clean_sim = similarity_ratio(strip_brackets(q_title), strip_brackets(t_title));
    double best_sim = std::max(title_sim, clean_sim);
    if (t_title.find(q_title) != std::string::npos || q_title.find(t_title) != std::string::npos) {
        best_sim = std::max(best_sim, 0.88);
    }
    if (best_sim < 0.58) return 0.0;

    double score = best_sim * 60.0;
    if (!q_artist.empty()) {
        double user_sim = similarity_ratio(q_artist, t_user);
        if (q_artist == t_user) {
            score += 35.0;
        } else if (t_user.find(q_artist) != std::string::npos ||
                   q_artist.find(t_user) != std::string::npos ||
                   t_title.find(q_artist) != std::string::npos) {
            score += 24.0;
        } else if (user_sim >= 0.65) {
            score += user_sim * 25.0;
        }
    }

    double sc_dur = jnum(item, "duration", 0.0) / 1000.0;
    if (dur > 5.0 && sc_dur > 5.0) {
        double diff = std::abs(dur - sc_dur);
        if (diff <= 3.5) {
            score += 30.0;
        } else if (diff <= 8.0) {
            score += 12.0;
        } else if (diff > 25.0) {
            score -= 40.0;
        }
    }
    return score;
}

std::string find_client_id_in_js(const std::string& js) {
    size_t pos = 0;
    while ((pos = js.find("client_id", pos)) != std::string::npos) {
        pos += 9;
        while (pos < js.size() && (js[pos] == ' ' || js[pos] == '\t' || js[pos] == ':')) {
            ++pos;
        }
        if (pos < js.size() && js[pos] == '"') {
            ++pos;
            size_t end = pos;
            while (end < js.size() && std::isalnum(static_cast<unsigned char>(js[end]))) {
                ++end;
            }
            if (end - pos == 32 && end < js.size() && js[end] == '"') {
                return js.substr(pos, 32);
            }
        }
    }
    return "";
}

std::vector<std::string> extract_sc_asset_scripts(const std::string& html) {
    std::vector<std::string> urls;
    const std::string prefix = "https://a-v2.sndcdn.com/assets/";
    size_t pos = 0;
    while ((pos = html.find(prefix, pos)) != std::string::npos) {
        size_t end = html.find('"', pos);
        if (end == std::string::npos) break;
        std::string u = html.substr(pos, end - pos);
        if (u.size() > 3 && u.compare(u.size() - 3, 3, ".js") == 0) {
            urls.push_back(std::move(u));
        }
        pos = end + 1;
    }
    return urls;
}

std::string itunes_artwork(const std::string& artist, const std::string& title) {
    std::string q = url_encode(trim(artist + " " + strip_brackets(title)));
    std::string url = "https://itunes.apple.com/search?term=" + q + "&media=music&entity=song&limit=3";
    auto res = http_get(url, 5000);
    if (!res.ok()) return "";
    try {
        auto data = json::parse(res.body);
        if (data.contains("results") && data["results"].is_array()) {
            for (const auto& item : data["results"]) {
                double t_sim = similarity_ratio(strip_brackets(title), strip_brackets(jstr(item, "trackName")));
                double a_sim = similarity_ratio(norm_cmp(artist), norm_cmp(jstr(item, "artistName")));
                if (t_sim >= 0.72 && (artist.empty() || a_sim >= 0.55)) {
                    std::string art = jstr(item, "artworkUrl100");
                    if (!art.empty()) {
                        size_t p = art.find("100x100bb");
                        if (p != std::string::npos) art.replace(p, 9, "600x600bb");
                        return art;
                    }
                }
            }
        }
    } catch (...) {}
    return "";
}

std::string deezer_artwork(const std::string& artist, const std::string& title) {
    std::string q = url_encode(trim(artist + " " + strip_brackets(title)));
    std::string url = "https://api.deezer.com/search?q=" + q + "&limit=3";
    auto res = http_get(url, 5000);
    if (!res.ok()) return "";
    try {
        auto data = json::parse(res.body);
        if (data.contains("data") && data["data"].is_array()) {
            for (const auto& item : data["data"]) {
                double t_sim = similarity_ratio(strip_brackets(title), strip_brackets(jstr(item, "title")));
                std::string a_name;
                if (item.contains("artist") && item["artist"].is_object()) {
                    a_name = jstr(item["artist"], "name");
                }
                double a_sim = similarity_ratio(norm_cmp(artist), norm_cmp(a_name));
                if (t_sim >= 0.72 && (artist.empty() || a_sim >= 0.55)) {
                    if (item.contains("album") && item["album"].is_object()) {
                        std::string xl = jstr(item["album"], "cover_xl");
                        if (!xl.empty()) return xl;
                        std::string big = jstr(item["album"], "cover_big");
                        if (!big.empty()) return big;
                    }
                }
            }
        }
    } catch (...) {}
    return "";
}

std::string upload_catbox(const std::vector<uint8_t>& data, const std::string& mime) {
    auto [ext, real_mime] = detect_image_ext_mime(data, mime);
    auto res = http_post_multipart(
        "https://catbox.moe/user/api.php",
        {{"reqtype", "fileupload"}},
        "fileToUpload",
        "cover." + ext,
        real_mime,
        data,
        8000);
    if (!res.ok()) return "";
    std::string u = trim(res.body);
    if (u.rfind("https://files.catbox.moe/", 0) == 0 && is_valid_image_url(u)) {
        return u;
    }
    return "";
}

std::string upload_uguu(const std::vector<uint8_t>& data, const std::string& mime) {
    auto [ext, real_mime] = detect_image_ext_mime(data, mime);
    auto res = http_post_multipart(
        "https://uguu.se/upload",
        {},
        "files[]",
        "cover." + ext,
        real_mime,
        data,
        8000);
    if (!res.ok()) return "";
    try {
        auto parsed = json::parse(res.body);
        if (parsed.value("success", false) && parsed.contains("files") && parsed["files"].is_array() &&
            !parsed["files"].empty()) {
            return parsed["files"][0].value("url", "");
        }
    } catch (...) {}
    return "";
}

}  // namespace

TrackResolver::TrackResolver() {
    cache_path_ = (fs::path(get_data_dir()) / "track_cache.json").string();
}

std::string TrackResolver::get_sc_client_id(bool force_refresh) {
    if (!sc_client_id_.empty() && !force_refresh) return sc_client_id_;
    auto page = http_get("https://soundcloud.com/", 6000);
    if (!page.ok()) return "";
    auto scripts = extract_sc_asset_scripts(page.body);
    for (auto it = scripts.rbegin(); it != scripts.rend(); ++it) {
        auto js = http_get(*it, 6000);
        if (!js.ok()) continue;
        std::string cid = find_client_id_in_js(js.body);
        if (!cid.empty()) {
            sc_client_id_ = cid;
            return sc_client_id_;
        }
    }
    return "";
}

bool TrackResolver::search_soundcloud(const std::string& artist, const std::string& title,
                                      double dur, TrackInfo& out) {
    std::string cid = get_sc_client_id(false);
    if (cid.empty()) return false;

    std::vector<std::string> queries;
    std::string full_q = trim(artist + " " + title);
    if (!full_q.empty()) queries.push_back(full_q);
    std::string clean_q = trim(artist + " " + strip_brackets(title));
    if (!clean_q.empty() && clean_q != full_q) queries.push_back(clean_q);

    json items = json::array();
    for (size_t idx = 0; idx < queries.size(); ++idx) {
        std::string url = "https://api-v2.soundcloud.com/search/tracks?q=" +
                          url_encode(queries[idx]) + "&client_id=" + cid + "&limit=8";
        auto res = http_get(url, 6000);
        if ((res.status == 401 || res.status == 403) && idx == 0) {
            cid = get_sc_client_id(true);
            if (cid.empty()) return false;
            url = "https://api-v2.soundcloud.com/search/tracks?q=" +
                  url_encode(queries[idx]) + "&client_id=" + cid + "&limit=8";
            res = http_get(url, 6000);
        }
        if (res.ok()) {
            try {
                auto parsed = json::parse(res.body);
                if (parsed.contains("collection") && parsed["collection"].is_array() &&
                    !parsed["collection"].empty()) {
                    items = parsed["collection"];
                    break;
                }
            } catch (...) {}
        }
    }

    if (items.empty()) return false;

    const json* best_item = nullptr;
    double best_score = 0.0;
    for (const auto& item : items) {
        double sc = score_sc_track(item, artist, title, dur);
        if (sc > best_score) {
            best_score = sc;
            best_item = &item;
        }
    }
    if (!best_item || best_score < 68.0) return false;

    std::string art;
    if (best_item->contains("artwork_url") && (*best_item)["artwork_url"].is_string()) {
        art = upgrade_sc_art((*best_item)["artwork_url"].get<std::string>());
    }
    if (art.empty() && best_item->contains("user") && (*best_item)["user"].is_object()) {
        const auto& u = (*best_item)["user"];
        if (u.contains("avatar_url") && u["avatar_url"].is_string()) {
            std::string av = u["avatar_url"].get<std::string>();
            if (av.find("default_avatar") == std::string::npos) {
                art = upgrade_sc_art(av);
            }
        }
    }

    out.art = art;
    if (best_item->contains("permalink_url") && (*best_item)["permalink_url"].is_string()) {
        out.track_url = (*best_item)["permalink_url"].get<std::string>();
    }
    if (best_item->contains("user") && (*best_item)["user"].is_object()) {
        const auto& u = (*best_item)["user"];
        if (u.contains("permalink_url") && u["permalink_url"].is_string()) {
            out.artist_url = u["permalink_url"].get<std::string>();
        }
    }
    if (best_item->contains("genre") && (*best_item)["genre"].is_string()) {
        out.genre = trim((*best_item)["genre"].get<std::string>());
    }
    out.sc_dur = best_item->value("duration", 0.0) / 1000.0;
    out.temp = false;
    return true;
}

TrackInfo TrackResolver::resolve(const MediaSessionInfo& cur) {
    std::string cache_key = cur.platform + "|" + utf8_casefold(cur.artist) + "|" + utf8_casefold(cur.title);
    double now = now_unix_sec();

    json cache = json::object();
    try {
        std::ifstream in(cache_path_, std::ios::binary);
        if (in) {
            in >> cache;
            if (!cache.is_object()) cache = json::object();
        }
    } catch (...) {
        cache = json::object();
    }

    if (cache.contains(cache_key) && cache[cache_key].is_object()) {
        const auto& c = cache[cache_key];
        bool is_temp = jbool(c, "temp", false);
        double ts = jnum(c, "ts", 0.0);
        std::string cached_art = jstr(c, "art");
        if (!(is_temp && now - ts > kTempArtTtlSec) &&
            (cached_art.empty() || is_valid_image_url(cached_art))) {
            TrackInfo hit;
            hit.art = cached_art;
            hit.track_url = jstr(c, "track_url");
            hit.artist_url = jstr(c, "artist_url");
            hit.genre = jstr(c, "genre");
            hit.sc_dur = jnum(c, "sc_dur", 0.0);
            hit.temp = is_temp;
            hit.ts = ts;
            return hit;
        }
    }

    TrackInfo info;
    info.ts = now;

    if (cur.platform == "SoundCloud") {
        if (search_soundcloud(cur.artist, cur.title, cur.dur_sec, info) && !info.art.empty()) {
            log_line("Найдено в SoundCloud: " + info.track_url);
        }
    }

    if (info.art.empty() && !cur.art_url.empty() && is_valid_image_url(cur.art_url)) {
        info.art = upgrade_sc_art(cur.art_url);
        log_line("Обложка взята напрямую из плеера");
    }

    if (info.art.empty()) {
        std::vector<uint8_t> thumb_bytes;
        std::string thumb_mime;
        bool has_thumb = cur.load_thumbnail ? cur.load_thumbnail(thumb_bytes, thumb_mime) : false;

        if (has_thumb && !thumb_bytes.empty()) {
            info.art = upload_catbox(thumb_bytes, thumb_mime);
            if (!info.art.empty()) {
                log_line("Обложка загружена с плеера (catbox)");
            }
        }
        if (info.art.empty()) {
            info.art = itunes_artwork(cur.artist, cur.title);
            if (!info.art.empty()) {
                log_line("Обложка найдена в iTunes");
            }
        }
        if (info.art.empty()) {
            info.art = deezer_artwork(cur.artist, cur.title);
            if (!info.art.empty()) {
                log_line("Обложка найдена в Deezer");
            }
        }
        if (info.art.empty() && has_thumb && !thumb_bytes.empty()) {
            info.art = upload_uguu(thumb_bytes, thumb_mime);
            if (!info.art.empty()) {
                info.temp = true;
                log_line("Обложка загружена с плеера (uguu)");
            }
        }
    }

    if (!info.art.empty() || !info.track_url.empty()) {
        if (!info.temp) {
            cache[cache_key] = {
                {"art", info.art},
                {"track_url", info.track_url},
                {"artist_url", info.artist_url},
                {"genre", info.genre},
                {"sc_dur", info.sc_dur},
                {"temp", false},
                {"ts", info.ts},
            };
            if (cache.size() > static_cast<size_t>(kMaxCacheEntries)) {
                std::vector<std::pair<double, std::string>> keys;
                for (auto it = cache.begin(); it != cache.end(); ++it) {
                    keys.emplace_back(it.value().value("ts", 0.0), it.key());
                }
                std::sort(keys.begin(), keys.end());
                size_t to_erase = keys.size() - static_cast<size_t>(kMaxCacheEntries);
                for (size_t i = 0; i < to_erase; ++i) {
                    cache.erase(keys[i].second);
                }
            }
            try {
                std::ofstream out(cache_path_, std::ios::binary | std::ios::trunc);
                if (out) out << cache.dump();
            } catch (...) {}
        }
    } else {
        log_line("Обложку не нашел — использую иконку SoundCloud");
    }

    return info;
}

}  // namespace scrpc
