# Changelog

## 1.52.0

- Repo agent round 7: two new checks, one new action, new-target exploration
  bonus and one-pass memory observation.
  - OBSERVE runs 28 checks now. New checks: `gitattributes_rules`
    (`.gitattributes` keeps LF text files and CRLF Visual Studio project
    files) and `research_coverage` (every version heading in CHANGELOG.md
    has a matching docs/research/<version>.md file). `.gitattributes` is
    read once, and the memory file is read and parsed once for both memory
    checks.
  - New action: `sync_gitattributes` appends missing line-ending rules to
    `.gitattributes` or creates the file when it is missing. It is
    idempotent and has a dry-run mode.
  - Better learning: an untried target of a kind that already has tries
    gets a 0.05 exploration bonus, so the agent keeps trying new targets of
    a kind it knows. Untried kinds keep the 0.5 prior, and tried targets keep
    the existing blend of context, kind and recency rates.
  - The README learning line now names the new-target exploration bonus.
- README: Repo agent section updated with the new checks, action, exploration
  bonus and one-pass memory reads. `docs/research/1.52.0.md` added.
- Selftest: 2364 checks, 0 failures.

## 1.51.0

- Repo agent round 6: three new checks, one new action, kind failure-streak
  penalty, recent rates in status and shared observation reads.
  - OBSERVE runs 26 checks now. New checks: `license_match` (LICENSE is MIT
    and README says MIT), `security_doc` (SECURITY.md covers reporting,
    supported versions and the threat model) and `gitignore_rules`
    (`.gitignore` lists build output and local config rules). The README
    Repo agent section is computed once for all agent checks, SECURITY.md is
    read once for the English and security checks, and the LICENSE and
    `.gitignore` files are read once for their checks.
  - New action: `sync_gitignore` appends missing build rules to `.gitignore`
    or creates the file when it is missing. It is idempotent and has a
    dry-run mode.
  - Better learning: each consecutive failure of an action kind lowers the
    effective rate of all its targets by 0.02, up to two failures (0.04
    max), on top of the 0.04 target failure-streak penalty. A success
    resets the kind penalty.
  - Better status: status shows the recent rate for every kind and target
    next to its all-time rate, in text and JSON.
- README: Repo agent section updated with the new checks, action, kind
  penalty and status fields. `docs/research/1.51.0.md` added.
- Selftest: 2351 checks, 0 failures.

## 1.50.0

- Repo agent round 5: four new checks, one new action, failure-streak
  penalty, win streaks and faster observation.
  - OBSERVE runs 23 checks now. New checks: `offsets_fresh` (offsets.json
    generated time is at most 7 days old), `workflow_pins` (every workflow
    pins actions to 40 character commit SHAs, keeps read-only permissions
    and avoids `pull_request_target`), `readme_links` (every relative link
    and image in README.md points at a real file) and
    `readme_agent_learning` (the README Repo agent section states the exact
    learning line built from the constants). Every workflow file is read
    once and shared by `release_workflow`, `workflow_pins` and the CI
    signal.
  - New action: `sync_readme_agent_learning` replaces the stale learning
    line in the README Repo agent section, or adds the line at the end of
    the section. `refresh_offsets` now comes from the `offsets_fresh`
    check.
  - Better learning: each consecutive failure of a target lowers its
    effective rate by 0.04, up to two failures. Memory tracks `win_streak`
    for every kind and target (saved, loaded, rebuilt from history and
    validated by memory health). A hot target (2 wins in a row) or a hot
    kind (3 wins in a row) gets the fast 15 minute cooldown, and ties in
    `decide` prefer the kind with fewer tries.
  - Better status: status shows the recent hit rate over the last 20
    history rows and the current win streak, in text and JSON, plus the
    per-kind and per-target win streak.
- README: Repo agent section updated with the new checks, action, learning
  line and status fields. `docs/research/1.50.0.md` added.
- Selftest: 2336 checks, 0 failures.

## 1.49.0

