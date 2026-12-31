#include "agent.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <sstream>
#include <string_view>
#include <system_error>
#include <unordered_set>

#include "config.hpp"
#include "offsets.hpp"
#include "update.hpp"

namespace wraith {
namespace {

using json = nlohmann::json;
using ojson = nlohmann::ordered_json;

constexpr int kMaxHistory = 200;

std::string trim(std::string text) {
    const auto not_space = [](unsigned char c) { return c != ' ' && c != '\t' && c != '\r' && c != '\n'; };
    text.erase(text.begin(), std::find_if(text.begin(), text.end(), not_space));
    text.erase(std::find_if(text.rbegin(), text.rend(), not_space).base(), text.end());
    return text;
}

template <typename Fn>
std::string replace_matches(const std::string& text, const std::regex& rx, Fn build) {
    std::string out;
    std::size_t last = 0;
    for (std::sregex_iterator it(text.begin(), text.end(), rx), end; it != end; ++it) {
        const std::smatch& m = *it;
        const std::size_t pos = static_cast<std::size_t>(m.position());
        const std::size_t len = static_cast<std::size_t>(m.length());
        if (pos < last) continue;
        out.append(text, last, pos - last);
        out += build(m);
        last = pos + len;
    }
    out.append(text, last, std::string::npos);
    return out;
}

bool read_text(const std::filesystem::path& file, std::string& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string raw = ss.str();
    out.clear();
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\r') {
            if (i + 1 < raw.size() && raw[i + 1] == '\n') continue;
            out.push_back('\n');
        } else {
            out.push_back(raw[i]);
        }
    }
    return true;
}

bool read_text_prefix(const std::filesystem::path& file, std::size_t max_bytes, std::string& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    out.resize(max_bytes);
    in.read(out.data(), static_cast<std::streamsize>(max_bytes));
    out.resize(static_cast<std::size_t>(in.gcount()));
    return true;
}

bool write_text_atomic(const std::filesystem::path& file, const std::string& text,
                       std::string& err) {
    std::error_code ec;
    if (!file.parent_path().empty()) {
        std::filesystem::create_directories(file.parent_path(), ec);
    }
    const auto tmp = file.parent_path() / (file.filename().string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            err = "cannot write " + tmp.string();
            return false;
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out.good()) {
            err = "write failed for " + tmp.string();
            return false;
        }
    }
    std::filesystem::rename(tmp, file, ec);
    if (ec) {
        std::filesystem::remove(file, ec);
        std::filesystem::rename(tmp, file, ec);
    }
    if (ec) {
        err = "cannot replace " + file.string() + ": " + ec.message();
        return false;
    }
    return true;
}

std::string percent_text(double rate) {
    if (!(rate > 0.0)) rate = 0.0;
    if (rate > 1.0) rate = 1.0;
    return std::to_string(static_cast<int>(std::floor(rate * 100.0 + 0.5)));
}

std::string version_from_cmake(const std::string& text) {
    static const std::regex rx(R"(project\s*\(\s*cs2-wraith\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+))");
    std::smatch m;
    if (std::regex_search(text, m, rx)) return m[1].str();
    return "";
}

std::string version_from_header(const std::string& text) {
    static const std::regex rx(R"rx(#define\s+CS2_WRAITH_VERSION\s+"([0-9]+\.[0-9]+\.[0-9]+)")rx");
    std::smatch m;
    if (std::regex_search(text, m, rx)) return m[1].str();
    return "";
}

struct ChangelogTop {
    std::string version;
    int selftest = 0;
    int failures = 0;
};

ChangelogTop parse_changelog_top(const std::string& text) {
    ChangelogTop out;
    const std::size_t pos = text.find("## ");
    if (pos == std::string::npos) return out;
    const std::size_t end = text.find("\n## ", pos + 3);
    const std::string section = text.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    static const std::regex vrx(R"(##\s+([0-9]+\.[0-9]+\.[0-9]+))");
    static const std::regex srx(R"(Selftest:\s*([0-9]+)\s+checks,\s*([0-9]+)\s+failures)");
    std::smatch m;
    if (std::regex_search(section, m, vrx)) out.version = m[1].str();
    if (std::regex_search(section, m, srx)) {
        out.selftest = std::atoi(m[1].str().c_str());
        out.failures = std::atoi(m[2].str().c_str());
    }
    return out;
}

struct ReadmeFacts {
    std::string update_version;
    std::string at_version;
    int selftest = 0;
    int failures = 0;
};

ReadmeFacts parse_readme_facts(const std::string& text) {
    ReadmeFacts out;
    static const std::regex urx(R"(update\s+([0-9]+\.[0-9]+\.[0-9]+)\s+ready)");
    static const std::regex arx(
        R"(\*\*([0-9]+)\s+checks,\s*([0-9]+)\s+failures\*\*\s+at\s+([0-9]+\.[0-9]+\.[0-9]+))");
    std::smatch m;
    if (std::regex_search(text, m, urx)) out.update_version = m[1].str();
    if (std::regex_search(text, m, arx)) {
        out.selftest = std::atoi(m[1].str().c_str());
        out.failures = std::atoi(m[2].str().c_str());
        out.at_version = m[3].str();
    }
    return out;
}

bool parse_utc(const std::string& text, std::time_t& out) {
    static const std::regex rx(R"(^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z$)");
    if (!std::regex_match(text, rx)) return false;
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (std::sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2dZ", &y, &mo, &d, &h, &mi, &s) != 6) {
        return false;
    }
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 ||
        s > 60) {
        return false;
    }
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = mo - 1;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = mi;
    tm.tm_sec = s;
#ifdef _WIN32
    const std::time_t t = _mkgmtime(&tm);
#else
    const std::time_t t = timegm(&tm);
#endif
    if (t == static_cast<std::time_t>(-1)) return false;
    out = t;
    return true;
}

std::string add_minutes_utc(const std::string& iso, int minutes) {
    std::time_t t = 0;
    if (!parse_utc(iso, t)) return "";
    t += static_cast<std::time_t>(minutes) * 60;
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

std::vector<int> semver_parts(const std::string& version) {
    std::vector<int> out;
    std::string part;
    std::istringstream ss(version);
    while (std::getline(ss, part, '.')) out.push_back(std::atoi(part.c_str()));
    return out;
}

bool semver_greater(const std::string& a, const std::string& b) {
    const std::vector<int> pa = semver_parts(a);
    const std::vector<int> pb = semver_parts(b);
    const std::size_t n = std::max(pa.size(), pb.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int va = i < pa.size() ? pa[i] : 0;
        const int vb = i < pb.size() ? pb[i] : 0;
        if (va != vb) return va > vb;
    }
    return false;
}

std::string read_offsets_generated_utc(const std::filesystem::path& file) {
    std::string text;
    if (!read_text(file, text)) return "";
    try {
        const json doc = json::parse(text);
        if (doc.contains("generated_utc") && doc["generated_utc"].is_string()) {
            return doc["generated_utc"].get<std::string>();
        }
    } catch (...) {
    }
    return "";
}

std::string section_between(const std::string& text, const std::string& start_marker,
                            const std::string& end_marker) {
    const std::size_t a = text.find(start_marker);
    if (a == std::string::npos) return "";
    const std::size_t from = a + start_marker.size();
    const std::size_t b = text.find(end_marker, from);
    if (b == std::string::npos) return text.substr(from);
    return text.substr(from, b - from);
}

std::string level2_section(const std::string& text, const std::string& heading) {
    const std::size_t a = text.find(heading);
    if (a == std::string::npos) return "";
    const std::size_t from = a + heading.size();
    const std::size_t b = text.find("\n## ", from);
    if (b == std::string::npos) return text.substr(from);
    return text.substr(from, b - from);
}

std::vector<std::string> readme_layout_entries(const std::string& readme) {
    std::vector<std::string> out;
    const std::size_t sec = readme.find("## Layout");
    if (sec == std::string::npos) return out;
    const std::size_t next_sec = readme.find("\n## ", sec + 1);
    const std::size_t fence = readme.find("```", sec);
    if (fence == std::string::npos || (next_sec != std::string::npos && fence > next_sec)) {
        return out;
    }
    const std::size_t body = readme.find('\n', fence);
    if (body == std::string::npos) return out;
    const std::size_t end = readme.find("\n```", body);
    if (end == std::string::npos) return out;
    std::istringstream ss(readme.substr(body + 1, end - body - 1));
    std::string line;
    while (std::getline(ss, line)) {
        const std::string t = trim(line);
        if (t.empty()) continue;
        const std::size_t sp = t.find_first_of(" \t");
        out.push_back(sp == std::string::npos ? t : t.substr(0, sp));
    }
    return out;
}

const std::vector<std::string>& required_gitignore_rules() {
    static const std::vector<std::string> rules = {
        "build/", "out/", "*.exe", "*.pdb", "*.obj", "config.json", "__pycache__/", "*.pyc"};
    return rules;
}

std::vector<std::string> missing_gitignore_rules(const std::string& text) {
    std::set<std::string> lines;
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        const std::string t = trim(line);
        if (!t.empty()) lines.insert(t);
    }
    std::vector<std::string> missing;
    for (const std::string& rule : required_gitignore_rules()) {
        if (!lines.count(rule)) missing.push_back(rule);
    }
    return missing;
}

const std::vector<std::string>& required_gitattributes_rules() {
    static const std::vector<std::string> rules = {
        "* text=auto eol=lf", "*.bat text eol=crlf", "*.sln text eol=crlf",
        "*.vcxproj text eol=crlf"};
    return rules;
}

std::vector<std::string> missing_gitattributes_rules(const std::string& text) {
    std::set<std::string> lines;
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        const std::string t = trim(line);
        if (!t.empty()) lines.insert(t);
    }
    std::vector<std::string> missing;
    for (const std::string& rule : required_gitattributes_rules()) {
        if (!lines.count(rule)) missing.push_back(rule);
    }
    return missing;
}

bool parse_agent_memory_json(const json& j, AgentMemory& out, std::string& err) {
    out = AgentMemory{};
    err.clear();
    try {
        if (!j.is_object()) {
            err = "memory root must be an object";
            return false;
        }
        AgentMemory m;
        m.version = j.value("version", 1);
        if (j.contains("stats") && j["stats"].is_object()) {
            for (auto it = j["stats"].begin(); it != j["stats"].end(); ++it) {
                if (!it.value().is_object()) continue;
                AgentStats s;
                s.wins = it.value().value("wins", 0);
                s.losses = it.value().value("losses", 0);
                s.tries = it.value().value("tries", s.wins + s.losses);
                s.streak = it.value().value("streak", 0);
                s.win_streak = it.value().value("win_streak", 0);
                if (it.value().contains("last") && it.value()["last"].is_string()) {
                    s.last = it.value()["last"].get<std::string>();
                }
                m.stats[it.key()] = s;
            }
        }
        if (j.contains("contexts") && j["contexts"].is_object()) {
            for (auto it = j["contexts"].begin(); it != j["contexts"].end(); ++it) {
                if (!it.value().is_object()) continue;
                AgentStats s;
                s.wins = it.value().value("wins", 0);
                s.losses = it.value().value("losses", 0);
                s.tries = it.value().value("tries", s.wins + s.losses);
                s.streak = it.value().value("streak", 0);
                s.win_streak = it.value().value("win_streak", 0);
                if (it.value().contains("last") && it.value()["last"].is_string()) {
                    s.last = it.value()["last"].get<std::string>();
                }
                m.contexts[it.key()] = s;
            }
        }
        if (j.contains("blocked") && j["blocked"].is_array()) {
            for (const auto& b : j["blocked"]) {
                if (!b.is_object()) continue;
                AgentBlocked e;
                e.kind = b.value("kind", "");
                e.context = b.value("context", "");
                e.failures = b.value("failures", 0);
                e.since = b.value("since", "");
                e.cooldown_min = b.value("cooldown_min", 0);
                if (b.contains("cooldown_until") && b["cooldown_until"].is_string()) {
                    e.cooldown_until = b["cooldown_until"].get<std::string>();
                }
                if (!e.kind.empty()) m.blocked.push_back(e);
            }
        }
        if (j.contains("history") && j["history"].is_array()) {
            for (const auto& h : j["history"]) {
                if (!h.is_object()) continue;
                AgentHistoryEntry e;
                e.ts = h.value("ts", "");
                e.kind = h.value("kind", "");
                e.context = h.value("context", "");
                e.score = h.value("score", 0.0);
                e.ok = h.value("ok", false);
                e.detail = h.value("detail", "");
                e.explored = h.value("explored", false);
                e.probe = h.value("probe", false);
                m.history.push_back(e);
            }
            if (m.history.size() > static_cast<std::size_t>(kMaxHistory)) {
                m.history.erase(m.history.begin(),
                                m.history.end() - static_cast<std::ptrdiff_t>(kMaxHistory));
            }
        }
        if (j.contains("last_observe") && j["last_observe"].is_object()) {
            const auto& lo = j["last_observe"];
            m.last_observe.ts = lo.value("ts", "");
            m.last_observe.checks_ok = lo.value("checks_ok", 0);
            m.last_observe.checks_total = lo.value("checks_total", 0);
            m.last_observe.observe_ms = lo.value("observe_ms", 0.0);
        }
        m.cycles = j.value("cycles", 0);
        m.idle_cycles = j.value("idle_cycles", 0);
        out = std::move(m);
        return true;
    } catch (const std::exception& e) {
        err = std::string("parse error: ") + e.what();
        return false;
    }
}

bool same_stats(const AgentStats& a, const AgentStats& b) {
    return a.wins == b.wins && a.losses == b.losses && a.tries == b.tries &&
           a.streak == b.streak && a.win_streak == b.win_streak && a.last == b.last;
}

bool same_stats_map(const std::map<std::string, AgentStats>& a,
                    const std::map<std::string, AgentStats>& b) {
    if (a.size() != b.size()) return false;
    for (auto it = a.begin(), jt = b.begin(); it != a.end(); ++it, ++jt) {
        if (it->first != jt->first || !same_stats(it->second, jt->second)) return false;
    }
    return true;
}

struct HistorySummary {
    std::map<std::string, AgentStats> stats;
    std::map<std::string, AgentStats> contexts;
    std::map<std::string, AgentBlocked> blocks;  // key: kind|context
    int rows = 0;
};

// Rebuilds counts and trailing failure streaks from the history rows. When
// the history holds every row (under the cap), the result is the truth the
// stats, contexts and blocked list should match.
HistorySummary summarize_history(const std::vector<AgentHistoryEntry>& history) {
    HistorySummary out;
    out.rows = static_cast<int>(history.size());
    for (const AgentHistoryEntry& h : history) {
        AgentStats& ks = out.stats[h.kind];
        ks.tries += 1;
        ks.last = h.ts;
        if (h.ok) {
            ks.wins += 1;
        } else {
            ks.losses += 1;
        }
        const std::string key = agent_context_key(h.kind, h.context);
        AgentStats& cs = out.contexts[key];
        cs.tries += 1;
        cs.last = h.ts;
        if (h.ok) {
            cs.wins += 1;
        } else {
            cs.losses += 1;
        }
    }
    std::set<std::string> kind_ok, ctx_ok, kind_fail, ctx_fail;
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        const AgentHistoryEntry& h = *it;
        AgentStats& ks = out.stats[h.kind];
        if (h.ok) {
            kind_ok.insert(h.kind);
            if (!kind_fail.count(h.kind)) ks.win_streak += 1;
        } else {
            kind_fail.insert(h.kind);
            if (!kind_ok.count(h.kind)) ks.streak += 1;
        }
        const std::string key = agent_context_key(h.kind, h.context);
        AgentStats& cs = out.contexts[key];
        if (h.ok) {
            ctx_ok.insert(key);
            if (!ctx_fail.count(key)) cs.win_streak += 1;
        } else {
            ctx_fail.insert(key);
        }
        if (!h.ok && !ctx_ok.count(key)) {
            cs.streak += 1;
            AgentBlocked& b = out.blocks[key];
            b.kind = h.kind;
            b.context = h.context;
            if (cs.streak == 1) {
                b.cooldown_until = h.ts;  // newest failure of the streak
                b.since = h.ts;
            } else {
                b.failures = cs.streak;
                b.since = h.ts;  // oldest failure of the streak
            }
        }
    }
    for (auto it = out.blocks.begin(); it != out.blocks.end();) {
        if (it->second.failures < 2) {
            it = out.blocks.erase(it);
        } else {
            ++it;
        }
    }
    return out;
}

bool mentions_flag(const std::string& text, const std::string& flag) {
    std::size_t pos = 0;
    while ((pos = text.find(flag, pos)) != std::string::npos) {
        const std::size_t after = pos + flag.size();
        const bool boundary =
            after >= text.size() ||
            !(std::isalnum(static_cast<unsigned char>(text[after])) || text[after] == '-');
        if (boundary) return true;
        pos = after;
    }
    return false;
}

// Whole-token match for action kinds like sync_readme_agent_checks: the
// token may not touch a letter, digit, underscore or dash on either side.
bool mentions_token(const std::string& text, const std::string& token) {
    auto is_word = [](unsigned char c) {
        return std::isalnum(c) != 0 || c == '_' || c == '-';
    };
    std::size_t pos = 0;
    while ((pos = text.find(token, pos)) != std::string::npos) {
        const bool before_ok = pos == 0 || !is_word(static_cast<unsigned char>(text[pos - 1]));
        const std::size_t after = pos + token.size();
        const bool after_ok = after >= text.size() || !is_word(static_cast<unsigned char>(text[after]));
        if (before_ok && after_ok) return true;
        pos = after;
    }
    return false;
}

