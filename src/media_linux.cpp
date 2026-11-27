#include "media_source.hpp"
#include "common.hpp"

#include <dbus/dbus.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <string>
#include <tuple>
#include <vector>

namespace scrpc {

namespace {

DBusConnection* g_bus = nullptr;

DBusConnection* get_session_bus() {
    if (g_bus && dbus_connection_get_is_connected(g_bus)) return g_bus;
    if (g_bus) {
        dbus_connection_unref(g_bus);
        g_bus = nullptr;
    }
    DBusError err;
    dbus_error_init(&err);
    g_bus = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (dbus_error_is_set(&err)) {
        dbus_error_free(&err);
        g_bus = nullptr;
    }
    return g_bus;
}

bool is_ignored_video_player(const std::string& bus_name) {
    std::string low = utf8_casefold(bus_name);
    static const char* kVideoPlayers[] = {
        ".vlc", ".mpv", ".totem", ".celluloid", ".smplayer", ".kodi", ".haruna", ".dragon",
    };
    for (const char* p : kVideoPlayers) {
        if (low.find(p) != std::string::npos) return true;
    }
    return false;
}

bool looks_like_video_url(const std::string& url) {
    std::string low = utf8_casefold(url);
    return low.find("tiktok.com") != std::string::npos ||
           low.find("youtube.com/shorts") != std::string::npos ||
           low.find("twitch.tv") != std::string::npos;
}

std::string url_decode_file_path(const std::string& url) {
    if (url.rfind("file://", 0) != 0) return "";
    std::string raw = url.substr(7);
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size() &&
            std::isxdigit(static_cast<unsigned char>(raw[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(raw[i + 2]))) {
            unsigned int val = 0;
            std::sscanf(raw.substr(i + 1, 2).c_str(), "%x", &val);
            out.push_back(static_cast<char>(val));
            i += 2;
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

bool read_local_file_bytes(const std::string& path, std::vector<uint8_t>& out_bytes, std::string& out_mime) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    auto sz = in.tellg();
    if (sz <= 0 || sz > 10 * 1024 * 1024) return false;
    in.seekg(0);
    out_bytes.resize(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(out_bytes.data()), sz)) return false;
    out_mime = detect_image_ext_mime(out_bytes).second;
    return !out_bytes.empty();
}

std::vector<std::string> list_mpris_names(DBusConnection* bus) {
    std::vector<std::string> names;
    DBusMessage* msg = dbus_message_new_method_call(
        "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames");
    if (!msg) return names;
    DBusError err;
    dbus_error_init(&err);
    DBusMessage* reply = dbus_connection_send_with_reply_and_block(bus, msg, 1000, &err);
    dbus_message_unref(msg);
    if (dbus_error_is_set(&err) || !reply) {
        dbus_error_free(&err);
        if (reply) dbus_message_unref(reply);
        return names;
    }

    DBusMessageIter iter, arr;
    if (dbus_message_iter_init(reply, &iter) &&
        dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&iter, &arr);
        while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
            const char* s = nullptr;
            dbus_message_iter_get_basic(&arr, &s);
            if (s && std::string(s).rfind("org.mpris.MediaPlayer2.", 0) == 0) {
                names.emplace_back(s);
            }
            dbus_message_iter_next(&arr);
        }
    }
    dbus_message_unref(reply);
    return names;
}

bool get_mpris_property(DBusConnection* bus, const std::string& service,
                        const char* prop, DBusMessage** out_reply) {
    DBusMessage* msg = dbus_message_new_method_call(
        service.c_str(), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get");
    if (!msg) return false;
    const char* iface = "org.mpris.MediaPlayer2.Player";
    dbus_message_append_args(msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusError err;
    dbus_error_init(&err);
    *out_reply = dbus_connection_send_with_reply_and_block(bus, msg, 1000, &err);
    dbus_message_unref(msg);
    if (dbus_error_is_set(&err) || !*out_reply) {
        dbus_error_free(&err);
        if (*out_reply) dbus_message_unref(*out_reply);
        *out_reply = nullptr;
        return false;
    }
    return true;
}

bool read_string_variant(DBusMessageIter* var, std::string& out) {
    if (dbus_message_iter_get_arg_type(var) != DBUS_TYPE_VARIANT) return false;
    DBusMessageIter sub;
    dbus_message_iter_recurse(var, &sub);
    if (dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_STRING) {
        const char* s = nullptr;
        dbus_message_iter_get_basic(&sub, &s);
        if (s) out = s;
        return true;
    }
    return false;
}

bool read_double_variant(DBusMessageIter* var, double& out) {
    if (dbus_message_iter_get_arg_type(var) != DBUS_TYPE_VARIANT) return false;
    DBusMessageIter sub;
    dbus_message_iter_recurse(var, &sub);
    if (dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_DOUBLE) {
        dbus_message_iter_get_basic(&sub, &out);
        return true;
    }
    return false;
}

bool read_int64_variant(DBusMessageIter* var, int64_t& out) {
    if (dbus_message_iter_get_arg_type(var) != DBUS_TYPE_VARIANT) return false;
    DBusMessageIter sub;
    dbus_message_iter_recurse(var, &sub);
    int t = dbus_message_iter_get_arg_type(&sub);
    if (t == DBUS_TYPE_INT64) {
        dbus_message_iter_get_basic(&sub, &out);
        return true;
    }
    if (t == DBUS_TYPE_UINT64) {
        uint64_t u = 0;
        dbus_message_iter_get_basic(&sub, &u);
        out = static_cast<int64_t>(u);
        return true;
    }
    return false;
}

}  // namespace

void init_media_backend() {
    get_session_bus();
}

void shutdown_media_backend() {
    if (g_bus) {
        dbus_connection_unref(g_bus);
        g_bus = nullptr;
    }
}

std::optional<MediaSessionInfo> read_media_session() {
    DBusConnection* bus = get_session_bus();
    if (!bus) return std::nullopt;

    auto services = list_mpris_names(bus);
    if (services.empty()) return std::nullopt;

    struct Candidate {
        std::tuple<int, int> priority;
        MediaSessionInfo info;
    };
    std::vector<Candidate> cands;

    for (const auto& svc : services) {
        if (is_ignored_video_player(svc)) continue;

        DBusMessage* st_reply = nullptr;
        if (!get_mpris_property(bus, svc, "PlaybackStatus", &st_reply)) continue;
        std::string pb_str;
        {
            DBusMessageIter it;
            if (dbus_message_iter_init(st_reply, &it)) read_string_variant(&it, pb_str);
        }
        dbus_message_unref(st_reply);

        PlaybackState st = PlaybackState::None;
        if (pb_str == "Playing") st = PlaybackState::Playing;
        else if (pb_str == "Paused") st = PlaybackState::Paused;
        else continue;

        auto [platform, is_dedicated] = detect_app_platform(svc);

        DBusMessage* meta_reply = nullptr;
        if (!get_mpris_property(bus, svc, "Metadata", &meta_reply)) continue;

        std::string title, artist, album, art_url, track_url;
        int64_t length_us = 0;

        DBusMessageIter root, var, dict;
        if (dbus_message_iter_init(meta_reply, &root) &&
            dbus_message_iter_get_arg_type(&root) == DBUS_TYPE_VARIANT) {
            dbus_message_iter_recurse(&root, &var);
            if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&var, &dict);
                while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
                    DBusMessageIter entry, val;
                    dbus_message_iter_recurse(&dict, &entry);
                    if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
                        const char* key_c = nullptr;
                        dbus_message_iter_get_basic(&entry, &key_c);
                        std::string key = key_c ? key_c : "";
                        dbus_message_iter_next(&entry);
                        if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
                            val = entry;
                            if (key == "xesam:title") {
                                read_string_variant(&val, title);
                            } else if (key == "xesam:album") {
                                read_string_variant(&val, album);
                            } else if (key == "mpris:artUrl") {
                                read_string_variant(&val, art_url);
                            } else if (key == "xesam:url") {
                                read_string_variant(&val, track_url);
                            } else if (key == "mpris:length") {
                                read_int64_variant(&val, length_us);
                            } else if (key == "xesam:artist") {
                                DBusMessageIter sub, arr;
                                dbus_message_iter_recurse(&val, &sub);
                                if (dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_ARRAY) {
                                    dbus_message_iter_recurse(&sub, &arr);
                                    while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
                                        const char* a = nullptr;
                                        dbus_message_iter_get_basic(&arr, &a);
                                        if (a && *a) {
                                            if (!artist.empty()) artist += ", ";
                                            artist += a;
                                        }
                                        dbus_message_iter_next(&arr);
                                    }
                                } else if (dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_STRING) {
                                    const char* a = nullptr;
                                    dbus_message_iter_get_basic(&sub, &a);
                                    if (a) artist = a;
                                }
                            }
                        }
                    }
                    dbus_message_iter_next(&dict);
                }
            }
        }
        dbus_message_unref(meta_reply);

        title = normalize_nfkc(title);
        artist = normalize_nfkc(artist);
        album = normalize_nfkc(album);
        if (title.empty() && artist.empty()) continue;

        if (!is_dedicated) {
            if (looks_like_video_url(track_url) || looks_like_non_music(title, artist)) continue;
        }

        double rate = 1.0;
        DBusMessage* rate_reply = nullptr;
        if (get_mpris_property(bus, svc, "Rate", &rate_reply)) {
            DBusMessageIter it;
            if (dbus_message_iter_init(rate_reply, &it)) {
                double r = 1.0;
                if (read_double_variant(&it, r) && r > 0.0) rate = r;
            }
            dbus_message_unref(rate_reply);
        }

        int64_t pos_us = 0;
        DBusMessage* pos_reply = nullptr;
        if (get_mpris_property(bus, svc, "Position", &pos_reply)) {
            DBusMessageIter it;
            if (dbus_message_iter_init(pos_reply, &it)) read_int64_variant(&it, pos_us);
            dbus_message_unref(pos_reply);
        }

        MediaSessionInfo info;
        info.status = st;
        info.title = title;
        info.artist = artist;
        info.album = album;
        info.platform = platform;
        if (art_url.rfind("https://", 0) == 0 || art_url.rfind("http://", 0) == 0) {
            info.art_url = art_url;
        } else if (art_url.rfind("file://", 0) == 0) {
            std::string fpath = url_decode_file_path(art_url);
            if (!fpath.empty()) {
                info.load_thumbnail = [fpath](std::vector<uint8_t>& bytes, std::string& mime) {
                    return read_local_file_bytes(fpath, bytes, mime);
                };
            }
        }
        if (track_url.rfind("https://soundcloud.com/", 0) == 0) {
            info.track_hint_url = track_url;
        }

        info.pos_sec = std::max(0.0, static_cast<double>(pos_us) / 1000000.0);
        info.dur_sec = (length_us > 0) ? (static_cast<double>(length_us) / 1000000.0 / rate) : 0.0;
        info.start_ts = now_unix_sec() - (info.pos_sec / rate);

        int p0 = (st == PlaybackState::Playing) ? 0 : 1;
        int p1 = is_dedicated ? 0 : 1;
        cands.push_back({{p0, p1}, std::move(info)});
    }

    if (cands.empty()) return std::nullopt;
    std::sort(cands.begin(), cands.end(),
              [](const Candidate& a, const Candidate& b) { return a.priority < b.priority; });
    return cands[0].info;
}

}  // namespace scrpc
