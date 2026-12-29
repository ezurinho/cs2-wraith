#pragma once

// 1.46.0: repo agent. A small rule-based loop with a memory file:
// OBSERVE the repo, DECIDE with rules, ACT with safe fixes, LEARN from the
// result. No LLM, no network, no game process. Shared interface with the
// other ezurinho repos: observe, decide, act, learn, run_cycle, status.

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
};

struct AgentBlocked {
    std::string kind;
    std::string context;
    int failures = 0;
    std::string since;
};

struct AgentHistoryEntry {
    std::string ts;
    std::string kind;
    std::string context;
    double score = 0.0;
    bool ok = false;
    std::string detail;
};

struct AgentMemory {
    int version = 1;
    std::map<std::string, AgentStats> stats;
    std::vector<AgentBlocked> blocked;
    std::vector<AgentHistoryEntry> history;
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
};

struct AgentStatus {
    double hit_rate = 0.0;
    int wins = 0;
    int tries = 0;
    int blocked_count = 0;
    std::map<std::string, AgentStats> per_kind;
    std::vector<AgentBlocked> blocked;
    bool has_last = false;
    AgentHistoryEntry last;
};

// Walks up from `start` to the folder with CMakeLists.txt and src/update.hpp.
// Falls back to `start` when no repo root is found.
std::filesystem::path find_repo_root(const std::filesystem::path& start);
bool is_repo_root(const std::filesystem::path& dir);

std::string agent_utc_now();

// OBSERVE: real, cheap repo checks (no build, no game process).
AgentObservation observe(const std::filesystem::path& root = std::filesystem::current_path(),
                         const std::string& now = "");

// DECIDE: ranked actions. rate(kind) comes from the memory (Laplace prior 0.5).
double agent_rate(const AgentMemory& memory, const std::string& kind);
double agent_hit_rate(const AgentMemory& memory);
int agent_total_wins(const AgentMemory& memory);
int agent_total_tries(const AgentMemory& memory);
std::vector<AgentCandidate> decide(const AgentObservation& observation,
                                   const AgentMemory& memory = AgentMemory{});
bool agent_is_blocked(const AgentMemory& memory, const std::string& kind,
                      const std::string& context);

// ACT: one safe, idempotent fix. dry_run computes the change without writing.
AgentActionResult act(const AgentCandidate& candidate, const AgentOptions& options = AgentOptions{});

// LEARN: update the memory and save it atomically.
AgentMemory learn(const AgentCandidate& candidate, const AgentActionResult& result,
                  const std::filesystem::path& memory_path = "agent-memory.json",
                  const std::string& now = "");
void apply_learning(AgentMemory& memory, const AgentCandidate& candidate,
                    const AgentActionResult& result, const std::string& now);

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