bool find_agent_example_line(const std::string& readme, std::size_t& start, std::size_t& len) {
    std::size_t pos = 0;
    while (pos <= readme.size()) {
        std::size_t end = readme.find('\n', pos);
        if (end == std::string::npos) end = readme.size();
        const std::string line = readme.substr(pos, end - pos);
        if (trim(line).rfind("agent: ", 0) == 0) {
            start = pos;
            len = end - pos;
            return true;
        }
        if (end == readme.size()) break;
        pos = end + 1;
    }
    return false;
}

std::string readme_config_block(const std::string& readme, std::size_t* block_start,
                                std::size_t* block_end) {
    const std::size_t sec_pos = readme.find("## Config");
    if (sec_pos == std::string::npos) return "";
    const std::size_t sec_end = readme.find("\n## ", sec_pos + 1);
    const std::string start = "```json\n";
    const std::size_t s = readme.find(start, sec_pos);
    if (s == std::string::npos || (sec_end != std::string::npos && s > sec_end)) return "";
    const std::size_t from = s + start.size();
    const std::size_t e = readme.find("\n```", from);
    if (e == std::string::npos || (sec_end != std::string::npos && e > sec_end)) return "";
    if (block_start) *block_start = from;
    if (block_end) *block_end = e;
    return readme.substr(from, e - from);
}

bool run_hidden_command(const std::filesystem::path& cwd, const std::wstring& command_line,
                        DWORD timeout_ms, std::string& output, DWORD& exit_code, std::string& err) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    wchar_t temp_dir[MAX_PATH]{};
    wchar_t temp_file[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, temp_dir) == 0 ||
        GetTempFileNameW(temp_dir, L"c2a", 0, temp_file) == 0) {
        err = "cannot create temp output file";
        return false;
    }
    HANDLE out_file = CreateFileW(temp_file, GENERIC_WRITE | GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (out_file == INVALID_HANDLE_VALUE) {
        DeleteFileW(temp_file);
        err = "cannot open temp output file";
        return false;
    }
    HANDLE in_file = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = out_file;
    si.hStdError = out_file;
    si.hStdInput = in_file;

    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = command_line;
    const std::wstring cwd_w = cwd.wstring();
    const BOOL started = CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, cwd_w.c_str(), &si, &pi);
    if (in_file != INVALID_HANDLE_VALUE) CloseHandle(in_file);
    if (!started) {
        const DWORD code = GetLastError();
        CloseHandle(out_file);
        DeleteFileW(temp_file);
        err = "cannot start command (error " + std::to_string(code) + ")";
        return false;
    }

    const DWORD wait = WaitForSingleObject(pi.hProcess, timeout_ms);
    const bool timed_out = wait == WAIT_TIMEOUT;
    if (timed_out) {
        TerminateProcess(pi.hProcess, 1);
        exit_code = 1;
    } else if (!GetExitCodeProcess(pi.hProcess, &exit_code)) {
        exit_code = 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    SetFilePointer(out_file, 0, nullptr, FILE_BEGIN);
    output.clear();
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(out_file, buf, sizeof(buf), &got, nullptr) && got > 0) {
        output.append(buf, got);
        if (output.size() > 4096) break;
    }
    CloseHandle(out_file);
    DeleteFileW(temp_file);

    if (timed_out) {
        err = "command timed out";
        return false;
    }
    return true;
}

json stats_to_json(const std::map<std::string, AgentStats>& stats) {
    json out = json::object();
    for (const auto& [kind, s] : stats) {
        out[kind] = {{"wins", s.wins},       {"losses", s.losses}, {"tries", s.tries},
                     {"last", s.last},       {"streak", s.streak},
                     {"win_streak", s.win_streak}};
    }
    return out;
}

json blocked_to_json(const std::vector<AgentBlocked>& blocked_list) {
    json blocked = json::array();
    for (const AgentBlocked& b : blocked_list) {
        blocked.push_back({{"kind", b.kind},
                           {"context", b.context},
                           {"failures", b.failures},
                           {"since", b.since},
                           {"cooldown_min", b.cooldown_min},
                           {"cooldown_until", b.cooldown_until}});
    }
    return blocked;
}

json history_to_json(const std::vector<AgentHistoryEntry>& history) {
    json rows = json::array();
    for (const AgentHistoryEntry& h : history) {
        rows.push_back({{"ts", h.ts},
                        {"kind", h.kind},
                        {"context", h.context},
                        {"score", h.score},
                        {"ok", h.ok},
                        {"detail", h.detail},
                        {"explored", h.explored},
                        {"probe", h.probe}});
    }
    return rows;
}

json last_observe_to_json(const AgentLastObserve& lo) {
    return {{"ts", lo.ts},
            {"checks_ok", lo.checks_ok},
            {"checks_total", lo.checks_total},
            {"observe_ms", lo.observe_ms}};
}

json memory_to_json(const AgentMemory& memory) {
    return {{"version", 1},
            {"stats", stats_to_json(memory.stats)},
            {"contexts", stats_to_json(memory.contexts)},
            {"blocked", blocked_to_json(memory.blocked)},
            {"history", history_to_json(memory.history)},
            {"last_observe", last_observe_to_json(memory.last_observe)},
            {"cycles", memory.cycles},
            {"idle_cycles", memory.idle_cycles}};
}

json observation_to_json(const AgentObservation& o) {
    json checks = json::array();
    for (const AgentCheck& c : o.checks) {
        checks.push_back({{"name", c.name}, {"ok", c.ok}, {"detail", c.detail}});
    }
    return {
        {"version", o.version},
        {"tests",
         {{"total", o.tests.total},
          {"passed", o.tests.passed},
          {"failed", o.tests.failed},
          {"skipped", o.tests.skipped},
          {"command", o.tests.command}}},
        {"checks", checks},
        {"ci", {{"state", o.ci.state}, {"workflows", o.ci.workflows}, {"detail", o.ci.detail}}},
        {"errors", o.errors},
        {"deps",
         {{"missing", o.deps.missing},
          {"outdated", o.deps.outdated},
          {"pinned", o.deps.pinned},
          {"detail", o.deps.detail}}},
        {"timestamp", o.timestamp},
        {"observe_ms", o.observe_ms},
    };
}

json candidate_to_json(const AgentCandidate& c) {
    return {{"id", c.id},         {"kind", c.kind},       {"context", c.context},
            {"title", c.title},   {"reason", c.reason},   {"base", c.base},
            {"score", c.score},   {"expected", c.expected}};
}

json per_kind_json(const std::map<std::string, AgentStats>& stats_map) {
    json per_kind = json::object();
    for (const auto& [kind, s] : stats_map) {
        const double rate =
            static_cast<double>(s.wins + 1) / static_cast<double>(s.wins + s.losses + 2);
        per_kind[kind] = {{"wins", s.wins},       {"losses", s.losses},
                          {"tries", s.tries},     {"rate", rate},
                          {"confidence", agent_confidence(s)},
                          {"streak", s.streak},   {"win_streak", s.win_streak},
                          {"last", s.last}};
    }
    return per_kind;
}

json memory_summary_json(const AgentMemory& memory) {
    return {{"hit_rate", agent_hit_rate(memory)},
            {"wins", agent_total_wins(memory)},
            {"tries", agent_total_tries(memory)},
            {"per_kind", per_kind_json(memory.stats)},
            {"contexts", per_kind_json(memory.contexts)},
            {"blocked", blocked_to_json(memory.blocked)},
            {"last_observe", last_observe_to_json(memory.last_observe)},
            {"cycles", memory.cycles},
            {"idle_cycles", memory.idle_cycles}};
}

const AgentCheck* find_check(const AgentObservation& obs, const std::string& name) {
    for (const AgentCheck& c : obs.checks) {
        if (c.name == name) return &c;
    }
    return nullptr;
}

bool check_failed(const AgentObservation& obs, const std::string& name) {
    const AgentCheck* c = find_check(obs, name);
    return c && !c->ok;
}

}  // namespace

std::filesystem::path find_repo_root(const std::filesystem::path& start) {
    std::error_code ec;
    std::filesystem::path dir = start.empty() ? std::filesystem::current_path() : start;
    dir = std::filesystem::absolute(dir, ec);
    if (ec) dir = start;
    while (!dir.empty()) {
        if (is_repo_root(dir)) return dir;
        const std::filesystem::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return start.empty() ? std::filesystem::current_path() : start;
}

bool is_repo_root(const std::filesystem::path& dir) {
    std::error_code ec;
    return std::filesystem::exists(dir / "CMakeLists.txt", ec) &&
           std::filesystem::exists(dir / "src" / "update.hpp", ec);
}

std::string agent_utc_now() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &now);
#else
    gmtime_r(&now, &tm);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

double agent_rate(const AgentMemory& memory, const std::string& kind) {
    const auto it = memory.stats.find(kind);
    if (it == memory.stats.end()) return 0.5;
    const int wins = it->second.wins;
    const int losses = it->second.losses;
    return static_cast<double>(wins + 1) / static_cast<double>(wins + losses + 2);
}

std::string agent_context_key(const std::string& kind, const std::string& context) {
    return kind + "|" + context;
}

double agent_context_rate(const AgentMemory& memory, const std::string& kind,
                          const std::string& context) {
    const auto it = memory.contexts.find(agent_context_key(kind, context));
    if (it == memory.contexts.end()) return 0.5;
    const int wins = it->second.wins;
    const int losses = it->second.losses;
    return static_cast<double>(wins + 1) / static_cast<double>(wins + losses + 2);
}

namespace {

double time_weight(const std::string& ts, const std::string& now) {
    std::time_t t = 0;
    std::time_t n = 0;
    if (ts.empty() || now.empty() || !parse_utc(ts, t) || !parse_utc(now, n)) return 1.0;
    const double age_hours = std::difftime(n, t) / 3600.0;
    if (age_hours <= 0.0) return 1.0;
    return std::pow(0.5, age_hours / kAgentRecencyHalfLifeHours);
}

double recent_rate_impl(const AgentMemory& memory, const std::string& kind,
                        const std::string& context, const std::string& now) {
    bool has_context_rows = false;
    for (auto it = memory.history.rbegin(); it != memory.history.rend(); ++it) {
        if (it->kind == kind && it->context == context) {
            has_context_rows = true;
            break;
        }
    }
    double wins = 0.0;
    double losses = 0.0;
    double weight = 1.0;
    int used = 0;
    for (auto it = memory.history.rbegin();
         it != memory.history.rend() && used < kAgentRecencyWindow; ++it) {
        if (it->kind != kind) continue;
        if (has_context_rows && it->context != context) continue;
        const double w = weight * time_weight(it->ts, now);
        if (it->ok) {
            wins += w;
        } else {
            losses += w;
        }
        weight *= kAgentRecencyDecay;
        ++used;
    }
    if (used == 0) return agent_rate(memory, kind);
    return (wins + 1.0) / (wins + losses + 2.0);
}

double effective_rate_impl(const AgentMemory& memory, const std::string& kind,
                           const std::string& context, const std::string& now) {
    const double kind_rate = agent_rate(memory, kind);
    const double recent = recent_rate_impl(memory, kind, context, now);
    const auto kit = memory.stats.find(kind);
    const int kind_streak = kit == memory.stats.end() ? 0 : kit->second.streak;
    const double kind_penalty =
        kAgentKindFailureStreakPenalty * std::min(kind_streak, kAgentKindFailurePenaltyMax);
    const auto it = memory.contexts.find(agent_context_key(kind, context));
    if (it == memory.contexts.end() || it->second.tries <= 0) {
        double base = 0.6 * kind_rate + 0.4 * recent - kind_penalty;
        if (kit != memory.stats.end() && kit->second.tries > 0) base += kAgentExploreBonus;
        return std::min(1.0, std::max(0.0, base));
    }
    const double ctx_rate = agent_context_rate(memory, kind, context);
    const double ctx_weight = 0.5 * agent_confidence(it->second);
    const double recent_weight = 0.2;
    const double kind_weight = 1.0 - ctx_weight - recent_weight;
    const double blend = ctx_weight * ctx_rate + kind_weight * kind_rate + recent_weight * recent;
    const int fails = std::min(it->second.streak, kAgentFailurePenaltyMax);
    return std::max(0.0, blend - kAgentFailureStreakPenalty * fails - kind_penalty);
}

}  // namespace

// Laplace rate over the newest history rows for this kind (and target when
// it has rows), with each older row worth kRecencyDecay of the next one. It
// matches the plain Laplace rate for zero or one try and reacts faster to
// recent outcomes. With `now`, each row also fades with its age (24 hour
// half-life), so old wins and losses pull the rate less than fresh ones.
double agent_recent_rate(const AgentMemory& memory, const std::string& kind,
                         const std::string& context) {
    return recent_rate_impl(memory, kind, context, "");
}

double agent_recent_rate(const AgentMemory& memory, const std::string& kind,
                         const std::string& context, const std::string& now) {
    return recent_rate_impl(memory, kind, context, now);
}

// Scoring rate: the target rate leads when the target has history, the kind
// rate backs it up, and the recency-weighted rate pulls both toward what
// happened lately. The target weight grows with its confidence
// (tries / (tries + 2)), so one lucky result on a target does not outweigh
// the whole kind. Each consecutive failure of the target lowers the result
// by kAgentFailureStreakPenalty, up to two failures, and a failing kind adds
// kAgentKindFailureStreakPenalty per failure (max two) to every target.
double agent_effective_rate(const AgentMemory& memory, const std::string& kind,
                            const std::string& context) {
    return effective_rate_impl(memory, kind, context, "");
}

double agent_effective_rate(const AgentMemory& memory, const std::string& kind,
                            const std::string& context, const std::string& now) {
    return effective_rate_impl(memory, kind, context, now);
}

double agent_confidence(const AgentStats& stats) {
    const int tries = std::max(0, stats.tries);
    return static_cast<double>(tries) / static_cast<double>(tries + 2);
}

std::vector<std::string> agent_known_kinds() {
    return {"sync_version_header",          "sync_readme_version",
            "sync_readme_selftest",         "sync_readme_config",
            "refresh_offsets",              "sync_gitignore",
            "sync_gitattributes",           "sync_readme_agent_flags",
            "sync_readme_agent_checks",     "sync_readme_agent_kinds",
            "sync_readme_agent_check_names", "sync_readme_agent_learning",
            "sync_readme_agent_example",    "repair_memory"};
}

bool agent_is_known_kind(const std::string& kind) {
    for (const std::string& k : agent_known_kinds()) {
        if (kind == k) return true;
    }
    return false;
}

std::vector<std::string> agent_check_names() {
    return {"version_consistency",       "changelog_latest",
            "readme_selftest",           "docs_research",
            "config_defaults",           "readme_preview_flags",
            "layout_files",              "readme_links",
            "license_match",             "security_doc",
            "gitignore_rules",           "gitattributes_rules",
            "offsets_valid",             "offsets_fresh",
            "english_docs",              "release_workflow",
            "workflow_pins",             "research_docs",
            "research_coverage",         "changelog_order",
            "readme_agent_flags",        "readme_agent_example",
            "memory_health",             "memory_history_match",
            "readme_agent_kinds",        "readme_agent_check_names",
            "readme_agent_learning",     "readme_agent_checks"};
}

std::string agent_learning_line() {
    std::ostringstream os;
    os << "Learning: Laplace rate, " << kAgentRecencyDecay << " decay over "
       << kAgentRecencyWindow << " rows, " << static_cast<int>(kAgentRecencyHalfLifeHours)
       << " h half-life, " << kAgentFailureStreakPenalty << " target / "
       << kAgentKindFailureStreakPenalty << " kind failure streak penalty, "
       << kAgentExploreBonus << " new-target explore bonus, " << kAgentFastCooldownMinutes
       << "/" << kAgentBlockCooldownMinutes << "/" << kAgentSlowCooldownMinutes
       << " min cooldown up to " << kAgentMaxCooldownMinutes << " min, 2 failures block.";
    return os.str();
}

int agent_initial_cooldown(const AgentMemory& memory, const std::string& kind,
                           const std::string& context) {
    if (!context.empty()) {
        const auto cit = memory.contexts.find(agent_context_key(kind, context));
        if (cit != memory.contexts.end()) {
            const AgentStats& cs = cit->second;
            const double ctx_rate =
                static_cast<double>(cs.wins + 1) / static_cast<double>(cs.wins + cs.losses + 2);
            if (cs.win_streak >= kAgentHotWinStreak) return kAgentFastCooldownMinutes;
            if (cs.losses >= 2 && ctx_rate <= 0.4) return kAgentSlowCooldownMinutes;
            if (cs.tries >= 2 && ctx_rate >= kAgentFastCooldownMinRate) {
                return kAgentFastCooldownMinutes;
            }
        }
    }
    const auto it = memory.stats.find(kind);
    if (it == memory.stats.end()) return kAgentBlockCooldownMinutes;
    if (it->second.win_streak >= kAgentHotKindWinStreak) return kAgentFastCooldownMinutes;
    if (it->second.tries >= kAgentFastCooldownMinTries &&
        agent_rate(memory, kind) >= kAgentFastCooldownMinRate) {
        return kAgentFastCooldownMinutes;
    }
    return kAgentBlockCooldownMinutes;
}

int agent_initial_cooldown(const AgentMemory& memory, const std::string& kind) {
    return agent_initial_cooldown(memory, kind, "");
}

int agent_total_wins(const AgentMemory& memory) {
    int wins = 0;
    for (const auto& [kind, stats] : memory.stats) wins += stats.wins;
    return wins;
}

int agent_total_tries(const AgentMemory& memory) {
    int tries = 0;
    for (const auto& [kind, stats] : memory.stats) tries += stats.tries;
    return tries;
}

double agent_hit_rate(const AgentMemory& memory) {
    const int tries = agent_total_tries(memory);
    if (tries <= 0) return 0.0;
    return static_cast<double>(agent_total_wins(memory)) / static_cast<double>(tries);
}

