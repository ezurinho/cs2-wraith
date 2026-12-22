#include "update.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <nlohmann/json.hpp>
#include <vector>

namespace wraith {
namespace {

using json = nlohmann::json;

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

std::wstring widen_ascii(std::string_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (const char c : s) out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return out;
}

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool is_hex64(std::string_view s) {
    if (s.size() != 64) return false;
    for (const char c : s) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) return false;
    }
    return true;
}

std::filesystem::path update_dir_of(const std::filesystem::path& exe_dir) {
    return exe_dir / "update";
}

void remove_quiet(const std::filesystem::path& p) {
    std::error_code ec;
    std::filesystem::remove(p, ec);
}

void cleanup_staging(const std::filesystem::path& update_dir) {
    remove_quiet(update_dir / "pending.json");
    remove_quiet(update_dir / "pending.json.tmp");
    remove_quiet(update_dir / "cs2-wraith.exe.download");
    remove_quiet(update_dir / "cs2-wraith.exe.staged");
    remove_quiet(update_dir / "offsets.json.download");
    remove_quiet(update_dir / "offsets.json.staged");
}

struct ApplyLock {
    HANDLE h = INVALID_HANDLE_VALUE;
    std::filesystem::path path;
    ~ApplyLock() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        remove_quiet(path);
    }
};

bool read_file_limited(const std::filesystem::path& file, uint64_t max_bytes, std::string& out, std::string& err) {
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) {
        err = "cannot open " + file.filename().string();
        return false;
    }
    if (size > max_bytes) {
        err = "file too large: " + file.filename().string();
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        err = "cannot open " + file.filename().string();
        return false;
    }
    out.assign(static_cast<size_t>(size), '\0');
    if (size > 0 && !in.read(out.data(), static_cast<std::streamsize>(size))) {
        err = "read failed: " + file.filename().string();
        return false;
    }
    return true;
}

bool write_file_atomic(const std::filesystem::path& file, std::string_view data, std::string& err) {
    const auto tmp = file.parent_path() / (file.filename().string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            err = "cannot write " + tmp.filename().string();
            return false;
        }
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        if (!out.good()) {
            err = "write failed for " + tmp.filename().string();
            return false;
        }
    }
    if (!MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        err = "cannot replace " + file.filename().string();
        return false;
    }
    return true;
}

struct ParsedUrl {
    std::wstring host;
    INTERNET_PORT port = 0;
    std::wstring path;
    bool secure = false;
};

bool parse_url(std::string_view url, bool allow_local_http, ParsedUrl& out) {
    if (!url_allowed(url, allow_local_http)) return false;
    std::string_view rest;
    if (url.rfind("https://", 0) == 0) {
        out.secure = true;
        out.port = INTERNET_DEFAULT_HTTPS_PORT;
        rest = url.substr(8);
    } else if (url.rfind("http://", 0) == 0) {
        out.secure = false;
        out.port = INTERNET_DEFAULT_HTTP_PORT;
        rest = url.substr(7);
    } else {
        return false;
    }
    const std::size_t slash = rest.find('/');
    std::string_view authority = slash == std::string_view::npos ? rest : rest.substr(0, slash);
    const std::string_view path = slash == std::string_view::npos ? std::string_view("/") : rest.substr(slash);
    const std::size_t colon = authority.rfind(':');
    if (colon != std::string_view::npos) {
        const std::string_view port_text = authority.substr(colon + 1);
        unsigned long port = 0;
        if (port_text.empty() || port_text.size() > 5) return false;
        for (const char c : port_text) {
            if (c < '0' || c > '9') return false;
            port = port * 10 + static_cast<unsigned long>(c - '0');
        }
        if (port < 1 || port > 65535) return false;
        out.port = static_cast<INTERNET_PORT>(port);
        authority = authority.substr(0, colon);
    }
    if (authority.empty()) return false;
    out.host = widen_ascii(authority);
    out.path = widen_ascii(path);
    return true;
}

struct WinHttpHandle {
    HINTERNET h = nullptr;
    WinHttpHandle() = default;
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    ~WinHttpHandle() {
        if (h) WinHttpCloseHandle(h);
    }
};

bool query_header_string(HINTERNET request, DWORD info, std::wstring& out) {
    DWORD len = 0;
    WinHttpQueryHeaders(request, info, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &len, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0) return false;
    std::wstring buf(static_cast<size_t>(len) / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, info, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(), &len, WINHTTP_NO_HEADER_INDEX)) {
        return false;
    }
    if (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    out = buf;
    return true;
}

