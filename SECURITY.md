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
- Auto-update is the only network use: it asks the GitHub Releases API for the
  latest release and downloads release assets from GitHub only (https, host
  allowlist, no telemetry). Set `"auto_update": false` in `config.json` to
  turn it off.
- `config.json` and `offsets.json` are local files next to the exe.

## Known gaps

- The overlay window is visible to desktop window enumeration and any process
  with UI access; the handle to `cs2.exe` is visible to kernel components.
- Unsigned exe: SmartScreen and reputation systems may warn or block it.
- Updates are checked with GitHub's published SHA-256 asset digest and the
  `SHA256SUMS.txt` release asset, and the new exe must report the release
  version. A missing or mismatched check fails closed and keeps the old exe. The
  old exe is backed up in `update/backup/` and restored if the new exe fails
  its version check.
- No code signing: if the GitHub account or a release is compromised, a
  malicious update passes the hash and version checks.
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