bool agent_is_blocked(const AgentMemory& memory, const std::string& kind,
                      const std::string& context, const std::string& now) {
    for (const AgentBlocked& b : memory.blocked) {
        if (b.kind != kind || b.context != context || b.failures < 2) continue;
        if (now.empty() || b.cooldown_until.empty()) return true;
        if (now < b.cooldown_until) return true;
        return false;
    }
    return false;
}

bool agent_has_block(const AgentMemory& memory, const std::string& kind,
                     const std::string& context) {
    for (const AgentBlocked& b : memory.blocked) {
        if (b.kind == kind && b.context == context && b.failures >= 2) return true;
    }
    return false;
}

AgentObservation observe(const std::filesystem::path& root_in, const std::string& now,
                         const std::filesystem::path& memory_path) {
    const auto observe_start = std::chrono::steady_clock::now();
    const std::filesystem::path root =
        root_in.empty() ? std::filesystem::current_path() : root_in;
    AgentObservation obs;
    obs.timestamp = now.empty() ? agent_utc_now() : now;

    std::string cmake_text, header_text, changelog_text, readme_text;
    const bool have_cmake = read_text(root / "CMakeLists.txt", cmake_text);
    const bool have_header = read_text(root / "src" / "update.hpp", header_text);
    const bool have_changelog = read_text(root / "CHANGELOG.md", changelog_text);
    const bool have_readme = read_text(root / "README.md", readme_text);
    std::string security_text;
    const bool have_security = read_text(root / "SECURITY.md", security_text);
    const std::string repo_agent_section =
        have_readme ? level2_section(readme_text, "## Repo agent") : "";

    obs.version_cmake = have_cmake ? version_from_cmake(cmake_text) : "";
    obs.version_header = have_header ? version_from_header(header_text) : "";
    const ChangelogTop cl = have_changelog ? parse_changelog_top(changelog_text) : ChangelogTop{};
    obs.version_changelog = cl.version;
    obs.changelog_selftest = cl.selftest;
    obs.changelog_failures = cl.failures;
    const ReadmeFacts rf = have_readme ? parse_readme_facts(readme_text) : ReadmeFacts{};
    obs.readme_selftest = rf.selftest;

    // 1.48.0: read every research doc once and share it across the docs
    // checks (docs_research, english_docs, research_docs). README and
    // CHANGELOG are already in memory above.
    std::vector<std::pair<std::string, std::string>> research_texts;
    {
        std::error_code ec;
        const std::filesystem::path rdir = root / "docs" / "research";
        std::vector<std::filesystem::path> found;
        if (std::filesystem::is_directory(rdir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(rdir, ec)) {
                if (entry.is_regular_file() && entry.path().extension() == ".md") {
                    found.push_back(entry.path());
                }
            }
        }
        std::sort(found.begin(), found.end());
        for (const auto& path : found) {
            std::string text;
            if (read_text(path, text)) {
                research_texts.emplace_back(path.filename().string(), std::move(text));
            }
        }
    }

    // 1.50.0: read every workflow file once and share it across the release
    // workflow check, the workflow pin check and the CI signal.
    std::vector<std::pair<std::string, std::string>> workflow_texts;
    {
        std::error_code ec;
        const std::filesystem::path wdir = root / ".github" / "workflows";
        std::vector<std::filesystem::path> found;
        if (std::filesystem::is_directory(wdir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(wdir, ec)) {
                const auto ext = entry.path().extension().string();
                if (entry.is_regular_file() && (ext == ".yml" || ext == ".yaml")) {
                    found.push_back(entry.path());
                }
            }
        }
        std::sort(found.begin(), found.end());
        for (const auto& path : found) {
            std::string text;
            if (read_text(path, text)) {
                workflow_texts.emplace_back(path.filename().string(), std::move(text));
            }
        }
    }

    if (!obs.version_cmake.empty()) {
        obs.version = obs.version_cmake;
    } else if (!obs.version_header.empty()) {
        obs.version = obs.version_header;
    } else {
        obs.version = kWraithVersion;
    }

    if (rf.update_version.empty() && rf.at_version.empty()) {
        obs.version_readme = "";
    } else if (rf.update_version != obs.version_cmake && !rf.update_version.empty()) {
        obs.version_readme = rf.update_version;
    } else if (rf.at_version != obs.version_cmake && !rf.at_version.empty()) {
        obs.version_readme = rf.at_version;
    } else {
        obs.version_readme = !rf.update_version.empty() ? rf.update_version : rf.at_version;
    }

    // ---- tests (saved result from the last selftest run) ----
    obs.tests.command = "cs2-wraith-tests.exe offsets.json";
    obs.tests.total = obs.changelog_selftest;
    obs.tests.failed = obs.changelog_failures;
    obs.tests.passed = std::max(0, obs.changelog_selftest - obs.changelog_failures);
    obs.tests.skipped = 0;

    // ---- version_consistency ----
    {
        AgentCheck c;
        c.name = "version_consistency";
        std::vector<std::string> bad;
        if (obs.version_cmake.empty()) {
            bad.push_back("CMakeLists.txt has no version");
        } else {
            if (obs.version_header != obs.version_cmake) {
                bad.push_back("header " +
                              (obs.version_header.empty() ? std::string("missing")
                                                          : obs.version_header) +
                              " != " + obs.version_cmake);
            }
            if (obs.version_changelog != obs.version_cmake) {
                bad.push_back("changelog " +
                              (obs.version_changelog.empty() ? std::string("missing")
                                                             : obs.version_changelog) +
                              " != " + obs.version_cmake);
            }
            if (rf.update_version != obs.version_cmake) {
                bad.push_back("README update " +
                              (rf.update_version.empty() ? std::string("missing")
                                                         : rf.update_version) +
                              " != " + obs.version_cmake);
            }
            if (rf.at_version != obs.version_cmake) {
                bad.push_back("README tested " +
                              (rf.at_version.empty() ? std::string("missing") : rf.at_version) +
                              " != " + obs.version_cmake);
            }
        }
        c.ok = bad.empty();
        if (c.ok) {
            c.detail = "CMake " + obs.version_cmake + " matches header, changelog and README";
        } else {
            for (std::size_t i = 0; i < bad.size(); ++i) {
                if (i) c.detail += "; ";
                c.detail += bad[i];
            }
        }
        obs.checks.push_back(c);
    }

    // ---- changelog_latest ----
    {
        AgentCheck c;
        c.name = "changelog_latest";
        c.ok = !obs.version_changelog.empty() && obs.version_changelog == obs.version_cmake &&
               obs.changelog_selftest > 0 && obs.changelog_failures == 0;
        if (c.ok) {
            c.detail = "CHANGELOG " + obs.version_changelog + " selftest " +
                       std::to_string(obs.changelog_selftest) + " checks, 0 failures";
        } else if (!have_changelog) {
            c.detail = "CHANGELOG.md missing";
        } else if (obs.version_changelog.empty()) {
            c.detail = "CHANGELOG.md has no version heading";
        } else if (obs.version_changelog != obs.version_cmake) {
            c.detail = "CHANGELOG top " + obs.version_changelog + " != " + obs.version_cmake;
        } else {
            c.detail = "CHANGELOG selftest line missing or reports failures";
        }
        obs.checks.push_back(c);
    }

    // ---- readme_selftest ----
    {
        AgentCheck c;
        c.name = "readme_selftest";
        c.ok = obs.readme_selftest > 0 && obs.changelog_selftest > 0 &&
               obs.readme_selftest == obs.changelog_selftest && rf.failures == 0;
        if (c.ok) {
            c.detail = "README and CHANGELOG both say " +
                       std::to_string(obs.readme_selftest) + " checks";
        } else if (!have_readme) {
            c.detail = "README.md missing";
        } else if (obs.readme_selftest <= 0) {
            c.detail = "README.md has no selftest line";
        } else if (rf.failures != 0) {
            c.detail = "README.md reports " + std::to_string(rf.failures) + " failures";
        } else {
            c.detail = "README " + std::to_string(obs.readme_selftest) +
                       " checks != CHANGELOG " + std::to_string(obs.changelog_selftest);
        }
        obs.checks.push_back(c);
    }

    // ---- docs_research ----
    {
        AgentCheck c;
        c.name = "docs_research";
        const std::string rel = "docs/research/" + obs.version + ".md";
        const std::string want = obs.version + ".md";
        const std::string* found_text = nullptr;
        if (!obs.version.empty()) {
            for (const auto& [name, text] : research_texts) {
                if (name == want) {
                    found_text = &text;
                    break;
                }
            }
        }
        const bool have = found_text != nullptr;
        const std::string text = have ? *found_text : std::string();
        const std::string prefix = "# Research for " + obs.version;
        c.ok = have && text.rfind(prefix, 0) == 0 && text.size() >= 80;
        if (c.ok) {
            c.detail = rel + " present";
        } else if (obs.version.empty()) {
            c.detail = "no version to check";
        } else if (!have) {
            c.detail = rel + " missing";
        } else if (text.rfind(prefix, 0) != 0) {
            c.detail = rel + " has the wrong heading";
        } else {
            c.detail = rel + " is too short";
        }
        obs.checks.push_back(c);
    }

    // ---- config_defaults (README default config block vs Config defaults) ----
    {
        AgentCheck c;
        c.name = "config_defaults";
        std::size_t bs = 0, be = 0;
        const std::string block = have_readme ? readme_config_block(readme_text, &bs, &be) : "";
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (block.empty()) {
            c.detail = "README.md has no Config json block";
        } else {
            try {
                const ojson existing = ojson::parse(block);
                const ojson defaults = ojson::parse(config_defaults_json());
                std::vector<std::string> problems;
                if (!existing.is_object()) {
                    problems.push_back("config block is not an object");
                } else {
                    for (auto it = existing.begin(); it != existing.end(); ++it) {
                        if (!defaults.contains(it.key())) {
                            problems.push_back("extra key " + it.key());
                        } else if (defaults[it.key()] != it.value()) {
                            problems.push_back("value " + it.key());
                        }
                    }
                    for (auto it = defaults.begin(); it != defaults.end(); ++it) {
                        if (!existing.contains(it.key())) {
                            problems.push_back("missing key " + it.key());
                        }
                    }
                }
                c.ok = problems.empty();
                if (c.ok) {
                    c.detail = std::to_string(defaults.size()) + " keys match Config defaults";
                } else {
                    c.detail = "README config block mismatch: ";
                    for (std::size_t i = 0; i < problems.size() && i < 5; ++i) {
                        if (i) c.detail += ", ";
                        c.detail += problems[i];
                    }
                    if (problems.size() > 5) c.detail += " (+" + std::to_string(problems.size() - 5) + ")";
                }
            } catch (const std::exception& e) {
                c.detail = std::string("README config block parse error: ") + e.what();
            }
        }
        obs.checks.push_back(c);
    }

    // ---- readme_preview_flags (README Build flags vs tests/preview.cpp) ----
    {
        AgentCheck c;
        c.name = "readme_preview_flags";
        std::string preview_text;
        const bool have_preview = read_text(root / "tests" / "preview.cpp", preview_text);
        const std::string build = have_readme ? level2_section(readme_text, "## Build") : "";
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (build.empty()) {
            c.detail = "README.md has no Build section";
        } else if (!have_preview) {
            c.detail = "tests/preview.cpp missing";
        } else {
            std::set<std::string> doc_flags, code_flags;
            const std::regex drx(R"(`(--[a-z0-9-]+)`)");
            for (std::sregex_iterator it(build.begin(), build.end(), drx), end; it != end; ++it) {
                doc_flags.insert((*it)[1].str());
            }
            const std::regex crx(R"rx(a\s*==\s*"(--[a-z0-9-]+)")rx");
            for (std::sregex_iterator it(preview_text.begin(), preview_text.end(), crx), end;
                 it != end; ++it) {
                code_flags.insert((*it)[1].str());
            }
            std::vector<std::string> missing_in_code, missing_in_docs;
            for (const std::string& f : doc_flags) {
                if (!code_flags.count(f)) missing_in_code.push_back(f);
            }
            for (const std::string& f : code_flags) {
                if (!doc_flags.count(f)) missing_in_docs.push_back(f);
            }
            c.ok = missing_in_code.empty() && missing_in_docs.empty();
            if (c.ok) {
                c.detail = std::to_string(code_flags.size()) +
                           " preview flags match tests/preview.cpp";
            } else {
                c.detail = "flags: ";
                for (const std::string& f : missing_in_code) c.detail += "README-only " + f + " ";
                for (const std::string& f : missing_in_docs) c.detail += "code-only " + f + " ";
                c.detail = trim(c.detail);
            }
        }
        obs.checks.push_back(c);
    }

    // ---- layout_files (README Layout block matches the real files) ----
    {
        AgentCheck c;
        c.name = "layout_files";
        if (!have_readme) {
            c.detail = "README.md missing";
        } else {
            const std::vector<std::string> entries = readme_layout_entries(readme_text);
            if (entries.empty()) {
                c.detail = "README.md has no Layout block";
            } else {
                std::vector<std::string> missing, unlisted;
                std::set<std::string> matched;
                for (const std::string& entry : entries) {
                    const std::filesystem::path ep(entry);
                    const std::string fname = ep.filename().string();
                    if (fname.size() > 2 && fname.compare(fname.size() - 2, 2, ".*") == 0) {
                        const std::string stem = fname.substr(0, fname.size() - 2);
                        const std::filesystem::path dir = root / ep.parent_path();
                        bool found = false;
                        std::error_code lec;
                        if (std::filesystem::is_directory(dir, lec)) {
                            for (const auto& de : std::filesystem::directory_iterator(dir, lec)) {
                                if (!de.is_regular_file()) continue;
                                const std::string n = de.path().filename().string();
                                if (n.size() > stem.size() + 1 &&
                                    n.compare(0, stem.size(), stem) == 0 &&
                                    n[stem.size()] == '.') {
                                    found = true;
                                    matched.insert((ep.parent_path() / n).generic_string());
                                }
                            }
                        }
                        if (!found) missing.push_back(entry);
                    } else {
                        std::error_code fec;
                        if (std::filesystem::is_regular_file(root / ep, fec)) {
                            matched.insert(ep.generic_string());
                        } else {
                            missing.push_back(entry);
                        }
                    }
                }
                for (const char* sub : {"src", "tests", "tools"}) {
                    const std::filesystem::path dir = root / sub;
                    std::error_code lec;
                    if (!std::filesystem::is_directory(dir, lec)) continue;
                    for (const auto& de : std::filesystem::directory_iterator(dir, lec)) {
                        if (!de.is_regular_file()) continue;
                        const std::string rel =
                            (std::filesystem::path(sub) / de.path().filename()).generic_string();
                        if (!matched.count(rel)) unlisted.push_back(rel);
                    }
                }
                std::sort(unlisted.begin(), unlisted.end());
                c.ok = missing.empty() && unlisted.empty();
                if (c.ok) {
                    c.detail = "Layout lists " + std::to_string(entries.size()) +
                               " paths; all exist and cover " + std::to_string(matched.size()) +
                               " files";
                } else {
                    c.detail = "layout: ";
                    for (const std::string& m : missing) c.detail += "missing " + m + " ";
                    for (const std::string& u : unlisted) c.detail += "unlisted " + u + " ";
                    c.detail = trim(c.detail);
                }
            }
        }
        obs.checks.push_back(c);
    }

    // ---- readme_links (relative links in README.md point at real files) ----
    {
        AgentCheck c;
        c.name = "readme_links";
        if (!have_readme) {
            c.detail = "README.md missing";
        } else {
            static const std::regex lrx(R"(\]\(([^)]+)\))");
            std::vector<std::string> checked, missing;
            std::set<std::string> seen;
            for (std::sregex_iterator it(readme_text.begin(), readme_text.end(), lrx), end;
                 it != end; ++it) {
                std::string target = trim((*it)[1].str());
                const std::size_t sp = target.find_first_of(" \t");
                if (sp != std::string::npos) target = target.substr(0, sp);
                if (target.empty() || target[0] == '#' || target.rfind("http://", 0) == 0 ||
                    target.rfind("https://", 0) == 0 || target.rfind("mailto:", 0) == 0) {
                    continue;
                }
                const std::size_t hash = target.find('#');
                if (hash != std::string::npos) target = target.substr(0, hash);
                if (target.empty() || !seen.insert(target).second) continue;
                checked.push_back(target);
                std::error_code lec;
                if (!std::filesystem::exists(root / target, lec)) missing.push_back(target);
            }
            c.ok = missing.empty();
            if (c.ok) {
                c.detail = std::to_string(checked.size()) + " relative links resolve";
            } else {
                c.detail = "missing link targets: ";
                for (std::size_t i = 0; i < missing.size() && i < 4; ++i) {
                    if (i) c.detail += ", ";
                    c.detail += missing[i];
                }
                if (missing.size() > 4) c.detail += " (+" + std::to_string(missing.size() - 4) + ")";
            }
        }
        obs.checks.push_back(c);
    }

    // ---- license_match (LICENSE is MIT and README says MIT) ----
    {
        AgentCheck c;
        c.name = "license_match";
        std::string license_text;
        const bool have_license = read_text(root / "LICENSE", license_text);
        const bool license_mit = have_license && license_text.rfind("MIT License", 0) == 0;
        const bool readme_mit = have_readme && readme_text.find("MIT") != std::string::npos &&
                                readme_text.find("LICENSE") != std::string::npos;
        c.ok = license_mit && readme_mit;
        if (c.ok) {
            c.detail = "LICENSE is MIT and README says MIT";
        } else if (!have_license) {
            c.detail = "LICENSE missing";
        } else if (!license_mit) {
            c.detail = "LICENSE is not MIT";
        } else {
            c.detail = "README does not mention MIT and LICENSE";
        }
        obs.checks.push_back(c);
    }

    // ---- security_doc (SECURITY.md has reporting, supported versions and threat model) ----
    {
        AgentCheck c;
        c.name = "security_doc";
        if (!have_security) {
            c.detail = "SECURITY.md missing";
        } else {
            std::vector<std::string> missing;
            if (security_text.find("## Reporting") == std::string::npos) missing.push_back("Reporting");
            if (security_text.find("## Supported versions") == std::string::npos) {
                missing.push_back("Supported versions");
            }
            if (security_text.find("## Threat model") == std::string::npos) {
                missing.push_back("Threat model");
            }
            c.ok = missing.empty();
            if (c.ok) {
                c.detail = "SECURITY.md covers reporting, supported versions and threat model";
            } else {
                c.detail = "SECURITY.md misses: ";
                for (std::size_t i = 0; i < missing.size(); ++i) {
                    if (i) c.detail += ", ";
                    c.detail += missing[i];
                }
            }
        }
        obs.checks.push_back(c);
    }

    // ---- gitignore_rules (build output and local config stay out of git) ----
    {
        AgentCheck c;
        c.name = "gitignore_rules";
        std::string ignore_text;
        const bool have_ignore = read_text(root / ".gitignore", ignore_text);
        if (!have_ignore) {
            c.detail = ".gitignore missing";
        } else {
            const std::vector<std::string> missing = missing_gitignore_rules(ignore_text);
            c.ok = missing.empty();
            if (c.ok) {
                c.detail = std::to_string(required_gitignore_rules().size()) +
                           " ignore rules present";
            } else {
                c.detail = ".gitignore misses: ";
                for (std::size_t i = 0; i < missing.size(); ++i) {
                    if (i) c.detail += ", ";
                    c.detail += missing[i];
                }
            }
        }
        obs.checks.push_back(c);
    }

    // ---- gitattributes_rules (line-ending rules keep text files stable on Windows) ----
    {
        AgentCheck c;
        c.name = "gitattributes_rules";
        std::string attr_text;
        const bool have_attr = read_text(root / ".gitattributes", attr_text);
        if (!have_attr) {
            c.detail = ".gitattributes missing";
        } else {
            const std::vector<std::string> missing = missing_gitattributes_rules(attr_text);
            c.ok = missing.empty();
            if (c.ok) {
                c.detail = std::to_string(required_gitattributes_rules().size()) +
                           " line-ending rules present";
            } else {
                c.detail = ".gitattributes misses: ";
                for (std::size_t i = 0; i < missing.size(); ++i) {
                    if (i) c.detail += ", ";
                    c.detail += missing[i];
                }
            }
        }
        obs.checks.push_back(c);
    }

    // ---- offsets_valid + deps ----
    {
        AgentCheck c;
        c.name = "offsets_valid";
        const std::filesystem::path off_path = root / "offsets.json";
        Offsets off;
        std::string oerr;
        bool gen_ok = false;
        std::time_t gen_time = 0;
        if (off.load(off_path, oerr)) {
            obs.offsets_generated_utc = read_offsets_generated_utc(off_path);
            if (obs.offsets_generated_utc.empty()) {
                c.detail = "offsets.json has no generated_utc";
            } else if (!parse_utc(obs.offsets_generated_utc, gen_time)) {
                c.detail = "offsets.json generated_utc is not ISO 8601 UTC";
            } else {
                c.ok = true;
                gen_ok = true;
                c.detail = "loads; generated " + obs.offsets_generated_utc;
            }
        } else {
            c.detail = oerr;
        }
        obs.checks.push_back(c);

        std::error_code ec;
        obs.deps.missing = std::filesystem::exists(off_path, ec) ? 0 : 1;
        obs.deps.outdated = 0;
        int age_days = 0;
        double age = 0.0;
        if (gen_ok) {
            std::time_t now_time = 0;
            if (obs.timestamp.empty() || !parse_utc(obs.timestamp, now_time)) now_time = std::time(nullptr);
            age = std::difftime(now_time, gen_time) / 86400.0;
            age_days = age > 0.0 ? static_cast<int>(age) : 0;
            if (age > 7.0) obs.deps.outdated = 1;
        }
        {
            AgentCheck f;
            f.name = "offsets_fresh";
            if (!gen_ok) {
                f.detail = "offsets.json is not valid";
            } else {
                f.ok = age <= 7.0;
                f.detail = "offsets.json is " + std::to_string(age_days) + " days old (max 7)";
            }
            obs.checks.push_back(f);
        }
        std::string json_ver = "missing";
        std::string jtext;
        const std::filesystem::path json_path = root / "third_party" / "nlohmann" / "json.hpp";
        auto parse_json_ver = [&](const std::string& text) {
            std::smatch m;
            const std::regex vrx(R"(#define\s+NLOHMANN_JSON_VERSION_MAJOR\s+([0-9]+))");
            const std::regex vrx2(R"(#define\s+NLOHMANN_JSON_VERSION_MINOR\s+([0-9]+))");
            const std::regex vrx3(R"(#define\s+NLOHMANN_JSON_VERSION_PATCH\s+([0-9]+))");
            std::string ma, mi, pa;
            if (std::regex_search(text, m, vrx)) ma = m[1].str();
            if (std::regex_search(text, m, vrx2)) mi = m[1].str();
            if (std::regex_search(text, m, vrx3)) pa = m[1].str();
            if (!ma.empty() && !mi.empty() && !pa.empty()) json_ver = ma + "." + mi + "." + pa;
        };
        // The version defines sit near the top of json.hpp; read only the
        // first 16 KB and fall back to the full file only if they are missing.
        if (read_text_prefix(json_path, 16384, jtext)) {
            obs.deps.pinned = 1;
            parse_json_ver(jtext);
            if (json_ver == "missing" && read_text(json_path, jtext)) parse_json_ver(jtext);
        }
        obs.deps.detail = "offsets " + std::to_string(age_days) + " days old; nlohmann json " +
                          json_ver + " vendored";
    }

    // ---- english_docs (simple English, no Spanish leftovers) ----
    {
        AgentCheck c;
        c.name = "english_docs";
        std::vector<std::pair<std::string, const std::string*>> docs;
        if (have_readme) docs.emplace_back("README.md", &readme_text);
        if (have_changelog) docs.emplace_back("CHANGELOG.md", &changelog_text);
        if (have_security) docs.emplace_back("SECURITY.md", &security_text);
        for (const auto& [name, text] : research_texts) docs.emplace_back(name, &text);
        static const unsigned char kAccentPairs[][2] = {
            {0xC3, 0xA1}, {0xC3, 0xA9}, {0xC3, 0xAD}, {0xC3, 0xB3}, {0xC3, 0xBA},
            {0xC3, 0xBC}, {0xC3, 0xB1}, {0xC3, 0x81}, {0xC3, 0x89}, {0xC3, 0x8D},
            {0xC3, 0x93}, {0xC3, 0x9A}, {0xC3, 0x91}, {0xC2, 0xBF}, {0xC2, 0xA1}};
        static const std::unordered_set<std::string_view> kSpanishWords = {
            "el", "la", "los", "las", "que", "para", "con", "por", "una", "del", "es", "son",
            "este", "esta", "estos", "estas", "como", "pero", "sobre", "entre", "cuando",
            "donde", "desde", "hasta", "todo", "todos", "toda", "todas", "muy", "hay", "ser",
            "puede", "hacer"};
        int scanned = 0;
        int hits = 0;
        std::vector<std::string> samples;
        for (const auto& [name, text_ptr] : docs) {
            const std::string& text = *text_ptr;
            ++scanned;
            // One pass over the bytes finds every accented letter and sign.
            for (std::size_t i = 0; i + 1 < text.size(); ++i) {
                const unsigned char b0 = static_cast<unsigned char>(text[i]);
                if (b0 != 0xC3 && b0 != 0xC2) continue;
                const unsigned char b1 = static_cast<unsigned char>(text[i + 1]);
                for (const auto& pair : kAccentPairs) {
                    if (pair[0] == b0 && pair[1] == b1) {
                        ++hits;
                        if (samples.size() < 3) samples.push_back(name + " accent");
                        ++i;
                        break;
                    }
                }
            }
            // Word scan instead of a case-insensitive regex: same word list,
            // much faster on the full docs set.
            for (std::size_t i = 0; i < text.size();) {
                if (std::isalpha(static_cast<unsigned char>(text[i]))) {
                    std::size_t j = i;
                    char word[16];
                    std::size_t len = 0;
                    while (j < text.size() && std::isalpha(static_cast<unsigned char>(text[j]))) {
                        if (len < sizeof(word)) {
                            word[len++] = static_cast<char>(
                                std::tolower(static_cast<unsigned char>(text[j])));
                        }
                        ++j;
                    }
                    const std::string_view view(word, len);
                    if (kSpanishWords.count(view)) {
                        ++hits;
                        if (samples.size() < 3) samples.push_back(name + ": " + std::string(view));
                    }
                    i = j;
                } else {
                    ++i;
                }
            }
        }
        c.ok = scanned > 0 && hits == 0;
        if (scanned == 0) {
            c.detail = "no docs found";
        } else if (hits == 0) {
            c.detail = std::to_string(scanned) + " docs clean";
        } else {
            c.detail = std::to_string(hits) + " Spanish hits (";
            for (std::size_t i = 0; i < samples.size(); ++i) {
                if (i) c.detail += ", ";
                c.detail += samples[i];
            }
            c.detail += ")";
        }
        obs.checks.push_back(c);
    }

    // ---- release_workflow ----
    {
        AgentCheck c;
        c.name = "release_workflow";
        const std::string* rel_ptr = nullptr;
        const std::string* bld_ptr = nullptr;
        for (const auto& [name, text] : workflow_texts) {
            if (name == "windows-release.yml") rel_ptr = &text;
            if (name == "build.yml") bld_ptr = &text;
        }
        const bool have_rel = rel_ptr != nullptr;
        const bool have_bld = bld_ptr != nullptr;
        const std::string rel_text = have_rel ? *rel_ptr : std::string();
        const std::string bld_text = have_bld ? *bld_ptr : std::string();
        std::vector<std::string> missing;
        if (!have_rel) {
            missing.push_back("windows-release.yml");
        } else {
            for (const char* asset : {"cs2-wraith.exe", "cs2-wraith-tests.exe", "offsets.json",
                                      "README.md", "LICENSE", "SECURITY.md", "SHA256SUMS.txt"}) {
                if (rel_text.find(asset) == std::string::npos) missing.push_back(asset);
            }
        }
        if (!have_bld) {
            missing.push_back("build.yml");
        } else if (bld_text.find("cs2-wraith-tests.exe") == std::string::npos) {
            missing.push_back("build selftest");
        }
        c.ok = missing.empty();
        if (c.ok) {
            c.detail = "release workflow lists all 7 assets; build runs selftest";
        } else {
            c.detail = "missing: ";
            for (std::size_t i = 0; i < missing.size(); ++i) {
                if (i) c.detail += ", ";
                c.detail += missing[i];
            }
        }
        obs.checks.push_back(c);
    }

    // ---- workflow_pins (workflows pin actions to commit SHAs and stay read-only) ----
    {
        AgentCheck c;
        c.name = "workflow_pins";
        std::vector<std::string> problems;
        int pinned = 0;
        for (const auto& [name, text] : workflow_texts) {
            if (text.find("pull_request_target") != std::string::npos) {
                problems.push_back(name + " uses pull_request_target");
            }
            const bool perms_ok =
                text.find("\npermissions:\n  contents: read") != std::string::npos ||
                text.rfind("permissions:\n  contents: read", 0) == 0 ||
                text.find("\npermissions: read-all") != std::string::npos ||
                text.rfind("permissions: read-all", 0) == 0;
            if (!perms_ok) problems.push_back(name + " has no read-only permissions");
            std::istringstream ss(text);
            std::string line;
            while (std::getline(ss, line)) {
                const std::string t = trim(line);
                std::string rest;
                if (t.rfind("uses:", 0) == 0) {
                    rest = trim(t.substr(5));
                } else if (t.rfind("- uses:", 0) == 0) {
                    rest = trim(t.substr(7));
                } else {
                    continue;
                }
                const std::size_t sp = rest.find_first_of(" \t");
                const std::string ref = sp == std::string::npos ? rest : rest.substr(0, sp);
                if (ref.rfind("./", 0) == 0) continue;
                const std::size_t at = ref.rfind('@');
                bool good = at != std::string::npos && at + 1 < ref.size();
                if (good) {
                    const std::string sha = ref.substr(at + 1);
                    if (sha.size() != 40) {
                        good = false;
                    } else {
                        for (char ch : sha) {
                            if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
                                good = false;
                                break;
                            }
                        }
                    }
                }
                if (!good) {
                    problems.push_back(name + " unpinned " + ref);
                } else {
                    ++pinned;
                }
            }
        }
        c.ok = problems.empty() && !workflow_texts.empty();
        if (workflow_texts.empty()) {
            c.detail = "no workflow files found";
        } else if (c.ok) {
            c.detail = std::to_string(workflow_texts.size()) + " workflows pinned to commit SHAs (" +
                       std::to_string(pinned) + " uses) with read-only permissions";
        } else {
            c.detail = "workflow pins: ";
            for (std::size_t i = 0; i < problems.size() && i < 4; ++i) {
                if (i) c.detail += "; ";
                c.detail += problems[i];
            }
            if (problems.size() > 4) c.detail += " (+" + std::to_string(problems.size() - 4) + ")";
        }
        obs.checks.push_back(c);
    }

    // ---- research_docs (every docs/research/<version>.md is well formed) ----
    {
        AgentCheck c;
        c.name = "research_docs";
        std::vector<std::string> bad;
        for (const auto& [name, text] : research_texts) {
            const std::string ver = name.size() > 3 ? name.substr(0, name.size() - 3) : name;
            const std::size_t nl = text.find('\n');
            const std::string first =
                trim(text.substr(0, nl == std::string::npos ? text.size() : nl));
            if (first != "# Research for " + ver) {
                bad.push_back(name + " heading");
            } else if (text.size() < 80) {
                bad.push_back(name + " too short");
            }
        }
        c.ok = !research_texts.empty() && bad.empty();
        if (research_texts.empty()) {
            c.detail = "no research docs found";
        } else if (bad.empty()) {
            c.detail = std::to_string(research_texts.size()) + " research docs clean";
        } else {
            c.detail = "research docs: ";
            for (std::size_t i = 0; i < bad.size() && i < 4; ++i) {
                if (i) c.detail += ", ";
                c.detail += bad[i];
            }
            if (bad.size() > 4) c.detail += " (+" + std::to_string(bad.size() - 4) + ")";
        }
        obs.checks.push_back(c);
    }

    // ---- research_coverage (every changelog version has a research doc) ----
    {
        AgentCheck c;
        c.name = "research_coverage";
        std::vector<std::string> versions;
        if (have_changelog) {
            std::istringstream ss(changelog_text);
            std::string line;
            static const std::regex hrx(R"(^##\s+([0-9]+\.[0-9]+\.[0-9]+)\s*$)");
            while (std::getline(ss, line)) {
                std::smatch m;
                if (std::regex_match(line, m, hrx)) versions.push_back(m[1].str());
            }
        }
        std::set<std::string> docs;
        for (const auto& entry : research_texts) docs.insert(entry.first);
        std::vector<std::string> missing;
        for (const std::string& v : versions) {
            if (!docs.count(v + ".md")) missing.push_back(v);
        }
        if (!have_changelog) {
            c.detail = "CHANGELOG.md missing";
        } else if (versions.empty()) {
            c.detail = "CHANGELOG.md has no version headings";
        } else {
            c.ok = missing.empty();
            if (c.ok) {
                c.detail = std::to_string(versions.size()) +
                           " changelog versions have research docs";
            } else {
                c.detail = "missing research docs: ";
                for (std::size_t i = 0; i < missing.size(); ++i) {
                    if (i) c.detail += ", ";
                    c.detail += "docs/research/" + missing[i] + ".md";
                }
            }
        }
        obs.checks.push_back(c);
    }

    // ---- changelog_order (versions go down and every section has a clean selftest line) ----
    {
        AgentCheck c;
        c.name = "changelog_order";
        std::vector<std::pair<std::string, std::size_t>> heads;
        if (have_changelog) {
            std::istringstream ss(changelog_text);
            std::string line;
            std::size_t offset = 0;
            static const std::regex hrx(R"(^##\s+([0-9]+\.[0-9]+\.[0-9]+)\s*$)");
            while (std::getline(ss, line)) {
                std::smatch m;
                if (std::regex_match(line, m, hrx)) heads.emplace_back(m[1].str(), offset);
                offset += line.size() + 1;
            }
        }
        std::vector<std::string> problems;
        if (!have_changelog) {
            problems.push_back("CHANGELOG.md missing");
        } else if (heads.empty()) {
            problems.push_back("no version headings");
        } else {
            for (std::size_t i = 1; i < heads.size(); ++i) {
                if (!semver_greater(heads[i - 1].first, heads[i].first)) {
                    problems.push_back(heads[i - 1].first + " is not above " + heads[i].first);
                }
            }
            static const std::regex srx(R"(Selftest:\s*([0-9]+)\s+checks,\s*([0-9]+)\s+failures)");
            for (std::size_t i = 0; i < heads.size(); ++i) {
                const std::size_t from = heads[i].second;
                const std::size_t to = (i + 1 < heads.size()) ? heads[i + 1].second
                                                              : changelog_text.size();
                const std::string sec = changelog_text.substr(from, to - from);
                std::smatch m;
                if (!std::regex_search(sec, m, srx)) {
                    problems.push_back(heads[i].first + " has no selftest line");
                } else if (std::atoi(m[2].str().c_str()) != 0) {
                    problems.push_back(heads[i].first + " reports selftest failures");
                }
            }
        }
        c.ok = problems.empty();
        if (c.ok) {
            c.detail = std::to_string(heads.size()) + " changelog versions in order";
        } else {
            c.detail = "changelog: ";
            for (std::size_t i = 0; i < problems.size() && i < 4; ++i) {
                if (i) c.detail += ", ";
                c.detail += problems[i];
            }
            if (problems.size() > 4) c.detail += " (+" + std::to_string(problems.size() - 4) + ")";
        }
        obs.checks.push_back(c);
    }

    // ---- readme_agent_flags (README Repo agent section lists every --agent-* flag) ----
    {
        AgentCheck c;
        c.name = "readme_agent_flags";
        std::string main_text;
        const bool have_main = read_text(root / "src" / "main.cpp", main_text);
        const std::string& section = repo_agent_section;
        std::set<std::string> flags;
        if (have_main) {
            static const std::regex frx(R"rx(L"(--agent-[a-z0-9-]+)")rx");
            for (std::sregex_iterator it(main_text.begin(), main_text.end(), frx), end;
                 it != end; ++it) {
                flags.insert((*it)[1].str());
            }
        }
        std::vector<std::string> missing;
        for (const std::string& f : flags) {
            if (!mentions_flag(section, f)) missing.push_back(f);
        }
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (section.empty()) {
            c.detail = "README.md has no Repo agent section";
        } else if (!have_main) {
            c.detail = "src/main.cpp missing";
        } else if (flags.empty()) {
            c.detail = "no --agent-* flags in src/main.cpp";
        } else if (missing.empty()) {
            c.ok = true;
            c.detail = std::to_string(flags.size()) + " agent flags documented in README";
        } else {
            c.detail = "README Repo agent section misses: ";
            for (std::size_t i = 0; i < missing.size(); ++i) {
                if (i) c.detail += ", ";
                c.detail += missing[i];
            }
        }
        obs.checks.push_back(c);
    }

    // ---- readme_agent_example (example agent line has the right format and selftest count) ----
    {
        AgentCheck c;
        c.name = "readme_agent_example";
        std::size_t ex_start = 0, ex_len = 0;
        const bool have_example = have_readme && find_agent_example_line(readme_text, ex_start, ex_len);
        const std::string example = have_example ? trim(readme_text.substr(ex_start, ex_len)) : "";
        const std::string dot = "\xC2\xB7";
        const std::regex fmt("^agent: .+ " + dot + " hit rate [0-9]+% \\([0-9]+/[0-9]+\\) " + dot +
                             " [0-9]+ blocked$");
        static const std::regex srx(R"(selftest count to ([0-9]+))");
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (!have_example) {
            c.detail = "README.md has no agent example line";
        } else if (!std::regex_match(example, fmt)) {
            c.detail = "README.md agent example line has the wrong format";
        } else {
            std::smatch m;
            if (std::regex_search(example, m, srx) && obs.changelog_selftest > 0) {
                const int n = std::atoi(m[1].str().c_str());
                if (n != obs.changelog_selftest) {
                    c.detail = "README agent example says " + std::to_string(n) +
                               " checks but CHANGELOG says " + std::to_string(obs.changelog_selftest);
                } else {
                    c.ok = true;
                    c.detail = "agent example line matches the format and " + std::to_string(n) +
                               " checks";
                }
            } else {
                c.ok = true;
                c.detail = "agent example line matches the report format";
            }
        }
        obs.checks.push_back(c);
    }

    // ---- memory_health (memory file is valid, consistent and has known kinds) ----
    const std::filesystem::path memory_file =
        memory_path.empty() ? root / "agent-memory.json" : memory_path;
    AgentMemory mem_view;
    bool mem_view_exists = false;
    bool mem_view_ok = false;
    {
        AgentCheck c;
        c.name = "memory_health";
        const std::filesystem::path& mp = memory_file;
        std::error_code ec;
        mem_view_exists = std::filesystem::exists(mp, ec);
        if (!mem_view_exists) {
            c.ok = true;
            c.detail = "no memory yet";
        } else {
            std::string mtext;
            std::vector<std::string> problems;
            if (!read_text(mp, mtext)) {
                problems.push_back("cannot read file");
            } else {
                bool parsed = false;
                json raw;
                try {
                    raw = json::parse(mtext);
                    parsed = true;
                    if (!raw.is_object()) {
                        problems.push_back("root is not an object");
                    } else if (raw.contains("history") && raw["history"].is_array() &&
                               raw["history"].size() > static_cast<std::size_t>(kMaxHistory)) {
                        problems.push_back("history has " + std::to_string(raw["history"].size()) +
                                           " rows (max " + std::to_string(kMaxHistory) + ")");
                    }
                } catch (const std::exception& e) {
                    problems.push_back(std::string("invalid JSON: ") + e.what());
                }
                if (parsed && problems.empty()) {
                    AgentMemory m;
                    std::string lerr;
                    if (!parse_agent_memory_json(raw, m, lerr)) {
                        problems.push_back(lerr.empty() ? "cannot load memory" : lerr);
                    } else {
                        mem_view = m;
                        mem_view_ok = true;
                        for (const auto& [kind, st] : m.stats) {
                            if (!agent_is_known_kind(kind)) {
                                problems.push_back("unknown stats kind " + kind);
                            } else if (st.wins < 0 || st.losses < 0 || st.tries != st.wins + st.losses) {
                                problems.push_back("stats " + kind + " counts do not add up");
                            } else if (st.streak < 0 || st.win_streak < 0) {
                                problems.push_back("stats " + kind + " has a negative streak");
                            } else if (st.tries == 0) {
                                problems.push_back("stats " + kind + " has no tries");
                            }
                        }
                        for (const auto& [key, st] : m.contexts) {
                            const std::size_t bar = key.find('|');
                            if (bar == std::string::npos || bar == 0 || bar + 1 >= key.size()) {
                                problems.push_back("bad context key " + key);
                                continue;
                            }
                            const std::string kind = key.substr(0, bar);
                            if (!agent_is_known_kind(kind)) {
                                problems.push_back("unknown context kind " + kind);
                            } else if (st.wins < 0 || st.losses < 0 ||
                                       st.tries != st.wins + st.losses) {
                                problems.push_back("context " + key + " counts do not add up");
                            } else if (st.streak < 0 || st.win_streak < 0) {
                                problems.push_back("context " + key + " has a negative streak");
                            } else if (st.tries == 0) {
                                problems.push_back("context " + key + " has no tries");
                            }
                        }
                        for (std::size_t i = 0; i < m.blocked.size(); ++i) {
                            const AgentBlocked& b = m.blocked[i];
                            if (!agent_is_known_kind(b.kind)) {
                                problems.push_back("blocked unknown kind " + b.kind);
                            } else if (b.context.empty()) {
                                problems.push_back("blocked " + b.kind + " has no context");
                            } else if (b.failures < 2) {
                                problems.push_back("blocked " + b.kind + " has fewer than 2 failures");
                            } else if (b.cooldown_min <= 0 || b.cooldown_until.empty()) {
                                problems.push_back("blocked " + b.kind + " has no cooldown");
                            } else {
                                std::time_t t = 0;
                                if (!parse_utc(b.cooldown_until, t)) {
                                    problems.push_back("blocked " + b.kind + " has a bad cooldown time");
                                }
                            }
                            for (std::size_t j = 0; j < i; ++j) {
                                if (m.blocked[j].kind == b.kind &&
                                    m.blocked[j].context == b.context) {
                                    problems.push_back("duplicate blocked " + b.kind + " (" +
                                                       b.context + ")");
                                    break;
                                }
                            }
                        }
                        for (const AgentHistoryEntry& h : m.history) {
                            if (!agent_is_known_kind(h.kind)) {
                                problems.push_back(
                                    "unknown history kind " +
                                    (h.kind.empty() ? std::string("(empty)") : h.kind));
                            } else if (h.context.empty()) {
                                problems.push_back("history " + h.kind + " has no context");
                            } else {
                                std::time_t t = 0;
                                if (!parse_utc(h.ts, t)) {
                                    problems.push_back("history " + h.kind + " has a bad time");
                                }
                            }
                        }
                        if (m.cycles < 0) problems.push_back("negative cycle count");
                        if (m.idle_cycles < 0) problems.push_back("negative idle cycle count");
                        if (m.idle_cycles > m.cycles) {
                            problems.push_back("idle cycles exceed total cycles");
                        }
                        const AgentLastObserve& lo = m.last_observe;
                        if (!lo.ts.empty()) {
                            std::time_t t = 0;
                            if (!parse_utc(lo.ts, t)) {
                                problems.push_back("last observe has a bad time");
                            }
                        }
                        if (lo.checks_ok < 0 || lo.checks_total < 0) {
                            problems.push_back("last observe has negative checks");
                        } else if (lo.checks_ok > lo.checks_total) {
                            problems.push_back("last observe ok count exceeds total");
                        }
                        if (!(lo.observe_ms >= 0.0)) {
                            problems.push_back("last observe has a bad duration");
                        }
                    }
                }
            }
            c.ok = problems.empty();
            if (c.ok) {
                c.detail = "memory ok: " + std::to_string(mem_view.stats.size()) + " actions, " +
                           std::to_string(mem_view.history.size()) + " history rows, " +
                           std::to_string(mem_view.blocked.size()) + " blocked";
            } else {
                c.detail = "memory issues: ";
                for (std::size_t i = 0; i < problems.size() && i < 4; ++i) {
                    if (i) c.detail += "; ";
                    c.detail += problems[i];
                }
                if (problems.size() > 4) {
                    c.detail += " (+" + std::to_string(problems.size() - 4) + ")";
                }
            }
        }
        obs.checks.push_back(c);
    }

    // ---- memory_history_match (stats, contexts and blocks match complete history) ----
    {
        AgentCheck c;
        c.name = "memory_history_match";
        if (!mem_view_exists) {
            c.ok = true;
            c.detail = "no memory yet";
        } else if (!mem_view_ok) {
            c.detail = "memory cannot load";
        } else if (mem_view.history.size() >= static_cast<std::size_t>(kMaxHistory)) {
            c.ok = true;
            c.detail = "history is at the " + std::to_string(kMaxHistory) +
                       " row cap; counts not checked";
        } else {
            const HistorySummary hs = summarize_history(mem_view.history);
            std::vector<std::string> problems;
            std::set<std::string> kind_keys;
            for (const auto& [k, s] : mem_view.stats) kind_keys.insert(k);
            for (const auto& [k, s] : hs.stats) kind_keys.insert(k);
            for (const std::string& k : kind_keys) {
                const auto mi = mem_view.stats.find(k);
                const auto hi = hs.stats.find(k);
                if (hi == hs.stats.end()) {
                    problems.push_back("stats " + k + " has no history rows");
                } else if (mi == mem_view.stats.end()) {
                    problems.push_back("history has rows for " + k + " but stats is missing");
                } else if (!same_stats(mi->second, hi->second)) {
                    problems.push_back("stats " + k + " does not match history (" +
                                       std::to_string(mi->second.wins) + "/" +
                                       std::to_string(mi->second.losses) + " vs " +
                                       std::to_string(hi->second.wins) + "/" +
                                       std::to_string(hi->second.losses) + ")");
                }
            }
            std::set<std::string> ctx_keys;
            for (const auto& [k, s] : mem_view.contexts) ctx_keys.insert(k);
            for (const auto& [k, s] : hs.contexts) ctx_keys.insert(k);
            for (const std::string& k : ctx_keys) {
                const auto mi = mem_view.contexts.find(k);
                const auto hi = hs.contexts.find(k);
                if (hi == hs.contexts.end()) {
                    problems.push_back("context " + k + " has no history rows");
                } else if (mi == mem_view.contexts.end()) {
                    problems.push_back("history has rows for context " + k + " but it is missing");
                } else if (!same_stats(mi->second, hi->second)) {
                    problems.push_back("context " + k + " does not match history (" +
                                       std::to_string(mi->second.wins) + "/" +
                                       std::to_string(mi->second.losses) + " vs " +
                                       std::to_string(hi->second.wins) + "/" +
                                       std::to_string(hi->second.losses) + ")");
                }
            }
            std::map<std::string, AgentBlocked> blocked_by_key;
            for (const AgentBlocked& b : mem_view.blocked) {
                blocked_by_key[agent_context_key(b.kind, b.context)] = b;
            }
            for (const auto& [key, exp] : hs.blocks) {
                const auto it = blocked_by_key.find(key);
                if (it == blocked_by_key.end()) {
                    problems.push_back("history shows " + exp.kind + " (" + exp.context +
                                       ") failed " + std::to_string(exp.failures) +
                                       " times in a row but it is not blocked");
                } else if (it->second.failures != exp.failures) {
                    problems.push_back("blocked " + exp.kind + " (" + exp.context +
                                       ") failures do not match history");
                }
            }
            for (const auto& [key, b] : blocked_by_key) {
                if (!hs.blocks.count(key)) {
                    problems.push_back("blocked " + b.kind + " (" + b.context +
                                       ") has no failure streak in history");
                }
            }
            c.ok = problems.empty();
            if (c.ok) {
                c.detail = "history matches stats, contexts and blocks (" +
                           std::to_string(hs.rows) + " rows)";
            } else {
                c.detail = "memory history mismatch: ";
                for (std::size_t i = 0; i < problems.size() && i < 4; ++i) {
                    if (i) c.detail += "; ";
                    c.detail += problems[i];
                }
                if (problems.size() > 4) {
                    c.detail += " (+" + std::to_string(problems.size() - 4) + ")";
                }
            }
        }
        obs.checks.push_back(c);
    }

    // ---- readme_agent_kinds (README Repo agent section lists every action kind) ----
    {
        AgentCheck c;
        c.name = "readme_agent_kinds";
        const std::string& section = repo_agent_section;
        const std::vector<std::string> kinds = agent_known_kinds();
        std::vector<std::string> missing;
        for (const std::string& k : kinds) {
            if (!mentions_token(section, k)) missing.push_back(k);
        }
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (section.empty()) {
            c.detail = "README.md has no Repo agent section";
        } else if (missing.empty()) {
            c.ok = true;
            c.detail = std::to_string(kinds.size()) + " action kinds documented in README";
        } else {
            c.detail = "README Repo agent section misses: ";
            for (std::size_t i = 0; i < missing.size(); ++i) {
                if (i) c.detail += ", ";
                c.detail += missing[i];
            }
        }
        obs.checks.push_back(c);
    }

    // ---- readme_agent_check_names (README Repo agent section lists every check name) ----
    {
        AgentCheck c;
        c.name = "readme_agent_check_names";
        const std::string& section = repo_agent_section;
        const std::vector<std::string> names = agent_check_names();
        std::vector<std::string> missing;
        for (const std::string& n : names) {
            if (!mentions_token(section, n)) missing.push_back(n);
        }
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (section.empty()) {
            c.detail = "README.md has no Repo agent section";
        } else if (missing.empty()) {
            c.ok = true;
            c.detail = std::to_string(names.size()) + " check names documented in README";
        } else {
            c.detail = "README Repo agent section misses checks: ";
            for (std::size_t i = 0; i < missing.size(); ++i) {
                if (i) c.detail += ", ";
                c.detail += missing[i];
            }
        }
        obs.checks.push_back(c);
    }

    // ---- readme_agent_learning (README Repo agent section states the learning line) ----
    {
        AgentCheck c;
        c.name = "readme_agent_learning";
        const std::string& section = repo_agent_section;
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (section.empty()) {
            c.detail = "README.md has no Repo agent section";
        } else if (section.find(agent_learning_line()) == std::string::npos) {
            c.detail = "README Repo agent section misses the learning line";
        } else {
            c.ok = true;
            c.detail = "README states the learning line";
        }
        obs.checks.push_back(c);
    }

    // ---- readme_agent_checks (README Repo agent section states the real check count) ----
    {
        AgentCheck c;
        c.name = "readme_agent_checks";
        const int expected = static_cast<int>(obs.checks.size()) + 1;  // this check is last
        const std::string& section = repo_agent_section;
        static const std::regex crx(R"(runs\s+([0-9]+)\s+cheap\s+repo\s+checks)");
        std::smatch m;
        if (!have_readme) {
            c.detail = "README.md missing";
        } else if (section.empty()) {
            c.detail = "README.md has no Repo agent section";
        } else if (!std::regex_search(section, m, crx)) {
            c.detail = "README Repo agent section has no check count";
        } else {
            const int stated = std::atoi(m[1].str().c_str());
            c.ok = stated == expected;
            if (c.ok) {
                c.detail = "README says " + std::to_string(stated) + " cheap repo checks";
            } else {
                c.detail = "README says " + std::to_string(stated) +
                           " cheap repo checks but observe runs " + std::to_string(expected);
            }
        }
        obs.checks.push_back(c);
    }

    // ---- CI signal (workflow files present; last run not queried) ----
    {
        for (const auto& [name, text] : workflow_texts) obs.ci.workflows.push_back(name);
        obs.ci.state = obs.ci.workflows.empty() ? "missing" : "unknown";
        obs.ci.detail = obs.ci.workflows.empty() ? "no workflow files"
                                                 : "workflow files present; last run not checked";
    }

    // ---- recent errors (failing checks + update log) ----
    for (const AgentCheck& c : obs.checks) {
        if (!c.ok && obs.errors.size() < 10) {
            obs.errors.push_back(c.name + ": " + c.detail);
        }
    }
    std::string ulog;
    if (obs.errors.size() < 10 && read_text(root / "update" / "update.log", ulog)) {
        std::istringstream ss(ulog);
        std::string line;
        while (std::getline(ss, line) && obs.errors.size() < 10) {
            const std::string low = [&] {
                std::string s = line;
                for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                return s;
            }();
            if (low.find("failed") != std::string::npos || low.find("error") != std::string::npos) {
                const std::string t = trim(line);
                if (!t.empty()) obs.errors.push_back("update.log: " + t);
            }
        }
    }

    obs.observe_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - observe_start)
            .count();
    return obs;
}

