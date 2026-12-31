#pragma once

// 1.46.0: repo agent. A small rule-based loop with a memory file:
// OBSERVE the repo, DECIDE with rules, ACT with safe fixes, LEARN from the
// result. No LLM, no network, no game process. Shared interface with the
// other ezurinho repos: observe, decide, act, learn, run_cycle, status.
// 1.47.0: context-aware and recency-weighted rates, failure streaks that
// reset on success, cooldown before retrying a blocked action, exploration
// of the next ranked action, per-kind confidence in status, memory health
// check and repair, and README truth checks for the agent flags and example.
// 1.48.0: confidence-weighted context rates, adaptive cooldown for reliable
// kinds, cycle and idle counters, observation time saved in memory, history
// and last-observe validation in memory health, README checks for the agent
// check count and action kinds, and single-read observation of every doc.
// 1.49.0: time-decayed recency in scoring, context-aware initial cooldown,
// history-to-stats consistency check and repair, README check list sync and
// layout file check.
// 1.50.0: failure-streak penalty in scoring, win streaks with hot-streak
// cooldowns, recent hit rate in status, offsets freshness, workflow pin and
// README link checks, and README learning line sync.
// 1.51.0: kind failure-streak penalty, recent per-kind/context rates in
// status, license, security doc and gitignore checks, and .gitignore sync.
// 1.52.0: gitattributes rules check and sync, research coverage check,
// new-target exploration bonus, and one-pass memory observation.

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace wraith {

struct AgentCheck {
    std::string name;
    bool ok = false;
    std::string detail;
};

struct AgentTests {
    int total = 0;
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    std::string command;
};

struct AgentCi {
    std::string state = "unknown";
    std::vector<std::string> workflows;
    std::string detail;
};

struct AgentDeps {
    int missing = 0;
    int outdated = 0;
    int pinned = 0;
    std::string detail;
};

struct AgentObservation {
    std::string version;
    AgentTests tests;
    std::vector<AgentCheck> checks;
    AgentCi ci;
    std::vector<std::string> errors;
    AgentDeps deps;
    std::string timestamp;

    // Parsed repo facts the decision rules use.
    std::string version_cmake;
    std::string version_header;
    std::string version_changelog;
    std::string version_readme;
    int changelog_selftest = 0;
    int changelog_failures = 0;
    int readme_selftest = 0;
    std::string offsets_generated_utc;
    double observe_ms = 0.0;
};

struct AgentCandidate {
    std::string id;
    std::string kind;
    std::string context;
    std::string title;
    std::string reason;
    double base = 0.0;
    double score = 0.0;
    std::string expected;
};

struct AgentStats {
    int wins = 0;
    int losses = 0;
    int tries = 0;
    std::string last;
    int streak = 0;      // consecutive failures; reset on a success
    int win_streak = 0;  // consecutive successes; reset on a failure
};

struct AgentBlocked {
    std::string kind;
    std::string context;
    int failures = 0;
    std::string since;
    int cooldown_min = 0;         // wait before the next probe
    std::string cooldown_until;   // ISO 8601 UTC
};

struct AgentHistoryEntry {
    std::string ts;
    std::string kind;
    std::string context;
    double score = 0.0;
    bool ok = false;
    std::string detail;
    bool explored = false;  // picked a lower-ranked action because the top one was blocked
    bool probe = false;     // retried after a cooldown
};

struct AgentLastObserve {
    std::string ts;
    int checks_ok = 0;
    int checks_total = 0;
    double observe_ms = 0.0;
};

struct AgentMemory {
    int version = 1;
    std::map<std::string, AgentStats> stats;
    std::map<std::string, AgentStats> contexts;  // key: kind + "|" + context
    std::vector<AgentBlocked> blocked;
    std::vector<AgentHistoryEntry> history;
    AgentLastObserve last_observe;
    int cycles = 0;       // every real (non dry-run) cycle, act or idle
    int idle_cycles = 0;  // cycles where nothing needed a fix
};

struct AgentActionResult {
    bool ok = false;
    bool changed = false;
    std::string detail;
};

struct AgentOptions {
    std::filesystem::path root;
    std::filesystem::path memory_path;  // empty -> root / "agent-memory.json"
    bool dry_run = false;
    bool allow_commands = true;
    std::string now;  // optional fixed ISO 8601 UTC time for tests
};

struct AgentCycleReport {
    AgentObservation observation;
    std::vector<AgentCandidate> candidates;
    bool has_chosen = false;
    AgentCandidate chosen;
    AgentActionResult result;
    AgentMemory memory;
    std::string report_line;
    std::filesystem::path memory_path;
    int skipped_blocked = 0;
    bool explored = false;
    bool retried_after_cooldown = false;
};

struct AgentStatus {
    double hit_rate = 0.0;
    double recent_hit_rate = 0.0;  // hit rate over the newest history rows
    int recent_rows = 0;
    int win_streak = 0;            // current run of wins in the history
    int wins = 0;
    int tries = 0;
    int blocked_count = 0;
    std::map<std::string, AgentStats> per_kind;
    std::map<std::string, AgentStats> contexts;
    std::map<std::string, double> per_kind_recent;
    std::map<std::string, double> context_recent;
    std::vector<AgentBlocked> blocked;
    bool has_last = false;
    AgentHistoryEntry last;
    AgentLastObserve last_observe;
    int cycles = 0;
    int idle_cycles = 0;
};

// Blocked actions wait this many minutes before one retry probe. Each failed
// probe doubles the wait up to the max. A kind or target with a strong record
// starts with the faster wait; a weak target starts with the slow wait.
inline constexpr int kAgentBlockCooldownMinutes = 30;
inline constexpr int kAgentFastCooldownMinutes = 15;
inline constexpr int kAgentSlowCooldownMinutes = 60;
inline constexpr int kAgentMaxCooldownMinutes = 1440;
inline constexpr int kAgentFastCooldownMinTries = 3;
inline constexpr double kAgentFastCooldownMinRate = 0.6;
inline constexpr int kAgentHotWinStreak = 2;
inline constexpr int kAgentHotKindWinStreak = 3;

// Recent outcomes fade with age: a row kAgentRecencyHalfLifeHours old counts
// half as much as a fresh row.
inline constexpr double kAgentRecencyHalfLifeHours = 24.0;
inline constexpr double kAgentRecencyDecay = 0.8;
inline constexpr int kAgentRecencyWindow = 20;
// Each consecutive failure of a target lowers its effective rate by this
// much, up to two failures. A failing kind also lowers the rate of its
// targets by a smaller amount.
inline constexpr double kAgentFailureStreakPenalty = 0.04;
inline constexpr int kAgentFailurePenaltyMax = 2;
inline constexpr double kAgentKindFailureStreakPenalty = 0.02;
inline constexpr int kAgentKindFailurePenaltyMax = 2;
// A target with no tries gets this bonus so the agent keeps trying new
// targets of a kind it already knows.
inline constexpr double kAgentExploreBonus = 0.05;

// Walks up from `start` to the folder with CMakeLists.txt and src/update.hpp.
// Falls back to `start` when no repo root is found.
std::filesystem::path find_repo_root(const std::filesystem::path& start);
bool is_repo_root(const std::filesystem::path& dir);

std::string agent_utc_now();

// OBSERVE: real, cheap repo checks (no build, no game process). memory_path
// defaults to root / "agent-memory.json" for the memory health check.
AgentObservation observe(const std::filesystem::path& root = std::filesystem::current_path(),
                         const std::string& now = "",
                         const std::filesystem::path& memory_path = std::filesystem::path());

// DECIDE: ranked actions. rate(kind) comes from the memory (Laplace prior 0.5).
double agent_rate(const AgentMemory& memory, const std::string& kind);
double agent_context_rate(const AgentMemory& memory, const std::string& kind,
                          const std::string& context);
double agent_recent_rate(const AgentMemory& memory, const std::string& kind,
                         const std::string& context);
double agent_recent_rate(const AgentMemory& memory, const std::string& kind,
                         const std::string& context, const std::string& now);
double agent_effective_rate(const AgentMemory& memory, const std::string& kind,
                            const std::string& context);
double agent_effective_rate(const AgentMemory& memory, const std::string& kind,
                            const std::string& context, const std::string& now);
double agent_confidence(const AgentStats& stats);
double agent_hit_rate(const AgentMemory& memory);
int agent_total_wins(const AgentMemory& memory);
int agent_total_tries(const AgentMemory& memory);
std::string agent_context_key(const std::string& kind, const std::string& context);
std::vector<std::string> agent_known_kinds();
bool agent_is_known_kind(const std::string& kind);
std::vector<std::string> agent_check_names();
// One-line summary of the learning constants, also written into the README.
std::string agent_learning_line();
// First cooldown for a new block: 15 minutes when the target or the kind is
// on a hot win streak (2 or 3 wins in a row); 60 minutes when the target has
// a weak record (2 or more losses and a rate of 0.4 or less); 15 minutes when
// the target or the kind has a strong record (rate 0.6 or more); else 30.
int agent_initial_cooldown(const AgentMemory& memory, const std::string& kind,
                           const std::string& context);
int agent_initial_cooldown(const AgentMemory& memory, const std::string& kind);
std::vector<AgentCandidate> decide(const AgentObservation& observation,
                                   const AgentMemory& memory = AgentMemory{});
// With an empty `now`, any block with 2 failures counts as blocked. With
// `now`, a block whose cooldown has passed is open for one retry probe.
bool agent_is_blocked(const AgentMemory& memory, const std::string& kind,
                      const std::string& context, const std::string& now = "");
bool agent_has_block(const AgentMemory& memory, const std::string& kind,
                     const std::string& context);

// ACT: one safe, idempotent fix. dry_run computes the change without writing.
AgentActionResult act(const AgentCandidate& candidate, const AgentOptions& options = AgentOptions{});

// LEARN: update the memory and save it atomically.
AgentMemory learn(const AgentCandidate& candidate, const AgentActionResult& result,
                  const std::filesystem::path& memory_path = "agent-memory.json",
                  const std::string& now = "");
void apply_learning(AgentMemory& memory, const AgentCandidate& candidate,
                    const AgentActionResult& result, const std::string& now,
                    bool explored = false, bool probe = false);

bool load_agent_memory(const std::filesystem::path& file, AgentMemory& out, std::string& err);
bool save_agent_memory(const std::filesystem::path& file, const AgentMemory& memory,
                       std::string& err);
bool reset_agent_memory(const std::filesystem::path& memory_path,
                        std::filesystem::path& archived, std::string& err);

// One full cycle: observe -> decide -> skip blocked -> act best -> learn.
AgentCycleReport run_cycle(const AgentOptions& options = AgentOptions{});
AgentStatus status(const std::filesystem::path& memory_path = "agent-memory.json");

// Text and JSON output shared by the CLI, the overlay pill and the tests.
std::string agent_report_line(const std::string& title, const AgentMemory& memory);
std::string agent_panel_line(const AgentMemory& memory);
std::wstring agent_panel_line_w(const AgentMemory& memory);
std::string agent_status_text(const AgentStatus& status);
std::string agent_status_json(const AgentStatus& status);
std::string agent_report_json(const AgentCycleReport& report);
std::string agent_observation_json(const AgentObservation& observation);

// README default config block comes from Config defaults.
std::string config_defaults_json();

}  // namespace wraith
