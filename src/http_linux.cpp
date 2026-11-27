#include "http_client.hpp"
#include "common.hpp"

#include <curl/curl.h>

#include <mutex>
#include <string>

namespace scrpc {

namespace {

std::once_flag g_curl_init_once;

void ensure_curl_init() {
    std::call_once(g_curl_init_once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

size_t write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    size_t total = size * nmemb;
    if (out->size() + total > 16 * 1024 * 1024) return 0;
    out->append(ptr, total);
    return total;
}

}  // namespace

HttpResponse http_get(const std::string& url, int timeout_ms) {
    ensure_curl_init();
    HttpResponse resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "curl_easy_init failed";
        return resp;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout_ms));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeout_ms));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK) {
        resp.error = curl_easy_strerror(rc);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status);
    }
    curl_easy_cleanup(curl);
    return resp;
}

HttpResponse http_post_multipart(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& fields,
    const std::string& file_field,
    const std::string& filename,
    const std::string& file_mime,
    const std::vector<uint8_t>& file_data,
    int timeout_ms) {
    ensure_curl_init();
    HttpResponse resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "curl_easy_init failed";
        return resp;
    }

    curl_mime* mime = curl_mime_init(curl);
    for (const auto& kv : fields) {
        curl_mimepart* part = curl_mime_addpart(mime);
        curl_mime_name(part, kv.first.c_str());
        curl_mime_data(part, kv.second.c_str(), kv.second.size());
    }
    curl_mimepart* fpart = curl_mime_addpart(mime);
    curl_mime_name(fpart, file_field.c_str());
    curl_mime_filename(fpart, filename.c_str());
    curl_mime_type(fpart, file_mime.c_str());
    curl_mime_data(fpart, reinterpret_cast<const char*>(file_data.data()), file_data.size());

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout_ms));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeout_ms));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK) {
        resp.error = curl_easy_strerror(rc);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status);
    }
    curl_mime_free(mime);
    curl_easy_cleanup(curl);
    return resp;
}

}  // namespace scrpc