std::vector<AgentCandidate> decide(const AgentObservation& obs, const AgentMemory& memory) {
    std::vector<AgentCandidate> out;
    auto add = [&](const std::string& kind, const std::string& context, const std::string& title,
                   const std::string& reason, double base, const std::string& expected) {
        AgentCandidate c;
        c.id = kind + ":" + context;
        c.kind = kind;
        c.context = context;
        c.title = title;
        c.reason = reason;
        c.base = base;
        c.expected = expected;
        c.score = base * (0.25 + 0.75 * agent_effective_rate(memory, kind, context, obs.timestamp));
        out.push_back(c);
    };

    if (check_failed(obs, "version_consistency") && !obs.version_cmake.empty()) {
        if (!obs.version_header.empty() && obs.version_header != obs.version_cmake) {
            add("sync_version_header", "src/update.hpp",
                "Sync version header to " + obs.version_cmake,
                "src/update.hpp says " + obs.version_header + " but CMakeLists.txt says " +
                    obs.version_cmake,
                0.95, "src/update.hpp matches CMakeLists.txt");
        }
        if (!obs.version_readme.empty() && obs.version_readme != obs.version_cmake) {
            add("sync_readme_version", "README.md",
                "Update README version mentions to " + obs.version_cmake,
                "README.md says " + obs.version_readme + " but CMakeLists.txt says " +
                    obs.version_cmake,
                0.85, "README.md version mentions match CMakeLists.txt");
        }
    }
    if (check_failed(obs, "readme_selftest") && obs.changelog_selftest > 0 &&
        obs.readme_selftest != obs.changelog_selftest) {
        add("sync_readme_selftest", "README.md",
            "Sync README selftest count to " + std::to_string(obs.changelog_selftest),
            "README.md says " + std::to_string(obs.readme_selftest) +
                " checks but CHANGELOG.md says " + std::to_string(obs.changelog_selftest),
            0.80, "README.md and CHANGELOG.md selftest counts match");
    }
    if (check_failed(obs, "config_defaults")) {
        const AgentCheck* c = find_check(obs, "config_defaults");
        add("sync_readme_config", "README.md",
            "Rewrite README default config block from Config defaults",
            c ? c->detail : "README config block differs from Config defaults", 0.75,
            "README.md config block matches config.cpp defaults");
    }
    if (check_failed(obs, "offsets_valid")) {
        const AgentCheck* c = find_check(obs, "offsets_valid");
        add("refresh_offsets", "offsets.json", "Regenerate offsets.json from the dumper",
            c ? c->detail : "offsets.json does not load", 0.90,
            "offsets.json loads and is fresh");
    } else if (check_failed(obs, "offsets_fresh")) {
        const AgentCheck* c = find_check(obs, "offsets_fresh");
        add("refresh_offsets", "offsets.json", "Refresh stale offsets.json",
            c ? c->detail : "offsets.json is older than 7 days", 0.60,
            "offsets.json is fresh");
    }
    if (check_failed(obs, "gitignore_rules")) {
        const AgentCheck* c = find_check(obs, "gitignore_rules");
        add("sync_gitignore", ".gitignore", "Add missing build rules to .gitignore",
            c ? c->detail : ".gitignore misses build rules", 0.72,
            ".gitignore ignores build output and local config");
    }
    if (check_failed(obs, "gitattributes_rules")) {
        const AgentCheck* c = find_check(obs, "gitattributes_rules");
        add("sync_gitattributes", ".gitattributes",
            "Add missing line-ending rules to .gitattributes",
            c ? c->detail : ".gitattributes misses line-ending rules", 0.71,
            ".gitattributes keeps LF text and CRLF project files");
    }
    if (check_failed(obs, "readme_agent_flags")) {
        const AgentCheck* c = find_check(obs, "readme_agent_flags");
        add("sync_readme_agent_flags", "README.md", "Document the agent CLI flags in README",
            c ? c->detail : "README Repo agent section misses agent flags", 0.70,
            "README.md lists every agent flag from src/main.cpp");
    }
    if (check_failed(obs, "readme_agent_checks")) {
        const AgentCheck* c = find_check(obs, "readme_agent_checks");
        add("sync_readme_agent_checks", "README.md", "Sync the README agent check count",
            c ? c->detail : "README check count differs from the real check count", 0.68,
            "README.md states the real number of repo checks");
    }
    if (check_failed(obs, "readme_agent_kinds")) {
        const AgentCheck* c = find_check(obs, "readme_agent_kinds");
        add("sync_readme_agent_kinds", "README.md", "Document the agent action kinds in README",
            c ? c->detail : "README Repo agent section misses action kinds", 0.66,
            "README.md lists every agent action kind");
    }
    if (check_failed(obs, "readme_agent_check_names")) {
        const AgentCheck* c = find_check(obs, "readme_agent_check_names");
        add("sync_readme_agent_check_names", "README.md",
            "Document the repo check names in README",
            c ? c->detail : "README Repo agent section misses check names", 0.64,
            "README.md lists every repo check name");
    }
    if (check_failed(obs, "readme_agent_learning")) {
        const AgentCheck* c = find_check(obs, "readme_agent_learning");
        add("sync_readme_agent_learning", "README.md", "Sync the README agent learning line",
            c ? c->detail : "README Repo agent section misses the learning line", 0.63,
            "README.md states the learning line");
    }
    if (check_failed(obs, "readme_agent_example")) {
        const AgentCheck* c = find_check(obs, "readme_agent_example");
        add("sync_readme_agent_example", "README.md",
            "Sync the README agent example to the selftest count",
            c ? c->detail : "README agent example differs from the CHANGELOG selftest count", 0.65,
            "README.md agent example matches the report format and selftest count");
    }
    if (check_failed(obs, "memory_health") || check_failed(obs, "memory_history_match")) {
        std::string reason;
        if (const AgentCheck* c = find_check(obs, "memory_health"); c && !c->ok) {
            reason = c->detail;
        }
        if (const AgentCheck* c = find_check(obs, "memory_history_match"); c && !c->ok) {
            if (!reason.empty()) reason += "; ";
            reason += c->detail;
        }
        add("repair_memory", "agent-memory.json", "Repair agent memory health",
            reason.empty() ? "agent-memory.json has inconsistent data" : reason, 0.56,
            "agent-memory.json is clean and consistent");
    }

    std::stable_sort(out.begin(), out.end(), [&](const AgentCandidate& a, const AgentCandidate& b) {
        if (std::fabs(a.score - b.score) > 1e-9) return a.score > b.score;
        if (std::fabs(a.base - b.base) > 1e-9) return a.base > b.base;
        const auto tries_of = [&](const std::string& kind) {
            const auto it = memory.stats.find(kind);
            return it == memory.stats.end() ? 0 : it->second.tries;
        };
        const int ta = tries_of(a.kind);
        const int tb = tries_of(b.kind);
        if (ta != tb) return ta < tb;
        if (a.kind != b.kind) return a.kind < b.kind;
        return a.context < b.context;
    });
    return out;
}