- Repo agent round 4: three new checks, one new action, time-decayed
  learning and history-based memory repair.
  - OBSERVE runs 19 checks now. New checks: `layout_files` (every path in the
    README Layout block exists and every file in src/, tests/ and tools/ is
    listed), `memory_history_match` (stats, contexts, streaks and blocks
    match the history rows when the history is complete) and
    `readme_agent_check_names` (the README Repo agent section lists every
    check name). The English check now scans bytes once for accents and uses
    a string view word lookup, and both memory checks share one loaded copy.
  - New action: `sync_readme_agent_check_names` appends missing check names
    to the `Checks:` line in the README Repo agent section (or adds the
    line). `repair_memory` now rebuilds stats, contexts, streaks and blocked
    entries from a complete history, so the agent can heal drift by itself.
  - Better learning: the recency-weighted rate now also fades with row age
    (24 hour half-life), so old wins and losses pull less than fresh ones.
    The first cooldown for a new block is context-aware: 60 minutes for a
    weak target (2 or more losses and a rate of 0.4 or less), 15 minutes for
    a strong target or a reliable kind, else 30 minutes.
  - Sharper rules: the memory repair candidate combines the memory health
    and history match checks, and `decide` scores with the observation time.
  - Fix: `run_cycle` reloads the memory file after an action, so the learn
    step no longer overwrites the repaired memory that `repair_memory` just
    saved with the stale copy loaded at the start of the cycle.
- README: Repo agent section updated with the new checks, action and
  learning rules. `docs/research/1.49.0.md` added.
- Selftest: 2303 checks, 0 failures.

## 1.48.0

- Repo agent round 3: new README truth checks, sharper memory health and
  better learning.
  - OBSERVE runs 16 checks now. New checks: `readme_agent_checks` (the README
    Repo agent section states the real number of checks) and
    `readme_agent_kinds` (the README Repo agent section lists every action
    kind). `memory_health` also checks history rows (known kind, context and
    ISO time), the last observation (valid time, ok <= total, duration) and
    the cycle counters. Observation reads README, CHANGELOG and every
    research doc once and shares them across the docs checks, and saves its
    duration in memory.
  - New actions: `sync_readme_agent_checks` updates the check count in the
    README Repo agent section, and `sync_readme_agent_kinds` adds missing
    action kinds to the `Action kinds:` line (or adds the line).
    `repair_memory` now also drops bad history rows and clamps the last
    observation and cycle counters.
  - Better learning: context rates are weighted by confidence
    (`tries / (tries + 2)`), so one lucky result on a target does not
    outweigh the kind. A reliable kind (at least 3 tries and a rate of 0.6 or
    more) blocks with a 15 minute cooldown instead of 30. Memory tracks
    `cycles` and `idle_cycles`, and status shows them plus the last
    observation time in milliseconds.
- README: Repo agent section updated with the new checks, actions and
  learning rules. `docs/research/1.48.0.md` added.
- Selftest: 2275 checks, 0 failures.

## 1.47.0

- Repo agent round 2: sharper checks, three new actions and better learning.
  - OBSERVE runs 14 checks now. New checks: `research_docs` (every
    `docs/research/<version>.md` has the right heading and enough text),
    `changelog_order` (versions go down and every section has a clean
    selftest line), `readme_agent_flags` (the README Repo agent section lists
    every `--agent-*` flag from `src/main.cpp`), `readme_agent_example` (the
    README example agent line has the report format and the current selftest
    count) and `memory_health` (the memory file is valid JSON with consistent
    counts, known action kinds and valid cooldown times). Observation is
    faster: it reads only the first 16 KB of the vendored JSON header for the
    version and scans docs with a plain word pass, and it reports `observe_ms`.
  - New actions: `sync_readme_agent_flags` adds the missing flag line to the
    README Repo agent section, `sync_readme_agent_example` updates the
    selftest count in the README example line, and `repair_memory` cleans an
    inconsistent `agent-memory.json` (recounts tries, drops unknown kinds and
    duplicate or half blocks, adds missing cooldowns, trims history to 200).
  - Better learning: per-target stats (`contexts`) blend with the kind rate
    and a recency-weighted rate (decay 0.8 over the newest 20 results) that
    reacts faster to recent wins and losses. A failure streak is stored per
    kind and per target and resets on a success; another action's success
    does not reset it. A blocked action waits 30 minutes before one retry
    probe and each failed probe doubles the wait up to 24 hours. When the top
    ranked action is blocked, the cycle explores the next ranked action and
    records it. Status shows per-kind confidence (`tries / (tries + 2)`),
    streaks, per-target stats, cooldowns and the last observation. Even when
    there is nothing to do, the cycle saves the last observation in memory.