// One GET with manual redirects. Every hop has to pass url_allowed.
bool http_fetch(std::string_view url, uint64_t max_bytes, bool allow_local_http,
                const std::function<bool(const char*, size_t)>& sink, int& status_out, std::string& err) {
    status_out = 0;
    std::string current(url);
    for (int hop = 0; hop <= 5; ++hop) {
        ParsedUrl parsed;
        if (!parse_url(current, allow_local_http, parsed)) {
            err = "url not allowed";
            return false;
        }
        WinHttpHandle session;
        const std::wstring agent = L"cs2-wraith/" + widen_ascii(kWraithVersion);
        const DWORD access = parsed.host == L"127.0.0.1" ? WINHTTP_ACCESS_TYPE_NO_PROXY
                                                         : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
        session.h = WinHttpOpen(agent.c_str(), access, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session.h) {
            session.h = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
        }
        if (!session.h) {
            err = "winhttp open failed";
            return false;
        }
        WinHttpSetTimeouts(session.h, 8000, 8000, 15000, 15000);

        WinHttpHandle connect;
        connect.h = WinHttpConnect(session.h, parsed.host.c_str(), parsed.port, 0);
        if (!connect.h) {
            err = "winhttp connect failed";
            return false;
        }
        WinHttpHandle request;
        request.h = WinHttpOpenRequest(connect.h, L"GET", parsed.path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, parsed.secure ? WINHTTP_FLAG_SECURE : 0);
        if (!request.h) {
            err = "winhttp request failed";
            return false;
        }
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
        const wchar_t* headers = L"Accept: application/vnd.github+json\r\n";
        if (!WinHttpSendRequest(request.h, headers, static_cast<DWORD>(-1), nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.h, nullptr)) {
            err = "http request failed (" + std::to_string(GetLastError()) + ")";
            return false;
        }
        DWORD status = 0;
        DWORD status_len = sizeof(status);
        if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_len, WINHTTP_NO_HEADER_INDEX)) {
            err = "http status missing";
            return false;
        }
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            std::wstring location;
            if (!query_header_string(request.h, WINHTTP_QUERY_LOCATION, location) || location.empty()) {
                err = "redirect without location";
                return false;
            }
            std::string next;
            for (const wchar_t w : location) {
                if (w > 0x7f) {
                    err = "bad redirect location";
                    return false;
                }
                next.push_back(static_cast<char>(w));
            }
            current = next;
            continue;
        }
        if (status != 200) {
            status_out = static_cast<int>(status);
            err = "http status " + std::to_string(status);
            return false;
        }
        std::wstring cl;
        if (query_header_string(request.h, WINHTTP_QUERY_CONTENT_LENGTH, cl)) {
            uint64_t declared = 0;
            if (cl.empty()) {
                err = "bad content length";
                return false;
            }
            for (const wchar_t w : cl) {
                if (w < L'0' || w > L'9') {
                    err = "bad content length";
                    return false;
                }
                declared = declared * 10 + static_cast<uint64_t>(w - L'0');
                if (declared > max_bytes) {
                    err = "response too large";
                    return false;
                }
            }
        }
        uint64_t total = 0;
        std::vector<char> buf(16 * 1024);
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(request.h, &avail)) {
                err = "http read failed";
                return false;
            }
            if (avail == 0) break;
            const DWORD want = avail < buf.size() ? avail : static_cast<DWORD>(buf.size());
            DWORD got = 0;
            if (!WinHttpReadData(request.h, buf.data(), want, &got)) {
                err = "http read failed";
                return false;
            }
            if (got == 0) break;
            if (total + got > max_bytes) {
                err = "response too large";
                return false;
            }
            if (!sink(buf.data(), got)) {
                err = "write failed";
                return false;
            }
            total += got;
        }
        status_out = static_cast<int>(status);
        return true;
    }
    err = "too many redirects";
    return false;
}

}  // namespace

const UpdateAsset* ReleaseInfo::find_asset(std::string_view name) const {
    for (const auto& a : assets) {
        if (a.name == name) return &a;
    }
    return nullptr;
}

bool parse_semver(std::string_view text, Semver& out) {
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) text.remove_prefix(1);
    int parts[3] = {0, 0, 0};
    std::size_t pos = 0;
    for (int i = 0; i < 3; ++i) {
        const std::size_t start = pos;
        int value = 0;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            value = value * 10 + (text[pos] - '0');
            if (value > 1000000) return false;
            ++pos;
        }
        const std::size_t digits = pos - start;
        if (digits == 0 || digits > 7) return false;
        if (digits > 1 && text[start] == '0') return false;
        parts[i] = value;
        if (i < 2) {
            if (pos >= text.size() || text[pos] != '.') return false;
            ++pos;
        }
    }
    if (pos != text.size()) return false;
    out = Semver{parts[0], parts[1], parts[2]};
    return true;
}

