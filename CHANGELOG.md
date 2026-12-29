# Changelog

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