AgentActionResult act(const AgentCandidate& candidate, const AgentOptions& options) {
    const std::filesystem::path root =
        options.root.empty() ? std::filesystem::current_path() : options.root;
    const bool dry = options.dry_run;
    auto fail = [](const std::string& detail) {
        return AgentActionResult{false, false, detail};
    };
    auto done = [&](bool changed, const std::string& detail) {
        return AgentActionResult{true, changed, detail};
    };

    if (candidate.kind == "sync_version_header") {
        std::string cmake_text, header_text;
        if (!read_text(root / "CMakeLists.txt", cmake_text)) return fail("cannot read CMakeLists.txt");
        if (!read_text(root / "src" / "update.hpp", header_text))
            return fail("cannot read src/update.hpp");
        const std::string version = version_from_cmake(cmake_text);
        if (version.empty()) return fail("CMakeLists.txt has no version");
        static const std::regex rx(R"rx((#define\s+CS2_WRAITH_VERSION\s+")[^"]*("))rx");
        if (!std::regex_search(header_text, rx)) {
            return fail("src/update.hpp has no CS2_WRAITH_VERSION define");
        }
        const std::string out = replace_matches(
            header_text, rx, [&](const std::smatch& m) { return m[1].str() + version + m[2].str(); });
        if (out == header_text) return done(false, "src/update.hpp already says " + version);
        if (dry) return done(true, "would set CS2_WRAITH_VERSION to " + version);
        std::string err;
        if (!write_text_atomic(root / "src" / "update.hpp", out, err)) return fail(err);
        return done(true, "set CS2_WRAITH_VERSION to " + version);
    }

    if (candidate.kind == "sync_readme_version") {
        std::string cmake_text, readme;
        if (!read_text(root / "CMakeLists.txt", cmake_text)) return fail("cannot read CMakeLists.txt");
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const std::string version = version_from_cmake(cmake_text);
        if (version.empty()) return fail("CMakeLists.txt has no version");
        static const std::regex urx(R"((update\s+)[0-9]+\.[0-9]+\.[0-9]+(\s+ready))");
        static const std::regex arx(
            R"((\*\*[0-9]+\s+checks,\s*[0-9]+\s+failures\*\*\s+at\s+)[0-9]+\.[0-9]+\.[0-9]+(\.))");
        std::string out = replace_matches(
            readme, urx, [&](const std::smatch& m) { return m[1].str() + version + m[2].str(); });
        out = replace_matches(
            out, arx, [&](const std::smatch& m) { return m[1].str() + version + m[2].str(); });
        if (out == readme) {
            if (!std::regex_search(readme, urx) && !std::regex_search(readme, arx)) {
                return fail("README.md has no version mentions to update");
            }
            return done(false, "README.md already says " + version);
        }
        if (dry) return done(true, "would update README.md version mentions to " + version);
        std::string err;
        if (!write_text_atomic(root / "README.md", out, err)) return fail(err);
        return done(true, "updated README.md version mentions to " + version);
    }

    if (candidate.kind == "sync_readme_selftest") {
        std::string changelog, readme;
        if (!read_text(root / "CHANGELOG.md", changelog)) return fail("cannot read CHANGELOG.md");
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const ChangelogTop cl = parse_changelog_top(changelog);
        if (cl.selftest <= 0) return fail("CHANGELOG.md has no selftest line");
        static const std::regex rx(R"((\*\*)[0-9]+(\s+checks,\s*0\s+failures\*\*))");
        if (!std::regex_search(readme, rx)) return fail("README.md has no selftest line");
        const std::string out = replace_matches(readme, rx, [&](const std::smatch& m) {
            return m[1].str() + std::to_string(cl.selftest) + m[2].str();
        });
        if (out == readme) return done(false, "README.md already says " + std::to_string(cl.selftest));
        if (dry) return done(true, "would set README.md selftest count to " + std::to_string(cl.selftest));
        std::string err;
        if (!write_text_atomic(root / "README.md", out, err)) return fail(err);
        return done(true, "set README.md selftest count to " + std::to_string(cl.selftest));
    }

    if (candidate.kind == "sync_readme_config") {
        std::string readme;
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        std::size_t bs = 0, be = 0;
        const std::string block = readme_config_block(readme, &bs, &be);
        if (block.empty()) return fail("README.md has no Config json block");
        ojson existing;
        ojson defaults;
        try {
            existing = ojson::parse(block);
            defaults = ojson::parse(config_defaults_json());
        } catch (const std::exception& e) {
            return fail(std::string("cannot parse config JSON: ") + e.what());
        }
        if (!existing.is_object()) return fail("README config block is not an object");
        ojson out = ojson::object();
        for (auto it = existing.begin(); it != existing.end(); ++it) {
            if (defaults.contains(it.key())) out[it.key()] = defaults[it.key()];
        }
        for (auto it = defaults.begin(); it != defaults.end(); ++it) {
            if (!out.contains(it.key())) out[it.key()] = it.value();
        }
        const std::string new_block = out.dump(2);
        if (new_block == block) return done(false, "README config block already matches Config defaults");
        if (dry) return done(true, "would rewrite README default config block");
        std::string updated = readme;
        updated.replace(bs, be - bs, new_block);
        std::string err;
        if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
        return done(true, "rewrote README default config block");
    }

    if (candidate.kind == "refresh_offsets") {
        if (dry) return done(false, "would run python tools/update_offsets.py");
        if (!options.allow_commands) return fail("commands are disabled in this environment");
        std::error_code ec;
        if (!std::filesystem::exists(root / "tools" / "update_offsets.py", ec)) {
            return fail("tools/update_offsets.py not found");
        }
        const std::string before = read_offsets_generated_utc(root / "offsets.json");
        std::string output, run_err;
        DWORD exit_code = 1;
        if (!run_hidden_command(root, L"python tools/update_offsets.py", 120000, output, exit_code,
                                run_err)) {
            return fail("offsets update failed: " + run_err);
        }
        if (exit_code != 0) {
            std::string tail = trim(output);
            if (tail.size() > 200) tail = tail.substr(tail.size() - 200);
            for (char& ch : tail) {
                if (ch == '\n' || ch == '\r') ch = ' ';
            }
            return fail("python tools/update_offsets.py failed (exit " + std::to_string(exit_code) +
                        ")" + (tail.empty() ? "" : ": " + tail));
        }
        Offsets off;
        std::string oerr;
        if (!off.load(root / "offsets.json", oerr)) {
            return fail("offsets.json invalid after update: " + oerr);
        }
        const std::string after = read_offsets_generated_utc(root / "offsets.json");
        const bool changed = before.empty() || before != after;
        return done(changed, "offsets.json refreshed" +
                                 (after.empty() ? std::string() : " (generated " + after + ")"));
    }

    if (candidate.kind == "sync_gitignore") {
        const std::filesystem::path path = root / ".gitignore";
        std::string text;
        std::error_code ec;
        if (!read_text(path, text)) {
            if (std::filesystem::exists(path, ec)) return fail("cannot read .gitignore");
            text.clear();
        }
        const std::vector<std::string> missing = missing_gitignore_rules(text);
        if (missing.empty()) return done(false, ".gitignore already has every build rule");
        std::string names;
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) names += ", ";
            names += missing[i];
        }
        if (dry) return done(true, "would add .gitignore rules: " + names);
        std::string updated = text;
        if (!updated.empty() && updated.back() != '\n') updated.push_back('\n');
        for (const std::string& rule : missing) updated += rule + "\n";
        std::string err;
        if (!write_text_atomic(path, updated, err)) return fail(err);
        return done(true, "added .gitignore rules: " + names);
    }

    if (candidate.kind == "sync_gitattributes") {
        const std::filesystem::path path = root / ".gitattributes";
        std::string text;
        std::error_code ec;
        if (!read_text(path, text)) {
            if (std::filesystem::exists(path, ec)) return fail("cannot read .gitattributes");
            text.clear();
        }
        const std::vector<std::string> missing = missing_gitattributes_rules(text);
        if (missing.empty()) return done(false, ".gitattributes already has every line-ending rule");
        std::string names;
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) names += ", ";
            names += missing[i];
        }
        if (dry) return done(true, "would add .gitattributes rules: " + names);
        std::string updated = text;
        if (!updated.empty() && updated.back() != '\n') updated.push_back('\n');
        for (const std::string& rule : missing) updated += rule + "\n";
        std::string err;
        if (!write_text_atomic(path, updated, err)) return fail(err);
        return done(true, "added .gitattributes rules: " + names);
    }

    if (candidate.kind == "sync_readme_agent_flags") {
        std::string main_text, readme;
        if (!read_text(root / "src" / "main.cpp", main_text)) return fail("cannot read src/main.cpp");
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const std::string sec = level2_section(readme, "## Repo agent");
        if (sec.empty()) return fail("README.md has no Repo agent section");
        std::set<std::string> flags;
        static const std::regex frx(R"rx(L"(--agent-[a-z0-9-]+)")rx");
        for (std::sregex_iterator it(main_text.begin(), main_text.end(), frx), end; it != end;
             ++it) {
            flags.insert((*it)[1].str());
        }
        if (flags.empty()) return fail("no --agent-* flags in src/main.cpp");
        std::vector<std::string> missing;
        for (const std::string& f : flags) {
            if (!mentions_flag(sec, f)) missing.push_back(f);
        }
        if (missing.empty()) return done(false, "README.md already lists every agent flag");
        std::string line = "Extra flags for custom paths: ";
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) line += (i + 1 == missing.size()) ? " and " : ", ";
            const std::string& f = missing[i];
            if (f == "--agent-root") {
                line += "`--agent-root <dir>` (repo folder)";
            } else if (f == "--agent-memory") {
                line += "`--agent-memory <file>` (memory file)";
            } else {
                line += "`" + f + "`";
            }
        }
        line += ".";
        std::string names;
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) names += ", ";
            names += missing[i];
        }
        if (dry) return done(true, "would add agent flags to README.md: " + names);
        const std::size_t sec_pos = readme.find("## Repo agent");
        const std::size_t next = readme.find("\n## ", sec_pos + 1);
        std::string updated = readme;
        if (next == std::string::npos) {
            if (!updated.empty() && updated.back() != '\n') updated.push_back('\n');
            updated += "\n" + line + "\n";
        } else {
            updated.insert(next, "\n" + line + "\n");
        }
        std::string err;
        if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
        return done(true, "added agent flags to README.md: " + names);
    }

    if (candidate.kind == "sync_readme_agent_checks") {
        std::string readme;
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const std::size_t sec_pos = readme.find("## Repo agent");
        if (sec_pos == std::string::npos) return fail("README.md has no Repo agent section");
        const std::size_t next = readme.find("\n## ", sec_pos + 1);
        const std::size_t sec_end = next == std::string::npos ? readme.size() : next;
        const std::string sec = readme.substr(sec_pos, sec_end - sec_pos);
        static const std::regex crx(R"((runs\s+)([0-9]+)(\s+cheap\s+repo\s+checks))");
        if (!std::regex_search(sec, crx)) {
            return fail("README Repo agent section has no check count");
        }
        const int count = static_cast<int>(observe(root, "", options.memory_path).checks.size());
        const std::string new_sec = replace_matches(
            sec, crx,
            [&](const std::smatch& m) { return m[1].str() + std::to_string(count) + m[3].str(); });
        if (new_sec == sec) {
            return done(false, "README.md already says " + std::to_string(count) + " repo checks");
        }
        if (dry) return done(true, "would set README agent check count to " + std::to_string(count));
        std::string updated = readme;
        updated.replace(sec_pos, sec_end - sec_pos, new_sec);
        std::string err;
        if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
        return done(true, "set README agent check count to " + std::to_string(count));
    }

    if (candidate.kind == "sync_readme_agent_kinds") {
        std::string readme;
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const std::size_t sec_pos = readme.find("## Repo agent");
        if (sec_pos == std::string::npos) return fail("README.md has no Repo agent section");
        const std::size_t next = readme.find("\n## ", sec_pos + 1);
        const std::size_t sec_end = next == std::string::npos ? readme.size() : next;
        const std::string sec = readme.substr(sec_pos, sec_end - sec_pos);
        std::vector<std::string> missing;
        for (const std::string& k : agent_known_kinds()) {
            if (!mentions_token(sec, k)) missing.push_back(k);
        }
        if (missing.empty()) return done(false, "README.md already lists every action kind");
        std::string names;
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) names += ", ";
            names += missing[i];
        }
        static const std::string kMarker = "Action kinds:";
        const std::size_t marker = readme.find(kMarker, sec_pos);
        if (marker != std::string::npos && marker < sec_end) {
            const std::size_t line_start = readme.rfind('\n', marker);
            const std::size_t from = line_start == std::string::npos ? 0 : line_start + 1;
            std::size_t line_end = readme.find('\n', marker);
            if (line_end == std::string::npos) line_end = readme.size();
            std::string line = readme.substr(from, line_end - from);
            if (!line.empty() && line.back() == '.') line.pop_back();
            for (const std::string& k : missing) line += ", `" + k + "`";
            line += ".";
            if (dry) return done(true, "would add action kinds to README.md: " + names);
            std::string updated = readme;
            updated.replace(from, line_end - from, line);
            std::string err;
            if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
            return done(true, "added action kinds to README.md: " + names);
        }
        std::string line = "Action kinds: ";
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) line += ", ";
            line += "`" + missing[i] + "`";
        }
        line += ".";
        if (dry) return done(true, "would add action kinds to README.md: " + names);
        std::string updated = readme;
        if (next == std::string::npos) {
            if (!updated.empty() && updated.back() != '\n') updated.push_back('\n');
            updated += "\n" + line + "\n";
        } else {
            updated.insert(next, "\n" + line + "\n");
        }
        std::string err;
        if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
        return done(true, "added action kinds to README.md: " + names);
    }

    if (candidate.kind == "sync_readme_agent_check_names") {
        std::string readme;
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const std::size_t sec_pos = readme.find("## Repo agent");
        if (sec_pos == std::string::npos) return fail("README.md has no Repo agent section");
        const std::size_t next = readme.find("\n## ", sec_pos + 1);
        const std::size_t sec_end = next == std::string::npos ? readme.size() : next;
        const std::string sec = readme.substr(sec_pos, sec_end - sec_pos);
        std::vector<std::string> missing;
        for (const std::string& n : agent_check_names()) {
            if (!mentions_token(sec, n)) missing.push_back(n);
        }
        if (missing.empty()) return done(false, "README.md already lists every check name");
        std::string names;
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) names += ", ";
            names += missing[i];
        }
        static const std::string kMarker = "Checks:";
        const std::size_t marker = readme.find(kMarker, sec_pos);
        if (marker != std::string::npos && marker < sec_end) {
            const std::size_t line_start = readme.rfind('\n', marker);
            const std::size_t from = line_start == std::string::npos ? 0 : line_start + 1;
            std::size_t line_end = readme.find('\n', marker);
            if (line_end == std::string::npos) line_end = readme.size();
            std::string line = readme.substr(from, line_end - from);
            if (!line.empty() && line.back() == '.') line.pop_back();
            for (const std::string& n : missing) line += ", `" + n + "`";
            line += ".";
            if (dry) return done(true, "would add check names to README.md: " + names);
            std::string updated = readme;
            updated.replace(from, line_end - from, line);
            std::string err;
            if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
            return done(true, "added check names to README.md: " + names);
        }
        std::string line = "Checks: ";
        for (std::size_t i = 0; i < missing.size(); ++i) {
            if (i) line += ", ";
            line += "`" + missing[i] + "`";
        }
        line += ".";
        if (dry) return done(true, "would add check names to README.md: " + names);
        std::string updated = readme;
        if (next == std::string::npos) {
            if (!updated.empty() && updated.back() != '\n') updated.push_back('\n');
            updated += "\n" + line + "\n";
        } else {
            updated.insert(next, "\n" + line + "\n");
        }
        std::string err;
        if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
        return done(true, "added check names to README.md: " + names);
    }

    if (candidate.kind == "sync_readme_agent_learning") {
        std::string readme;
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const std::size_t sec_pos = readme.find("## Repo agent");
        if (sec_pos == std::string::npos) return fail("README.md has no Repo agent section");
        const std::size_t next = readme.find("\n## ", sec_pos + 1);
        const std::size_t sec_end = next == std::string::npos ? readme.size() : next;
        const std::string sec = readme.substr(sec_pos, sec_end - sec_pos);
        const std::string want = agent_learning_line();
        if (sec.find(want) != std::string::npos) {
            return done(false, "README.md already states the learning line");
        }
        const std::size_t lpos = sec.find("Learning:");
        if (lpos != std::string::npos) {
            const std::size_t ls = sec.rfind('\n', lpos);
            const std::size_t from = sec_pos + (ls == std::string::npos ? 0 : ls + 1);
            std::size_t le = readme.find('\n', sec_pos + lpos);
            if (le == std::string::npos) le = readme.size();
            if (dry) return done(true, "would update the README learning line");
            std::string updated = readme;
            updated.replace(from, le - from, want);
            std::string err;
            if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
            return done(true, "updated the README learning line");
        }
        if (dry) return done(true, "would add the learning line to README.md");
        std::string updated = readme;
        if (next == std::string::npos) {
            if (!updated.empty() && updated.back() != '\n') updated.push_back('\n');
            updated += "\n" + want + "\n";
        } else {
            updated.insert(next, "\n" + want + "\n");
        }
        std::string err;
        if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
        return done(true, "added the learning line to README.md");
    }

    if (candidate.kind == "sync_readme_agent_example") {
        std::string changelog, readme;
        if (!read_text(root / "CHANGELOG.md", changelog)) return fail("cannot read CHANGELOG.md");
        if (!read_text(root / "README.md", readme)) return fail("cannot read README.md");
        const ChangelogTop cl = parse_changelog_top(changelog);
        if (cl.selftest <= 0) return fail("CHANGELOG.md has no selftest line");
        std::size_t ex_start = 0, ex_len = 0;
        if (!find_agent_example_line(readme, ex_start, ex_len)) {
            return fail("README.md has no agent example line");
        }
        const std::string line = readme.substr(ex_start, ex_len);
        static const std::regex srx(R"(selftest count to ([0-9]+))");
        std::smatch m;
        if (!std::regex_search(line, m, srx)) {
            return fail("README agent example has no selftest count to update");
        }
        const std::string out_line = replace_matches(line, srx, [&](const std::smatch&) {
            return "selftest count to " + std::to_string(cl.selftest);
        });
        if (out_line == line) {
            return done(false, "README agent example already says " + std::to_string(cl.selftest));
        }
        if (dry) {
            return done(true, "would set README agent example to " + std::to_string(cl.selftest) +
                                 " checks");
        }
        std::string updated = readme;
        updated.replace(ex_start, ex_len, out_line);
        std::string err;
        if (!write_text_atomic(root / "README.md", updated, err)) return fail(err);
        return done(true, "set README agent example to " + std::to_string(cl.selftest) + " checks");
    }

    if (candidate.kind == "repair_memory") {
        const std::filesystem::path mp =
            options.memory_path.empty() ? root / "agent-memory.json" : options.memory_path;
        std::error_code ec;
        if (!std::filesystem::exists(mp, ec)) return done(false, "no memory file to repair");
        std::string text;
        if (!read_text(mp, text)) return fail("cannot read " + mp.string());
        bool raw_history_trim = false;
        try {
            const json raw = json::parse(text);
            if (!raw.is_object()) return fail("memory root must be an object");
            if (raw.contains("history") && raw["history"].is_array() &&
                raw["history"].size() > static_cast<std::size_t>(kMaxHistory)) {
                raw_history_trim = true;
            }
        } catch (const std::exception& e) {
            return fail(std::string("memory is not valid JSON: ") + e.what());
        }
        AgentMemory before;
        std::string lerr;
        if (!load_agent_memory(mp, before, lerr)) return fail("cannot load memory: " + lerr);
        AgentMemory fixed = before;
        std::vector<std::string> fixes;
        for (auto it = fixed.stats.begin(); it != fixed.stats.end();) {
            AgentStats& st = it->second;
            if (!agent_is_known_kind(it->first)) {
                fixes.push_back("dropped unknown stats " + it->first);
                it = fixed.stats.erase(it);
                continue;
            }
            if (st.wins < 0) {
                st.wins = 0;
                fixes.push_back("fixed " + it->first + " wins");
            }
            if (st.losses < 0) {
                st.losses = 0;
                fixes.push_back("fixed " + it->first + " losses");
            }
            if (st.streak < 0) {
                st.streak = 0;
                fixes.push_back("fixed " + it->first + " streak");
            }
            if (st.win_streak < 0) {
                st.win_streak = 0;
                fixes.push_back("fixed " + it->first + " win streak");
            }
            if (st.tries != st.wins + st.losses) {
                st.tries = st.wins + st.losses;
                fixes.push_back("recounted " + it->first + " tries");
            }
            if (st.tries == 0) {
                fixes.push_back("dropped empty stats " + it->first);
                it = fixed.stats.erase(it);
                continue;
            }
            ++it;
        }
        for (auto it = fixed.contexts.begin(); it != fixed.contexts.end();) {
            const std::size_t bar = it->first.find('|');
            const bool key_ok = bar != std::string::npos && bar > 0 && bar + 1 < it->first.size();
            if (!key_ok || !agent_is_known_kind(it->first.substr(0, bar))) {
                fixes.push_back("dropped bad context " + it->first);
                it = fixed.contexts.erase(it);
                continue;
            }
            AgentStats& st = it->second;
            if (st.wins < 0) st.wins = 0;
            if (st.losses < 0) st.losses = 0;
            if (st.streak < 0) st.streak = 0;
            if (st.win_streak < 0) {
                st.win_streak = 0;
                fixes.push_back("fixed context " + it->first + " win streak");
            }
            if (st.tries != st.wins + st.losses) {
                st.tries = st.wins + st.losses;
                fixes.push_back("recounted context " + it->first + " tries");
            }
            if (st.tries == 0) {
                fixes.push_back("dropped empty context " + it->first);
                it = fixed.contexts.erase(it);
                continue;
            }
            ++it;
        }
        {
            std::vector<AgentBlocked> kept;
            for (AgentBlocked b : fixed.blocked) {
                if (!agent_is_known_kind(b.kind) || b.context.empty() || b.failures < 2) {
                    fixes.push_back("dropped blocked " + b.kind + " (" + b.context + ")");
                    continue;
                }
                bool dup = false;
                for (const AgentBlocked& k : kept) {
                    if (k.kind == b.kind && k.context == b.context) {
                        dup = true;
                        break;
                    }
                }
                if (dup) {
                    fixes.push_back("dropped duplicate blocked " + b.kind);
                    continue;
                }
                if (b.cooldown_min < 0) {
                    b.cooldown_min = 0;
                    fixes.push_back("fixed cooldown for " + b.kind);
                }
                if (b.cooldown_min == 0) {
                    b.cooldown_min = kAgentBlockCooldownMinutes;
                    fixes.push_back("set cooldown for " + b.kind);
                }
                std::time_t t = 0;
                if (!b.cooldown_until.empty() && !parse_utc(b.cooldown_until, t)) {
                    b.cooldown_until.clear();
                    fixes.push_back("cleared bad cooldown time for " + b.kind);
                }
                if (b.cooldown_until.empty()) {
                    b.cooldown_until = add_minutes_utc(
                        b.since.empty() ? agent_utc_now() : b.since, b.cooldown_min);
                    fixes.push_back("set cooldown time for " + b.kind);
                }
                kept.push_back(b);
            }
            fixed.blocked = kept;
        }
        {
            std::vector<AgentHistoryEntry> kept;
            for (const AgentHistoryEntry& h : fixed.history) {
                std::time_t ht = 0;
                if (h.kind.empty() || !agent_is_known_kind(h.kind) || h.context.empty() ||
                    !parse_utc(h.ts, ht)) {
                    fixes.push_back("dropped bad history row");
                    continue;
                }
                kept.push_back(h);
            }
            if (raw_history_trim || kept.size() > static_cast<std::size_t>(kMaxHistory)) {
                fixes.push_back("trimmed history to " + std::to_string(kMaxHistory) + " rows");
                if (kept.size() > static_cast<std::size_t>(kMaxHistory)) {
                    kept.erase(kept.begin(),
                               kept.end() - static_cast<std::ptrdiff_t>(kMaxHistory));
                }
            }
            fixed.history = kept;
        }
        if (fixed.cycles < 0) {
            fixed.cycles = 0;
            fixes.push_back("fixed cycle count");
        }
        if (fixed.idle_cycles < 0) {
            fixed.idle_cycles = 0;
            fixes.push_back("fixed idle cycle count");
        }
        if (fixed.idle_cycles > fixed.cycles) {
            fixed.idle_cycles = fixed.cycles;
            fixes.push_back("clamped idle cycles");
        }
        {
            AgentLastObserve& lo = fixed.last_observe;
            if (!lo.ts.empty()) {
                std::time_t lt = 0;
                if (!parse_utc(lo.ts, lt)) {
                    lo = AgentLastObserve{};
                    fixes.push_back("cleared bad last observe");
                }
            }
            if (lo.checks_total < 0) {
                lo.checks_total = 0;
                fixes.push_back("fixed last observe total");
            }
            if (lo.checks_ok < 0) {
                lo.checks_ok = 0;
                fixes.push_back("fixed last observe ok count");
            }
            if (lo.checks_ok > lo.checks_total) {
                lo.checks_ok = lo.checks_total;
                fixes.push_back("clamped last observe ok count");
            }
            if (!(lo.observe_ms >= 0.0)) {
                lo.observe_ms = 0.0;
                fixes.push_back("fixed last observe duration");
            }
        }
        if (!raw_history_trim && fixed.history.size() < static_cast<std::size_t>(kMaxHistory)) {
            const HistorySummary hs = summarize_history(fixed.history);
            if (!same_stats_map(fixed.stats, hs.stats)) {
                fixed.stats = hs.stats;
                fixes.push_back("rebuilt stats from history");
            }
            if (!same_stats_map(fixed.contexts, hs.contexts)) {
                fixed.contexts = hs.contexts;
                fixes.push_back("rebuilt contexts from history");
            }
            std::map<std::string, AgentBlocked> existing;
            for (const AgentBlocked& b : fixed.blocked) {
                existing[agent_context_key(b.kind, b.context)] = b;
            }
            std::vector<AgentBlocked> rebuilt;
            for (const auto& [key, exp] : hs.blocks) {
                const auto it = existing.find(key);
                if (it != existing.end()) {
                    AgentBlocked b = it->second;
                    if (b.failures != exp.failures) {
                        b.failures = exp.failures;
                        fixes.push_back("updated blocked " + b.kind + " failures");
                    }
                    if (b.since != exp.since) {
                        b.since = exp.since;
                        fixes.push_back("updated blocked " + b.kind + " start");
                    }
                    if (b.cooldown_min <= 0) {
                        b.cooldown_min = agent_initial_cooldown(fixed, b.kind, b.context);
                        fixes.push_back("set cooldown for " + b.kind);
                    }
                    if (b.cooldown_until.empty()) {
                        b.cooldown_until = add_minutes_utc(exp.cooldown_until, b.cooldown_min);
                        fixes.push_back("set cooldown time for " + b.kind);
                    }
                    rebuilt.push_back(b);
                    existing.erase(it);
                } else {
                    AgentBlocked b;
                    b.kind = exp.kind;
                    b.context = exp.context;
                    b.failures = exp.failures;
                    b.since = exp.since;
                    b.cooldown_min = agent_initial_cooldown(fixed, exp.kind, exp.context);
                    b.cooldown_until = add_minutes_utc(exp.cooldown_until, b.cooldown_min);
                    fixes.push_back("added blocked " + b.kind + " (" + b.context + ")");
                    rebuilt.push_back(b);
                }
            }
            for (const auto& [key, b] : existing) {
                fixes.push_back("dropped blocked " + b.kind + " (" + b.context +
                                ") with no failure streak");
            }
            fixed.blocked = rebuilt;
        }
        fixed.version = 1;
        const bool changed = raw_history_trim || memory_to_json(before).dump() != memory_to_json(fixed).dump();
        if (!changed) return done(false, "agent-memory.json is already clean");
        if (dry) {
            return done(true, "would repair agent-memory.json (" + std::to_string(fixes.size()) +
                                 " fixes)");
        }
        std::string serr;
        if (!save_agent_memory(mp, fixed, serr)) return fail(serr);
        std::string detail = "repaired agent-memory.json";
        if (!fixes.empty()) {
            detail += ": ";
            for (std::size_t i = 0; i < fixes.size() && i < 4; ++i) {
                if (i) detail += ", ";
                detail += fixes[i];
            }
            if (fixes.size() > 4) detail += " (+" + std::to_string(fixes.size() - 4) + ")";
        }
        return done(true, detail);
    }

    return fail("unknown action kind: " + candidate.kind);
}