int compare_semver(const Semver& a, const Semver& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    return 0;
}

bool url_allowed(std::string_view url, bool allow_local_http) {
    if (url.empty() || url.size() > 4096) return false;
    for (const char c : url) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u <= 0x20 || u >= 0x7f) return false;
    }
    if (allow_local_http && url.rfind("http://127.0.0.1:", 0) == 0) {
        std::size_t pos = 17;
        std::size_t digits = 0;
        unsigned long port = 0;
        while (pos < url.size() && url[pos] >= '0' && url[pos] <= '9' && digits < 6) {
            port = port * 10 + static_cast<unsigned long>(url[pos] - '0');
            ++pos;
            ++digits;
        }
        return digits > 0 && port >= 1 && port <= 65535 && pos < url.size() && url[pos] == '/';
    }
    constexpr std::string_view kHttps = "https://";
    if (url.rfind(kHttps, 0) != 0) return false;
    const std::string_view rest = url.substr(kHttps.size());
    const std::size_t slash = rest.find('/');
    if (slash == std::string_view::npos || slash == 0) return false;
    const std::string_view host = rest.substr(0, slash);
    const std::string_view path = rest.substr(slash);
    if (host.find('@') != std::string_view::npos || host.find(':') != std::string_view::npos) return false;
    if (host == "api.github.com") {
        return path.rfind("/repos/ezurinho/cs2-wraith/", 0) == 0;
    }
    if (host == "github.com") {
        return path.rfind("/ezurinho/cs2-wraith/", 0) == 0;
    }
    if (host == "objects.githubusercontent.com" || host == "release-assets.githubusercontent.com") {
        return path.size() > 1;
    }
    return false;
}

bool parse_sha256(std::string_view text, std::string& hex_out) {
    if (text.rfind("sha256:", 0) == 0) text.remove_prefix(7);
    if (!is_hex64(text)) return false;
    hex_out = lower_ascii(text);
    return true;
}

bool find_sums_hash(const std::string& sums_text, std::string_view name, std::string& hex_out) {
    std::size_t pos = 0;
    while (pos <= sums_text.size()) {
        std::size_t end = sums_text.find('\n', pos);
        if (end == std::string::npos) end = sums_text.size();
        std::string_view line(sums_text.data() + pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        pos = end + 1;
        if (line.empty()) continue;
        const std::size_t sp = line.find_first_of(" \t");
        if (sp == std::string_view::npos) continue;
        const std::string_view hash = line.substr(0, sp);
        std::string_view file = line.substr(sp);
        while (!file.empty() && (file.front() == ' ' || file.front() == '\t')) file.remove_prefix(1);
        if (!file.empty() && file.front() == '*') file.remove_prefix(1);
        if (file != name) continue;
        if (!is_hex64(hash)) return false;
        hex_out = lower_ascii(hash);
        return true;
    }
    return false;
}

bool parse_release_json(const std::string& body, ReleaseInfo& out, std::string& err) {
    json j;
    try {
        j = json::parse(body);
    } catch (const std::exception&) {
        err = "release json: parse error";
        return false;
    }
    if (!j.is_object()) {
        err = "release json: root must be an object";
        return false;
    }
    auto read_bool = [&](const char* key, bool& value) -> bool {
        const auto it = j.find(key);
        if (it == j.end()) {
            value = false;
            return true;
        }
        if (!it->is_boolean()) return false;
        value = it->get<bool>();
        return true;
    };
    bool draft = false;
    bool prerelease = false;
    if (!read_bool("draft", draft) || !read_bool("prerelease", prerelease)) {
        err = "release json: draft/prerelease must be booleans";
        return false;
    }
    if (draft || prerelease) {
        err = "release is a draft or prerelease";
        return false;
    }
    const auto tag_it = j.find("tag_name");
    if (tag_it == j.end() || !tag_it->is_string()) {
        err = "release json: missing tag_name";
        return false;
    }
    ReleaseInfo info;
    info.tag = tag_it->get<std::string>();
    if (info.tag.size() > 64 || !parse_semver(info.tag, info.semver)) {
        err = "release json: bad tag name";
        return false;
    }
    info.version = std::to_string(info.semver.major) + "." + std::to_string(info.semver.minor) + "." +
                   std::to_string(info.semver.patch);
    const auto body_it = j.find("body");
    if (body_it != j.end() && body_it->is_string()) {
        info.notes = body_it->get<std::string>();
        if (info.notes.size() > 4096) info.notes.resize(4096);
    }
    const auto assets_it = j.find("assets");
    if (assets_it == j.end() || !assets_it->is_array()) {
        err = "release json: missing assets";
        return false;
    }
    for (const auto& a : *assets_it) {
        if (!a.is_object()) {
            err = "release json: asset must be an object";
            return false;
        }
        const auto name_it = a.find("name");
        const auto url_it = a.find("browser_download_url");
        if (name_it == a.end() || !name_it->is_string() || url_it == a.end() || !url_it->is_string()) {
            err = "release json: asset missing name or url";
            return false;
        }
        UpdateAsset ua;
        ua.name = name_it->get<std::string>();
        ua.url = url_it->get<std::string>();
        if (ua.name.empty() || ua.name.size() > 128 || ua.url.size() > 4096) {
            err = "release json: bad asset name or url";
            return false;
        }
        for (const auto& prev : info.assets) {
            if (prev.name == ua.name) {
                err = "release json: duplicate asset " + ua.name;
                return false;
            }
        }
        const auto size_it = a.find("size");
        if (size_it != a.end()) {
            if (!size_it->is_number_unsigned()) {
                err = "release json: bad asset size";
                return false;
            }
            ua.size = size_it->get<uint64_t>();
        }
        const auto dig_it = a.find("digest");
        if (dig_it != a.end() && !dig_it->is_null()) {
            if (!dig_it->is_string()) {
                err = "release json: bad asset digest";
                return false;
            }
            const std::string digest = dig_it->get<std::string>();
            if (!digest.empty() && !parse_sha256(digest, ua.sha256)) {
                err = "release json: unsupported asset digest";
                return false;
            }
        }
        info.assets.push_back(std::move(ua));
    }
    out = std::move(info);
    return true;
}

std::string sha256_bytes_hex(const void* data, size_t size) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    DWORD obj_len = 0;
    DWORD hash_len = 0;
    DWORD cb = 0;
    bool ok = BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0) == 0 &&
              BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len), sizeof(hash_len), &cb, 0) == 0 &&
              hash_len == 32;
    std::vector<UCHAR> obj;
    if (ok) {
        obj.resize(obj_len);
        ok = BCryptCreateHash(alg, &hash, obj.data(), obj_len, nullptr, 0, 0) == 0;
    }
    if (ok) {
        static const UCHAR kEmpty = 0;
        const void* ptr = size > 0 && data != nullptr ? data : &kEmpty;
        ok = BCryptHashData(hash, static_cast<PUCHAR>(const_cast<void*>(ptr)), static_cast<ULONG>(size), 0) == 0;
    }
    UCHAR digest[32]{};
    if (ok) ok = BCryptFinishHash(hash, digest, 32, 0) == 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return {};
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 32; ++i) {
        out[static_cast<size_t>(i) * 2] = kHex[digest[i] >> 4];
        out[static_cast<size_t>(i) * 2 + 1] = kHex[digest[i] & 0x0F];
    }
    return out;
}