- README: the Repo agent section lists all CLI flags and the new checks and
  actions. `docs/research/1.47.0.md` added.
- Selftest: 2248 checks, 0 failures.

## 1.46.0

- New repo agent (`src/agent.hpp` and `src/agent.cpp`): a small rule-based
  loop that observes the repo, decides with rules, applies one safe fix and
  learns from the result. No LLM, no network, no game process.
  - OBSERVE checks version consistency, CHANGELOG and README selftest
    counts, `docs/research/<version>.md`, the README default config block
    against the real `Config` defaults, README preview flags against
    `tests/preview.cpp`, `offsets.json` with the real loader and date,
    simple English in docs, and the release workflow assets. It also reads
    the saved selftest result, workflow files and dependency signals.
  - DECIDE ranks fix actions by rule priority and the learned success rate
    of each action kind (`base * (0.25 + 0.75 * rate)`), with a Laplace
    prior of 0.5.
  - ACT applies one idempotent fix: sync the version header, update README
    version mentions, sync the README selftest count, rewrite the README
    default config block from `Config` defaults, or refresh `offsets.json`
    with `tools/update_offsets.py` (hidden process). Dry-run computes the
    change without writing.
  - LEARN saves every decision and outcome in `agent-memory.json`: stats
    per kind, blocked actions after two failures for the same target,
    cleared by a success, and the last 200 history rows. Saved atomically.
  - CLI flags: `--agent-run`, `--agent-status`, `--agent-json`,
    `--agent-dry-run`, `--agent-reset`, plus `--agent-root` and
    `--agent-memory` for tests and custom paths.
  - Panel line in Advanced mode: a glass pill under the header shows the
    last action kind, hit rate and blocked count, e.g.
    `agent: sync_readme_config · hit rate 67% (4/6) · 1 blocked`. The
    overlay runs a cycle on startup from a repo checkout and every 6 hours.
  - Preview flag `--agent`.
- Selftest: 2192 checks, 0 failures.

## 1.45.0

- New hostage rescue zone markers with the `rescue_zones` flag (default
  true, Advanced only).
  - Each rescue zone shows a green flag badge with the `RESCUE` label and
    the distance in the world.
  - The radar and full-map radar draw a green `R` badge for each zone. A
    far zone clamps to the rim at lower alpha.
  - The reader takes up to four zones from
    `C_CSPlayerResource.m_hostageRescueX/Y/Z` (int32[4]); empty slots are
    skipped.
- Hostage markers show the carrier name (`by <name>` or `by you`) under the
  label while the hostage is grabbed or carried, in the carrier's team
  color (`C_Hostage.m_hHostageGrabber`).
- The rescued flag (`C_Hostage.m_isRescued`) forces the rescued state even
  when `m_nHostageState` is missing or stale.
- New optional offsets: `C_CSPlayerResource.m_hostageRescueX`,
  `m_hostageRescueY`, `m_hostageRescueZ`, `C_Hostage.m_isRescued` and
  `C_Hostage.m_hHostageGrabber`. A stale `offsets.json` without them still
  loads and hides the rescue zones or the carrier name.
- Preview flag `--rescue-zones`.
- Selftest: 2073 checks, 0 failures.

## 1.44.0

- New grenade and fire thrower name with the `nade_thrower` flag (default
  true, Advanced only).
  - Each grenade and fire marker shows `by <name>` or `by you` under the
    label, in the thrower's team color.
  - Off-screen arrows add the thrower name, e.g. `HE 1.8s · s1mple`.
  - The radar and full-map radar draw a small team-colored ring around the
    grenade or fire dot.
- New optional offset: `C_BaseEntity.m_hOwnerEntity`. A stale `offsets.json`
  without it still loads and hides the thrower name.
- Preview flag `--nade-thrower`.
- Selftest: 2037 checks, 0 failures.

## 1.43.0

- DUCK, BUYING, ZONE A and ZONE B chips.
- Hostage markers, the `HOSTAGES N` status part and the warmup countdown.
- UI/UX pass and a smaller Simple mode.
- New optional offsets: `m_fFlags`, `m_bIsBuyMenuOpen`, `m_nWhichBombZone`,
  `m_iHostagesRemaining`, `m_bMapHasRescueZone`, `m_fWarmupPeriodEnd` and
  `m_nHostageState`.
- Selftest: 2012 checks, 0 failures.
