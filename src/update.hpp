#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace wraith {

#ifndef CS2_WRAITH_VERSION
#define CS2_WRAITH_VERSION "1.18.0"
#endif

// 1.3.0: auto-update. The app checks the latest GitHub release, downloads the
// new exe, verifies it, stages it and installs it on the next start.
inline constexpr const char* kWraithVersion = CS2_WRAITH_VERSION;
inline constexpr const char* kUpdateRepo = "ezurinho/cs2-wraith";
inline constexpr const char* kLatestReleaseUrl =
    "https://api.github.com/repos/ezurinho/cs2-wraith/releases/latest";

inline constexpr const char* kExeAssetName = "cs2-wraith.exe";
inline constexpr const char* kSumsAssetName = "SHA256SUMS.txt";
inline constexpr const char* kOffsetsAssetName = "offsets.json";

// Fail closed: anything bigger than these limits is refused.
inline constexpr uint64_t kMaxReleaseJsonBytes = 1u << 20;  // 1 MB
inline constexpr uint64_t kMaxSumsBytes = 64u << 10;        // 64 KB
inline constexpr uint64_t kMaxExeBytes = 64u << 20;         // 64 MB
inline constexpr uint64_t kMaxOffsetsBytes = 1u << 20;      // 1 MB

struct Semver {
    int major = 0;
    int minor = 0;
    int patch = 0;
};

// "1.3.0" or "v1.3.0" -> Semver. Rejects prerelease tags and short forms.
bool parse_semver(std::string_view text, Semver& out);
int compare_semver(const Semver& a, const Semver& b);

struct UpdateAsset {
    std::string name;
    std::string url;
    std::string sha256;  // 64 lowercase hex chars, empty when the release has no digest
    uint64_t size = 0;
};

struct ReleaseInfo {
    std::string tag;
    std::string version;  // "1.3.0"
    Semver semver;
    std::string notes;
    std::vector<UpdateAsset> assets;

    const UpdateAsset* find_asset(std::string_view name) const;
};

// GitHub /releases/latest JSON -> ReleaseInfo. Drafts, prereleases, bad tags,
// duplicate asset names and missing fields are refused.
bool parse_release_json(const std::string& body, ReleaseInfo& out, std::string& err);

// Only https on the GitHub hosts this app needs. Local http://127.0.0.1 is
// allowed only when allow_local_http is true (offline tests).
bool url_allowed(std::string_view url, bool allow_local_http = false);

// "sha256:<64 hex>" or "<64 hex>" -> lowercase hex. False on anything else.
bool parse_sha256(std::string_view text, std::string& hex_out);

// SHA256SUMS.txt -> hash for one file name. Lines look like "<hex>  <name>".
bool find_sums_hash(const std::string& sums_text, std::string_view name, std::string& hex_out);

std::string sha256_bytes_hex(const void* data, size_t size);
bool sha256_file_hex(const std::filesystem::path& file, std::string& hex_out, std::string& err);

// Runs "<exe> --version" hidden and expects "cs2-wraith <version>".
bool verify_exe_version(const std::filesystem::path& exe, const std::string& version);

struct HttpResult {
    int status = 0;  // final HTTP status, 0 when the request failed
    std::string body;
};

// WinHTTP GET. Follows up to 5 redirects and checks every hop with url_allowed.
HttpResult http_get(std::string_view url, uint64_t max_bytes, bool allow_local_http, std::string& err);
bool http_download(std::string_view url, const std::filesystem::path& dest, uint64_t max_bytes,
                   bool allow_local_http, std::string& err);

struct UpdateOptions {
    std::filesystem::path exe_dir;
    std::string current_version = kWraithVersion;
    std::string release_url = kLatestReleaseUrl;
    bool allow_local_http = false;  // only tests set this
    // Tests can replace the "run the new exe --version" step.
    std::function<bool(const std::filesystem::path&, const std::string&)> verify_exe;
};

struct UpdateResult {
    enum class State { UpToDate, Staged, Failed };
    State state = State::Failed;
    std::string version;
    std::string message;
};

// Check, download, verify and stage. Never touches the running exe or config.
UpdateResult check_and_stage(const UpdateOptions& opt);

struct PendingUpdate {
    std::string version;
    std::string exe_sha256;
    uint64_t exe_size = 0;
    bool has_offsets = false;
    std::string offsets_sha256;
    uint64_t offsets_size = 0;
};

bool read_pending(const std::filesystem::path& update_dir, PendingUpdate& out, std::string& err);
bool staged_update_ready(const std::filesystem::path& exe_dir);
std::string staged_update_version(const std::filesystem::path& exe_dir);

struct ApplyOptions {
    std::filesystem::path exe_dir;
    unsigned long wait_pid = 0;
    bool restart = false;
    std::string current_version = kWraithVersion;
    std::function<bool(const std::filesystem::path&, const std::string&)> verify_exe;
    std::function<void(const std::filesystem::path&)> launch_exe;
};

// Helper mode: wait for the old app to exit, verify the staged files, swap
// them in with a backup, check the new exe and roll back on failure.
int run_apply_update(const ApplyOptions& opt);

// Copies the running exe to update/cs2-wraith-helper.exe and starts it
// hidden. Returns true when the caller must exit so the swap can happen.
bool spawn_apply_helper(const std::filesystem::path& exe_dir, std::string& err);

void append_update_log(const std::filesystem::path& exe_dir, const std::string& line);

}  // namespace wraith