bool sha256_file_hex(const std::filesystem::path& file, std::string& hex_out, std::string& err) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        err = "cannot open " + file.filename().string();
        return false;
    }
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        err = "sha256 init failed";
        return false;
    }
    DWORD obj_len = 0;
    DWORD hash_len = 0;
    DWORD cb = 0;
    bool ok = BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0) == 0 &&
              BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len), sizeof(hash_len), &cb, 0) == 0 &&
              hash_len == 32;
    std::vector<UCHAR> obj;
    if (ok) {
        obj.resize(obj_len);
        ok = BCryptCreateHash(alg, &hash, obj.data(), obj_len, nullptr, 0, 0) == 0;
    }
    std::vector<char> buf(64 * 1024);
    while (ok) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) {
            ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(buf.data()), static_cast<ULONG>(got), 0) == 0;
        }
        if (!in) {
            if (in.eof()) break;
            ok = false;
            err = "read failed: " + file.filename().string();
            break;
        }
    }
    UCHAR digest[32]{};
    if (ok) ok = BCryptFinishHash(hash, digest, 32, 0) == 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) {
        if (err.empty()) err = "sha256 failed";
        return false;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    hex_out.assign(64, '0');
    for (int i = 0; i < 32; ++i) {
        hex_out[static_cast<size_t>(i) * 2] = kHex[digest[i] >> 4];
        hex_out[static_cast<size_t>(i) * 2 + 1] = kHex[digest[i] & 0x0F];
    }
    return true;
}

