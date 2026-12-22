# Security

## Reporting

Report issues privately through a GitHub security advisory on this repository.
Do not open a public issue for a memory-safety bug, a crash on malformed
`offsets.json`/`config.json`, or anything that could be turned into code
execution.

## Supported versions

Only the latest commit on `main` is supported.

## Threat model

cs2-wraith is a local, read-only external overlay for Counter-Strike 2:

- Opens `cs2.exe` with `PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE`.
  No write access, no allocation in the target, no thread injection, no hooks.
- Reads `client.dll` offsets from `offsets.json` (generated from a2x/cs2-dumper)
  and walks entity/controller/weapon/bone pointers with bounded reads.
- Renders into its own layered window with GDI+; it does not touch the game's
  swapchain or input.
- Makes no network connections and collects no telemetry. `config.json` and
  `offsets.json` are local files next to the exe.

## Known gaps

- The overlay window is visible to desktop window enumeration and any process
  with UI access; the handle to `cs2.exe` is visible to kernel components.
- Unsigned exe: SmartScreen and reputation systems may warn or block it.
- Offsets are tied to the current game build; stale offsets must fail closed,
  but a wrong offset that still points into readable memory can still render
  garbage.
- `offsets.json` and `config.json` are parsed as untrusted input (size and
  type checks, fail-closed); a malformed file refuses to load instead of
  starting with zeroed values.

## Out of scope

- Account bans or game ToS enforcement.
- Anti-cheat evasion against kernel-mode solutions; this project does not
  include a driver, a spoofer, or a cleaner.