void apply_learning(AgentMemory& memory, const AgentCandidate& candidate,
                    const AgentActionResult& result, const std::string& now, bool explored,
                    bool probe) {
    const std::string ts = now.empty() ? agent_utc_now() : now;
    memory.version = 1;
    AgentHistoryEntry entry;
    entry.ts = ts;
    entry.kind = candidate.kind;
    entry.context = candidate.context;
    entry.score = candidate.score;
    entry.ok = result.ok;
    entry.detail = result.detail;
    entry.explored = explored;
    entry.probe = probe;
    memory.history.push_back(entry);
    if (memory.history.size() > static_cast<std::size_t>(kMaxHistory)) {
        memory.history.erase(memory.history.begin(),
                             memory.history.end() - static_cast<std::ptrdiff_t>(kMaxHistory));
    }

    auto bump = [&](AgentStats& stats) {
        stats.tries += 1;
        if (result.ok) {
            stats.wins += 1;
            stats.streak = 0;
            stats.win_streak += 1;
        } else {
            stats.losses += 1;
            stats.streak += 1;
            stats.win_streak = 0;
        }
        stats.last = ts;
    };
    bump(memory.stats[candidate.kind]);
    AgentStats& ctx = memory.contexts[agent_context_key(candidate.kind, candidate.context)];
    bump(ctx);

    if (result.ok) {
        memory.blocked.erase(
            std::remove_if(memory.blocked.begin(), memory.blocked.end(),
                           [&](const AgentBlocked& b) {
                               return b.kind == candidate.kind && b.context == candidate.context;
                           }),
            memory.blocked.end());
        return;
    }

    // Explicit streak for this target: a success of another action does not
    // reset it, only a success of this kind and target does.
    if (ctx.streak >= 2) {
        auto bit = std::find_if(memory.blocked.begin(), memory.blocked.end(),
                                [&](const AgentBlocked& b) {
                                    return b.kind == candidate.kind && b.context == candidate.context;
                                });
        if (bit != memory.blocked.end()) {
            bit->failures = ctx.streak;
            const int prev = bit->cooldown_min > 0 ? bit->cooldown_min : kAgentBlockCooldownMinutes;
            bit->cooldown_min = std::min(kAgentMaxCooldownMinutes, prev * 2);
            const std::string until = add_minutes_utc(ts, bit->cooldown_min);
            if (!until.empty()) bit->cooldown_until = until;
        } else {
            std::string since = ts;
            int got = 0;
            for (auto it = memory.history.rbegin(); it != memory.history.rend() && got < ctx.streak;
                 ++it) {
                if (it->kind == candidate.kind && it->context == candidate.context && !it->ok) {
                    since = it->ts;
                    ++got;
                }
            }
            AgentBlocked b;
            b.kind = candidate.kind;
            b.context = candidate.context;
            b.failures = ctx.streak;
            b.since = since;
            b.cooldown_min = agent_initial_cooldown(memory, candidate.kind, candidate.context);
            b.cooldown_until = add_minutes_utc(ts, b.cooldown_min);
            memory.blocked.push_back(b);
        }
    }
}