bool verify_exe_version(const std::filesystem::path& exe, const std::string& version) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) return false;
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    si.hStdInput = nul != INVALID_HANDLE_VALUE ? nul : nullptr;

    std::wstring cmd = L"\"" + exe.wstring() + L"\" --version";
    std::vector<wchar_t> cmdline(cmd.begin(), cmd.end());
    cmdline.push_back(L'\0');
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                        nullptr, exe.parent_path().c_str(), &si, &pi);
    CloseHandle(write_pipe);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!started) {
        CloseHandle(read_pipe);
        return false;
    }

    auto drain = [&](std::string& out) {
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
            char buf[512];
            DWORD got = 0;
            const DWORD want = avail < sizeof(buf) ? avail : static_cast<DWORD>(sizeof(buf));
            if (!ReadFile(read_pipe, buf, want, &got, nullptr) || got == 0) break;
            if (out.size() < 4096) out.append(buf, got);
        }
    };

    std::string out;
    const ULONGLONG deadline = GetTickCount64() + 15000;
    bool exited = false;
    for (;;) {
        drain(out);
        if (WaitForSingleObject(pi.hProcess, 25) == WAIT_OBJECT_0) {
            exited = true;
            break;
        }
        if (GetTickCount64() >= deadline) break;
    }
    if (!exited) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
    }
    drain(out);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(read_pipe);
    if (!exited || code != 0) return false;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ' || out.back() == '\t')) {
        out.pop_back();
    }
    std::size_t start = 0;
    while (start < out.size() && (out[start] == ' ' || out[start] == '\t')) ++start;
    return out.compare(start, std::string::npos, "cs2-wraith " + version) == 0;
}

HttpResult http_get(std::string_view url, uint64_t max_bytes, bool allow_local_http, std::string& err) {
    HttpResult result;
    std::string body;
    const bool ok = http_fetch(
        url, max_bytes, allow_local_http,
        [&](const char* data, size_t len) {
            if (body.size() + len > max_bytes) return false;
            body.append(data, len);
            return true;
        },
        result.status, err);
    if (ok) result.body = std::move(body);
    return result;
}

bool http_download(std::string_view url, const std::filesystem::path& dest, uint64_t max_bytes,
                   bool allow_local_http, std::string& err) {
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    std::ofstream out(dest, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = "cannot write " + dest.filename().string();
        return false;
    }
    int status = 0;
    const bool ok = http_fetch(
        url, max_bytes, allow_local_http,
        [&](const char* data, size_t len) {
            out.write(data, static_cast<std::streamsize>(len));
            return out.good();
        },
        status, err);
    out.close();
    if (!ok || !out) {
        if (err.empty()) err = "download failed";
        std::filesystem::remove(dest, ec);
        return false;
    }
    return true;
}

