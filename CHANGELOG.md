# Changelog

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