bool load_agent_memory(const std::filesystem::path& file, AgentMemory& out, std::string& err) {
    out = AgentMemory{};
    err.clear();
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return true;
    std::string text;
    if (!read_text(file, text)) {
        err = "cannot read " + file.string();
        return false;
    }
    try {
        const json j = json::parse(text);
        return parse_agent_memory_json(j, out, err);
    } catch (const std::exception& e) {
        err = std::string("parse error: ") + e.what();
        return false;
    }
}

bool save_agent_memory(const std::filesystem::path& file, const AgentMemory& memory,
                       std::string& err) {
    return write_text_atomic(file, memory_to_json(memory).dump(2) + "\n", err);
}

AgentMemory learn(const AgentCandidate& candidate, const AgentActionResult& result,
                  const std::filesystem::path& memory_path, const std::string& now) {
    AgentMemory memory;
    std::string err;
    if (!load_agent_memory(memory_path, memory, err)) memory = AgentMemory{};
    apply_learning(memory, candidate, result, now);
    save_agent_memory(memory_path, memory, err);
    return memory;
}

bool reset_agent_memory(const std::filesystem::path& memory_path,
                        std::filesystem::path& archived, std::string& err) {
    archived.clear();
    std::error_code ec;
    if (std::filesystem::exists(memory_path, ec)) {
        const std::string ts = agent_utc_now();
        std::string compact;
        for (char ch : ts) {
            if (ch != '-' && ch != ':') compact.push_back(ch);
        }
        const std::filesystem::path archive =
            memory_path.parent_path() / ("agent-memory.archive-" + compact + ".json");
        std::filesystem::copy_file(memory_path, archive,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            err = "cannot archive memory: " + ec.message();
            return false;
        }
        archived = archive;
    }
    AgentMemory fresh;
    return save_agent_memory(memory_path, fresh, err);
}

