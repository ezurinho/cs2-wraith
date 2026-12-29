# Changelog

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
