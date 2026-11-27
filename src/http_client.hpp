#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace scrpc {

struct HttpResponse {
    long status = 0;
    std::string body;
    std::string error;
    bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

HttpResponse http_get(const std::string& url, int timeout_ms = 6000);

HttpResponse http_post_multipart(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& fields,
    const std::string& file_field,
    const std::string& filename,
    const std::string& file_mime,
    const std::vector<uint8_t>& file_data,
    int timeout_ms = 8000);

}  // namespace scrpc