AgentCycleReport run_cycle(const AgentOptions& options) {
    AgentCycleReport rep;
    const std::filesystem::path root =
        options.root.empty() ? std::filesystem::current_path() : options.root;
    rep.memory_path =
        options.memory_path.empty() ? root / "agent-memory.json" : options.memory_path;
    const std::string now = options.now.empty() ? agent_utc_now() : options.now;

    AgentMemory memory;
    std::string merr;
    if (!load_agent_memory(rep.memory_path, memory, merr)) {
        memory = AgentMemory{};
    }
    rep.observation = observe(root, now, rep.memory_path);
    if (!merr.empty()) rep.observation.errors.push_back("agent-memory.json: " + merr);
    rep.candidates = decide(rep.observation, memory);

    const std::string top_id = rep.candidates.empty() ? std::string() : rep.candidates.front().id;
    for (const AgentCandidate& cand : rep.candidates) {
        if (agent_is_blocked(memory, cand.kind, cand.context, now)) {
            ++rep.skipped_blocked;
            continue;
        }
        if (!rep.has_chosen) {
            rep.has_chosen = true;
            rep.chosen = cand;
            rep.explored = !top_id.empty() && cand.id != top_id;
            rep.retried_after_cooldown = agent_has_block(memory, cand.kind, cand.context);
        }
    }

    auto record_observe = [&]() {
        AgentLastObserve lo;
        lo.ts = now;
        lo.checks_total = static_cast<int>(rep.observation.checks.size());
        lo.checks_ok = 0;
        for (const AgentCheck& c : rep.observation.checks) {
            if (c.ok) ++lo.checks_ok;
        }
        lo.observe_ms = rep.observation.observe_ms;
        memory.last_observe = lo;
    };

    if (options.dry_run) {
        rep.result.ok = true;
        rep.result.changed = false;
        rep.result.detail = rep.has_chosen ? "dry run: would " + rep.chosen.title
                                           : "dry run: nothing to do";
    } else if (rep.has_chosen) {
        rep.result = act(rep.chosen, options);
        if (rep.result.ok) {
            // An action such as repair_memory may have saved a new memory
            // file; learn on top of that copy instead of the stale one.
            AgentMemory updated;
            std::string uerr;
            if (load_agent_memory(rep.memory_path, updated, uerr)) memory = updated;
        }
        apply_learning(memory, rep.chosen, rep.result, now, rep.explored,
                       rep.retried_after_cooldown);
        memory.cycles += 1;
        record_observe();
        std::string serr;
        if (!save_agent_memory(rep.memory_path, memory, serr)) {
            rep.observation.errors.push_back("agent-memory.json: " + serr);
        }
    } else {
        rep.result.ok = true;
        rep.result.changed = false;
        rep.result.detail = "nothing to do";
        memory.cycles += 1;
        memory.idle_cycles += 1;
        record_observe();
        std::string serr;
        if (!save_agent_memory(rep.memory_path, memory, serr)) {
            rep.observation.errors.push_back("agent-memory.json: " + serr);
        }
    }

    rep.memory = memory;
    rep.report_line = agent_report_line(rep.has_chosen ? rep.chosen.title : "", memory);
    return rep;
}

AgentStatus status(const std::filesystem::path& memory_path) {
    AgentMemory memory;
    std::string err;
    if (!load_agent_memory(memory_path, memory, err)) memory = AgentMemory{};
    AgentStatus st;
    st.hit_rate = agent_hit_rate(memory);
    st.wins = agent_total_wins(memory);
    st.tries = agent_total_tries(memory);
    const std::size_t recent_rows = std::min<std::size_t>(
        memory.history.size(), static_cast<std::size_t>(kAgentRecencyWindow));
    st.recent_rows = static_cast<int>(recent_rows);
    if (recent_rows > 0) {
        int ok_rows = 0;
        for (auto it = memory.history.end() - static_cast<std::ptrdiff_t>(recent_rows);
             it != memory.history.end(); ++it) {
            if (it->ok) ++ok_rows;
        }
        st.recent_hit_rate = static_cast<double>(ok_rows) / static_cast<double>(recent_rows);
    }
    for (auto it = memory.history.rbegin(); it != memory.history.rend(); ++it) {
        if (!it->ok) break;
        st.win_streak += 1;
    }
    st.blocked_count = static_cast<int>(memory.blocked.size());
    st.per_kind = memory.stats;
    st.contexts = memory.contexts;
    for (const auto& entry : memory.stats) {
        st.per_kind_recent[entry.first] = agent_recent_rate(memory, entry.first, "");
    }
    for (const auto& entry : memory.contexts) {
        const std::size_t bar = entry.first.find('|');
        if (bar == std::string::npos) continue;
        st.context_recent[entry.first] =
            agent_recent_rate(memory, entry.first.substr(0, bar), entry.first.substr(bar + 1));
    }
    st.blocked = memory.blocked;
    st.last_observe = memory.last_observe;
    st.cycles = memory.cycles;
    st.idle_cycles = memory.idle_cycles;
    if (!memory.history.empty()) {
        st.has_last = true;
        st.last = memory.history.back();
    }
    return st;
}

std::string agent_report_line(const std::string& title, const AgentMemory& memory) {
    std::string out = "agent: " + (title.empty() ? std::string("nothing to do") : title);
    out += " \u00B7 hit rate " + percent_text(agent_hit_rate(memory)) + "% (" +
           std::to_string(agent_total_wins(memory)) + "/" + std::to_string(agent_total_tries(memory)) +
           ") \u00B7 " + std::to_string(memory.blocked.size()) + " blocked";
    return out;
}

std::string agent_panel_line(const AgentMemory& memory) {
    const std::string last = memory.history.empty() ? "idle" : memory.history.back().kind;
    return agent_report_line(last, memory);
}

std::wstring agent_panel_line_w(const AgentMemory& memory) {
    const std::string text = agent_panel_line(memory);
    if (text.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (n <= 0) return std::wstring(text.begin(), text.end());
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

std::string agent_status_text(const AgentStatus& st) {
    std::ostringstream os;
    os << "agent status\n";
    os << "hit rate: " << percent_text(st.hit_rate) << "% (" << st.wins << "/" << st.tries << ")\n";
    os << "recent hit rate: " << percent_text(st.recent_hit_rate) << "% over last "
       << st.recent_rows << " actions, win streak " << st.win_streak << "\n";
    os << "cycles: " << st.cycles << " (" << st.idle_cycles << " idle)\n";
    if (st.per_kind.empty()) {
        os << "actions: none yet\n";
    } else {
        os << "actions:\n";
        for (const auto& [kind, s] : st.per_kind) {
            AgentMemory tmp;
            tmp.stats[kind] = s;
            const auto rit = st.per_kind_recent.find(kind);
            const double recent = rit == st.per_kind_recent.end() ? 0.0 : rit->second;
            os << "  " << kind << ": " << s.wins << " wins, " << s.losses << " losses, " << s.tries
               << " tries (rate " << percent_text(agent_rate(tmp, kind)) << "%, recent "
               << percent_text(recent) << "%, confidence " << percent_text(agent_confidence(s))
               << "%, streak " << s.streak << ", win streak " << s.win_streak << ")\n";
        }
    }
    if (!st.contexts.empty()) {
        os << "contexts:\n";
        for (const auto& [key, s] : st.contexts) {
            AgentStats tmp = s;
            const double rate = static_cast<double>(tmp.wins + 1) / (tmp.wins + tmp.losses + 2);
            const auto rit = st.context_recent.find(key);
            const double recent = rit == st.context_recent.end() ? 0.0 : rit->second;
            os << "  " << key << ": " << s.wins << " wins, " << s.losses << " losses, " << s.tries
               << " tries (rate " << percent_text(rate) << "%, recent "
               << percent_text(recent) << "%, confidence " << percent_text(agent_confidence(s))
               << "%, streak " << s.streak << ", win streak " << s.win_streak << ")\n";
        }
    }
    os << "blocked: " << st.blocked.size() << "\n";
    for (const AgentBlocked& b : st.blocked) {
        os << "  " << b.kind << " (" << b.context << "): " << b.failures << " failures since "
           << b.since;
        if (!b.cooldown_until.empty()) {
            os << ", cooldown " << b.cooldown_min << " min until " << b.cooldown_until;
        }
        os << "\n";
    }
    if (!st.last_observe.ts.empty()) {
        const int ms = static_cast<int>(st.last_observe.observe_ms + 0.5);
        os << "last observe: " << st.last_observe.ts << " " << st.last_observe.checks_ok << "/"
           << st.last_observe.checks_total << " checks ok (" << ms << " ms)\n";
    }
    if (st.has_last) {
        os << "last: " << st.last.ts << " " << st.last.kind << " (" << st.last.context << ") "
           << (st.last.ok ? "ok" : "failed") << " - " << st.last.detail << "\n";
    } else {
        os << "last: none\n";
    }
    return os.str();
}

std::string agent_status_json(const AgentStatus& st) {
    json per_kind = json::object();
    for (const auto& [kind, s] : st.per_kind) {
        const double rate = static_cast<double>(s.wins + 1) / (s.wins + s.losses + 2);
        const auto rit = st.per_kind_recent.find(kind);
        const double recent = rit == st.per_kind_recent.end() ? 0.0 : rit->second;
        per_kind[kind] = {{"wins", s.wins},       {"losses", s.losses},
                          {"tries", s.tries},     {"rate", rate},
                          {"recent_rate", recent}, {"confidence", agent_confidence(s)},
                          {"streak", s.streak},   {"win_streak", s.win_streak},
                          {"last", s.last}};
    }
    json contexts = json::object();
    for (const auto& [key, s] : st.contexts) {
        const double rate = static_cast<double>(s.wins + 1) / (s.wins + s.losses + 2);
        const auto rit = st.context_recent.find(key);
        const double recent = rit == st.context_recent.end() ? 0.0 : rit->second;
        contexts[key] = {{"wins", s.wins},       {"losses", s.losses},
                         {"tries", s.tries},     {"rate", rate},
                         {"recent_rate", recent}, {"confidence", agent_confidence(s)},
                         {"streak", s.streak},   {"win_streak", s.win_streak},
                         {"last", s.last}};
    }
    json blocked = blocked_to_json(st.blocked);
    json last = nullptr;
    if (st.has_last) {
        last = {{"ts", st.last.ts},       {"kind", st.last.kind},
                {"context", st.last.context}, {"score", st.last.score},
                {"ok", st.last.ok},       {"detail", st.last.detail},
                {"explored", st.last.explored}, {"probe", st.last.probe}};
    }
    return json{{"hit_rate", st.hit_rate},      {"recent_hit_rate", st.recent_hit_rate},
                {"recent_rows", st.recent_rows}, {"win_streak", st.win_streak},
                {"wins", st.wins},              {"tries", st.tries},
                {"per_kind", per_kind},         {"contexts", contexts},
                {"blocked", blocked},           {"blocked_count", st.blocked_count},
                {"last_history", last},         {"last_observe", last_observe_to_json(st.last_observe)},
                {"cycles", st.cycles},          {"idle_cycles", st.idle_cycles}}
        .dump(2);
}

std::string agent_report_json(const AgentCycleReport& rep) {
    json candidates = json::array();
    for (const AgentCandidate& c : rep.candidates) candidates.push_back(candidate_to_json(c));
    json chosen = nullptr;
    if (rep.has_chosen) chosen = candidate_to_json(rep.chosen);
    json result = {{"ok", rep.result.ok},
                   {"changed", rep.result.changed},
                   {"detail", rep.result.detail}};
    return json{{"observation", observation_to_json(rep.observation)},
                {"candidates", candidates},
                {"chosen", chosen},
                {"result", result},
                {"memory", memory_summary_json(rep.memory)},
                {"report_line", rep.report_line},
                {"skipped_blocked", rep.skipped_blocked},
                {"explored", rep.explored},
                {"retried_after_cooldown", rep.retried_after_cooldown}}
        .dump(2);
}

std::string agent_observation_json(const AgentObservation& observation) {
    return observation_to_json(observation).dump(2);
}

std::string config_defaults_json() {
    return Config{}.to_json();
}

}  // namespace wraith