UpdateResult check_and_stage(const UpdateOptions& opt) {
    UpdateResult res;
    auto fail = [&](const std::string& msg) {
        res.state = UpdateResult::State::Failed;
        res.message = msg;
        return res;
    };
    Semver current;
    if (!parse_semver(opt.current_version, current)) return fail("bad current version");
    if (!url_allowed(opt.release_url, opt.allow_local_http)) return fail("release url not allowed");

    std::string err;
    const HttpResult rel = http_get(opt.release_url, kMaxReleaseJsonBytes, opt.allow_local_http, err);
    if (rel.status != 200) return fail("release check failed: " + (err.empty() ? "http " + std::to_string(rel.status) : err));

    ReleaseInfo info;
    if (!parse_release_json(rel.body, info, err)) return fail(err);
    res.version = info.version;
    if (compare_semver(info.semver, current) <= 0) {
        res.state = UpdateResult::State::UpToDate;
        res.message = "up to date";
        return res;
    }

    const UpdateAsset* exe = info.find_asset(kExeAssetName);
    if (!exe) return fail(std::string("release has no ") + kExeAssetName);
    if (exe->sha256.empty()) return fail("release asset has no sha256 digest");
    if (exe->size == 0 || exe->size > kMaxExeBytes) return fail("release asset size out of range");
    if (!url_allowed(exe->url, opt.allow_local_http)) return fail("release asset url not allowed");

    const UpdateAsset* sums = info.find_asset(kSumsAssetName);
    if (!sums) return fail(std::string("release has no ") + kSumsAssetName);
    if (sums->sha256.empty()) return fail("checksum file has no sha256 digest");
    if (sums->size == 0 || sums->size > kMaxSumsBytes) return fail("checksum file size out of range");
    if (!url_allowed(sums->url, opt.allow_local_http)) return fail("checksum file url not allowed");

    const UpdateAsset* offsets = info.find_asset(kOffsetsAssetName);
    if (offsets) {
        if (offsets->sha256.empty()) return fail("offsets asset has no sha256 digest");
        if (offsets->size == 0 || offsets->size > kMaxOffsetsBytes) return fail("offsets asset size out of range");
        if (!url_allowed(offsets->url, opt.allow_local_http)) return fail("offsets asset url not allowed");
    }

    const auto update_dir = update_dir_of(opt.exe_dir);
    std::error_code ec;
    std::filesystem::create_directories(update_dir, ec);
    if (ec) return fail("cannot create update folder");

    const HttpResult sums_res = http_get(sums->url, kMaxSumsBytes, opt.allow_local_http, err);
    if (sums_res.status != 200) {
        cleanup_staging(update_dir);
        return fail("checksum download failed: " + err);
    }
    const std::string sums_bytes_hash = sha256_bytes_hex(sums_res.body.data(), sums_res.body.size());
    if (sums_bytes_hash != sums->sha256) {
        cleanup_staging(update_dir);
        return fail("checksum file does not match its release digest");
    }
    std::string sums_exe;
    if (!find_sums_hash(sums_res.body, kExeAssetName, sums_exe)) {
        cleanup_staging(update_dir);
        return fail(std::string("checksum file has no entry for ") + kExeAssetName);
    }
    if (sums_exe != exe->sha256) {
        cleanup_staging(update_dir);
        return fail("checksum file does not match the release digest");
    }
    if (offsets) {
        std::string sums_offsets;
        if (!find_sums_hash(sums_res.body, kOffsetsAssetName, sums_offsets)) {
            cleanup_staging(update_dir);
            return fail("checksum file has no entry for offsets.json");
        }
        if (sums_offsets != offsets->sha256) {
            cleanup_staging(update_dir);
            return fail("offsets checksum does not match the release digest");
        }
    }

    const auto exe_download = update_dir / "cs2-wraith.exe.download";
    if (!http_download(exe->url, exe_download, kMaxExeBytes, opt.allow_local_http, err)) {
        cleanup_staging(update_dir);
        return fail("exe download failed: " + err);
    }
    const uintmax_t got_size = std::filesystem::file_size(exe_download, ec);
    if (ec || got_size != exe->size) {
        cleanup_staging(update_dir);
        return fail("exe size does not match the release");
    }
    std::string got_hash;
    if (!sha256_file_hex(exe_download, got_hash, err)) {
        cleanup_staging(update_dir);
        return fail("exe hash failed: " + err);
    }
    if (got_hash != exe->sha256) {
        cleanup_staging(update_dir);
        return fail("exe sha256 does not match the release digest");
    }
    const auto verify = opt.verify_exe ? opt.verify_exe : verify_exe_version;
    if (!verify(exe_download, info.version)) {
        cleanup_staging(update_dir);
        return fail("new exe version check failed");
    }

    const auto offsets_download = update_dir / "offsets.json.download";
    if (offsets) {
        if (!http_download(offsets->url, offsets_download, kMaxOffsetsBytes, opt.allow_local_http, err)) {
            cleanup_staging(update_dir);
            return fail("offsets download failed: " + err);
        }
        const uintmax_t osize = std::filesystem::file_size(offsets_download, ec);
        if (ec || osize != offsets->size) {
            cleanup_staging(update_dir);
            return fail("offsets size does not match the release");
        }
        std::string ohash;
        if (!sha256_file_hex(offsets_download, ohash, err)) {
            cleanup_staging(update_dir);
            return fail("offsets hash failed: " + err);
        }
        if (ohash != offsets->sha256) {
            cleanup_staging(update_dir);
            return fail("offsets sha256 does not match the release digest");
        }
    }

    const auto exe_staged = update_dir / "cs2-wraith.exe.staged";
    const auto offsets_staged = update_dir / "offsets.json.staged";
    remove_quiet(exe_staged);
    remove_quiet(offsets_staged);
    if (!MoveFileExW(exe_download.c_str(), exe_staged.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        cleanup_staging(update_dir);
        return fail("cannot stage exe");
    }
    if (offsets) {
        if (!MoveFileExW(offsets_download.c_str(), offsets_staged.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            cleanup_staging(update_dir);
            return fail("cannot stage offsets");
        }
    }

    PendingUpdate pending;
    pending.version = info.version;
    pending.exe_sha256 = exe->sha256;
    pending.exe_size = exe->size;
    pending.has_offsets = offsets != nullptr;
    if (offsets) {
        pending.offsets_sha256 = offsets->sha256;
        pending.offsets_size = offsets->size;
    }
    const json pj = {
        {"version", pending.version},
        {"exe_sha256", pending.exe_sha256},
        {"exe_size", pending.exe_size},
        {"has_offsets", pending.has_offsets},
        {"offsets_sha256", pending.offsets_sha256},
        {"offsets_size", pending.offsets_size},
    };
    if (!write_file_atomic(update_dir / "pending.json", pj.dump(2) + "\n", err)) {
        cleanup_staging(update_dir);
        return fail("cannot write pending.json: " + err);
    }
    res.state = UpdateResult::State::Staged;
    res.message = "staged " + info.version;
    return res;
}

bool read_pending(const std::filesystem::path& update_dir, PendingUpdate& out, std::string& err) {
    std::string body;
    if (!read_file_limited(update_dir / "pending.json", 64u << 10, body, err)) return false;
    json j;
    try {
        j = json::parse(body);
    } catch (const std::exception&) {
        err = "pending.json parse error";
        return false;
    }
    if (!j.is_object()) {
        err = "pending.json: root must be an object";
        return false;
    }
    PendingUpdate p;
    auto get_str = [&](const char* key, std::string& dst) -> bool {
        const auto it = j.find(key);
        if (it == j.end() || !it->is_string()) return false;
        dst = it->get<std::string>();
        return true;
    };
    auto get_u64 = [&](const char* key, uint64_t& dst) -> bool {
        const auto it = j.find(key);
        if (it == j.end() || !it->is_number_unsigned()) return false;
        dst = it->get<uint64_t>();
        return true;
    };
    Semver sv;
    if (!get_str("version", p.version) || !parse_semver(p.version, sv)) {
        err = "pending.json: bad version";
        return false;
    }
    std::string hash;
    if (!get_str("exe_sha256", hash) || !parse_sha256(hash, p.exe_sha256)) {
        err = "pending.json: bad exe hash";
        return false;
    }
    if (!get_u64("exe_size", p.exe_size) || p.exe_size == 0 || p.exe_size > kMaxExeBytes) {
        err = "pending.json: bad exe size";
        return false;
    }
    const auto ho = j.find("has_offsets");
    if (ho == j.end() || !ho->is_boolean()) {
        err = "pending.json: bad has_offsets";
        return false;
    }
    p.has_offsets = ho->get<bool>();
    if (p.has_offsets) {
        if (!get_str("offsets_sha256", hash) || !parse_sha256(hash, p.offsets_sha256)) {
            err = "pending.json: bad offsets hash";
            return false;
        }
        if (!get_u64("offsets_size", p.offsets_size) || p.offsets_size == 0 || p.offsets_size > kMaxOffsetsBytes) {
            err = "pending.json: bad offsets size";
            return false;
        }
    }
    out = p;
    return true;
}

bool staged_update_ready(const std::filesystem::path& exe_dir) {
    std::error_code ec;
    return std::filesystem::exists(update_dir_of(exe_dir) / "pending.json", ec);
}

std::string staged_update_version(const std::filesystem::path& exe_dir) {
    PendingUpdate p;
    std::string err;
    if (!read_pending(update_dir_of(exe_dir), p, err)) return {};
    return p.version;
}

int run_apply_update(const ApplyOptions& opt) {
    const auto update_dir = update_dir_of(opt.exe_dir);
    auto log = [&](const std::string& line) { append_update_log(opt.exe_dir, line); };
    if (opt.wait_pid != 0) {
        HANDLE proc = OpenProcess(SYNCHRONIZE, FALSE, opt.wait_pid);
        if (proc) {
            WaitForSingleObject(proc, 30000);
            CloseHandle(proc);
        }
    }
    std::error_code lec;
    std::filesystem::create_directories(update_dir, lec);
    ApplyLock apply_lock;
    apply_lock.path = update_dir / "apply.lock";
    for (int i = 0; i < 100; ++i) {
        apply_lock.h = CreateFileW(apply_lock.path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                   OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (apply_lock.h != INVALID_HANDLE_VALUE) break;
        Sleep(150);
    }
    if (apply_lock.h == INVALID_HANDLE_VALUE) {
        log("apply: another helper is busy");
        return 1;
    }
    PendingUpdate p;
    std::string err;
    if (!read_pending(update_dir, p, err)) {
        log("apply: " + err);
        cleanup_staging(update_dir);
        return 1;
    }
    Semver pend;
    Semver cur;
    if (!parse_semver(p.version, pend) || !parse_semver(opt.current_version, cur) ||
        compare_semver(pend, cur) <= 0) {
        log("apply: pending version is not newer");
        cleanup_staging(update_dir);
        return 1;
    }
    const auto staged_exe = update_dir / "cs2-wraith.exe.staged";
    const auto staged_offsets = update_dir / "offsets.json.staged";
    const auto target_exe = opt.exe_dir / "cs2-wraith.exe";
    const auto target_offsets = opt.exe_dir / "offsets.json";
    const auto backup_dir = update_dir / "backup";
    const auto backup_exe = backup_dir / "cs2-wraith.exe";
    const auto backup_offsets = backup_dir / "offsets.json";

    auto check_staged = [&](const std::filesystem::path& file, const std::string& want_hash,
                            uint64_t want_size) -> bool {
        std::error_code fec;
        const uintmax_t size = std::filesystem::file_size(file, fec);
        if (fec || size != want_size) return false;
        std::string hash;
        std::string herr;
        if (!sha256_file_hex(file, hash, herr)) return false;
        return hash == want_hash;
    };
    if (!check_staged(staged_exe, p.exe_sha256, p.exe_size)) {
        log("apply: staged exe is missing or corrupt");
        cleanup_staging(update_dir);
        return 1;
    }
    if (p.has_offsets && !check_staged(staged_offsets, p.offsets_sha256, p.offsets_size)) {
        log("apply: staged offsets are missing or corrupt");
        cleanup_staging(update_dir);
        return 1;
    }
    const auto verify = opt.verify_exe ? opt.verify_exe : verify_exe_version;
    if (!verify(staged_exe, p.version)) {
        log("apply: staged exe version check failed");
        cleanup_staging(update_dir);
        return 1;
    }
    std::error_code ec;
    std::filesystem::create_directories(backup_dir, ec);
    if (ec) {
        log("apply: cannot create backup folder");
        return 1;
    }
    std::filesystem::copy_file(target_exe, backup_exe, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        log("apply: cannot back up the current exe");
        return 1;
    }
    ec.clear();
    if (p.has_offsets && std::filesystem::exists(target_offsets, ec)) {
        ec.clear();
        std::filesystem::copy_file(target_offsets, backup_offsets, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            log("apply: cannot back up offsets.json");
            return 1;
        }
    }
    auto restore_exe = [&]() {
        MoveFileExW(backup_exe.c_str(), target_exe.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    };
    if (!MoveFileExW(staged_exe.c_str(), target_exe.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        log("apply: cannot replace the exe (" + std::to_string(GetLastError()) + ")");
        restore_exe();
        cleanup_staging(update_dir);
        return 1;
    }
    if (!verify(target_exe, p.version)) {
        log("apply: new exe failed the version check, rolling back");
        restore_exe();
        cleanup_staging(update_dir);
        return 1;
    }
    if (p.has_offsets) {
        if (!MoveFileExW(staged_offsets.c_str(), target_offsets.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            log("apply: cannot replace offsets.json, rolling back");
            restore_exe();
            cleanup_staging(update_dir);
            return 1;
        }
    }
    remove_quiet(update_dir / "pending.json");
    remove_quiet(staged_offsets);
    log("apply: updated to " + p.version);
    if (opt.restart) {
        if (opt.launch_exe) {
            opt.launch_exe(target_exe);
        } else {
            std::wstring cmd = L"\"" + target_exe.wstring() + L"\"";
            std::vector<wchar_t> cl(cmd.begin(), cmd.end());
            cl.push_back(L'\0');
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(target_exe.c_str(), cl.data(), nullptr, nullptr, FALSE, 0, nullptr,
                               opt.exe_dir.c_str(), &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            } else {
                log("apply: restart failed (" + std::to_string(GetLastError()) + ")");
            }
        }
    }
    return 0;
}

bool spawn_apply_helper(const std::filesystem::path& exe_dir, std::string& err) {
    const auto update_dir = update_dir_of(exe_dir);
    std::error_code ec;
    if (!std::filesystem::exists(update_dir / "pending.json", ec)) {
        err = "no staged update";
        return false;
    }
    wchar_t self[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (n == 0 || n == MAX_PATH) {
        err = "cannot find the running exe";
        return false;
    }
    const auto helper = update_dir / "cs2-wraith-helper.exe";
    if (!CopyFileW(self, helper.c_str(), FALSE)) {
        err = "cannot copy the helper (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    std::wstring cmd = L"\"" + helper.wstring() + L"\" --apply-update --exe-dir \"" + exe_dir.wstring() +
                       L"\" --wait-pid " + std::to_wstring(GetCurrentProcessId()) + L" --restart";
    std::vector<wchar_t> cl(cmd.begin(), cmd.end());
    cl.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(helper.c_str(), cl.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        exe_dir.c_str(), &si, &pi)) {
        err = "cannot start the helper (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void append_update_log(const std::filesystem::path& exe_dir, const std::string& line) {
    std::error_code ec;
    const auto dir = update_dir_of(exe_dir);
    std::filesystem::create_directories(dir, ec);
    std::ofstream out(dir / "update.log", std::ios::binary | std::ios::app);
    if (!out) return;
    SYSTEMTIME st{};
    GetSystemTime(&st);
    char stamp[40]{};
    std::snprintf(stamp, sizeof(stamp), "%04u-%02u-%02uT%02u:%02u:%02uZ ", st.wYear, st.wMonth, st.wDay,
                  st.wHour, st.wMinute, st.wSecond);
    out << stamp << line << "\n";
}

}  // namespace wraith
