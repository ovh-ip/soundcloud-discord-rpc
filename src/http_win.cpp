#include "http_client.hpp"
#include "common.hpp"

#include <windows.h>
#include <winhttp.h>

#include <string>
#include <vector>

namespace scrpc {

namespace {

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

struct ParsedUrl {
    std::wstring host;
    std::wstring path;
    INTERNET_PORT port = 0;
    bool https = true;
    bool ok = false;
};

ParsedUrl crack_url(const std::string& url) {
    ParsedUrl out;
    std::wstring wurl = utf8_to_wide(url);
    if (wurl.empty()) return out;

    wchar_t host[512] = {};
    wchar_t path[4096] = {};
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return out;
    }
    out.host = host;
    out.path = path[0] ? path : L"/";
    out.port = uc.nPort;
    out.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.ok = !out.host.empty();
    return out;
}

HttpResponse do_request(const std::string& url, const wchar_t* method,
                        const std::wstring& extra_headers,
                        const void* body, DWORD body_len, int timeout_ms) {
    HttpResponse resp;
    ParsedUrl pu = crack_url(url);
    if (!pu.ok) {
        resp.error = "Invalid URL";
        return resp;
    }

    std::wstring wua = utf8_to_wide(kUserAgent);
    HINTERNET hSession = WinHttpOpen(wua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        resp.error = "WinHttpOpen failed";
        return resp;
    }

    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    HINTERNET hConn = WinHttpConnect(hSession, pu.host.c_str(), pu.port, 0);
    if (!hConn) {
        resp.error = "WinHttpConnect failed";
        WinHttpCloseHandle(hSession);
        return resp;
    }

    DWORD flags = pu.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, method, pu.path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        resp.error = "WinHttpOpenRequest failed";
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    const wchar_t* hdrs = extra_headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra_headers.c_str();
    DWORD hdrs_len = extra_headers.empty() ? 0 : static_cast<DWORD>(extra_headers.size());
    BOOL ok = WinHttpSendRequest(hReq, hdrs, hdrs_len,
                                 const_cast<void*>(body), body_len, body_len, 0);
    if (!ok || !WinHttpReceiveResponse(hReq, nullptr)) {
        resp.error = "WinHttpSend/Receive failed (" + std::to_string(GetLastError()) + ")";
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    DWORD status_code = 0;
    DWORD sc_size = sizeof(status_code);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sc_size, WINHTTP_NO_HEADER_INDEX);
    resp.status = static_cast<long>(status_code);

    constexpr size_t kMaxBody = 16 * 1024 * 1024;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail) || avail == 0) break;
        if (resp.body.size() + avail > kMaxBody) break;
        size_t old_sz = resp.body.size();
        resp.body.resize(old_sz + avail);
        DWORD got = 0;
        if (!WinHttpReadData(hReq, resp.body.data() + old_sz, avail, &got)) break;
        resp.body.resize(old_sz + got);
        if (got == 0) break;
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSession);
    return resp;
}

}  // namespace

HttpResponse http_get(const std::string& url, int timeout_ms) {
    return do_request(url, L"GET", L"", nullptr, 0, timeout_ms);
}

HttpResponse http_post_multipart(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& fields,
    const std::string& file_field,
    const std::string& filename,
    const std::string& file_mime,
    const std::vector<uint8_t>& file_data,
    int timeout_ms) {
    const std::string boundary = "----ScRpcCppBoundary8f2a9c";
    std::string body;
    body.reserve(file_data.size() + 512);

    for (const auto& kv : fields) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"" + kv.first + "\"\r\n\r\n";
        body += kv.second + "\r\n";
    }
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"" + file_field + "\"; filename=\"" + filename + "\"\r\n";
    body += "Content-Type: " + file_mime + "\r\n\r\n";
    body.append(reinterpret_cast<const char*>(file_data.data()), file_data.size());
    body += "\r\n--" + boundary + "--\r\n";

    std::wstring hdr = L"Content-Type: multipart/form-data; boundary=" + utf8_to_wide(boundary) + L"\r\n";
    return do_request(url, L"POST", hdr, body.data(), static_cast<DWORD>(body.size()), timeout_ms);
}

}  // namespace scrpc
