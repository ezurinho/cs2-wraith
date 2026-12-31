# cs2-wraith

External read-only ESP overlay for Counter-Strike 2. One process, one thread that
only reads memory, one layered overlay window that draws. No DLL injection, no
code caves, no thread creation in the game, no writes to game memory.

> Read [Detection](#detection) before you use it on an account you care about.
> No cheat stays undetected forever. This one leaves a small footprint and
> fails safe when the game updates.

[![Download cs2-wraith.exe](https://img.shields.io/badge/Download-latest-4aa8ff?style=for-the-badge&logo=github)](https://github.com/ezurinho/cs2-wraith/releases/latest)

![cs2-wraith overlay preview](docs/preview.png)

Preview rendered by `cs2-wraith-preview` from a mock scene; no game process involved.

## Features

- Enemy (and optional team) boxes: corner brackets or a full rounded box, dark outline for bright maps, soft inner fill and a glow when the player is spotted
- Skeleton from the real 24-bone array with joint dots and a head ring
- Health bar with color fade, damage trail, HP number badge, low HP pulse and a light sweep on high HP; optional armor bar with a shield icon and a helmet icon when the player has a helmet; optional ammo bar under the box that shows clip / max clip and turns red at 20% or less (config: `ammo_bar`, Advanced)
- Name, weapon icon + weapon + clip, distance, money and ping on dark glass pills that fit the text. The small weapon icon shows the weapon group: rifle, sniper, SMG, shotgun, machine gun, pistol, knife, C4, taser or grenade (config: `weapon_icons`). Grenades, knives and the C4 have no magazine, so they show no clip number. Optional movement speed in u/s joins the pill when `player_speed` is on (default false, Advanced). Optional match K/D/A joins the pill when `player_stats` is on (default false, Advanced). The clan tag from `m_sSanitizedClanTag` shows as a muted `[TAG] ` prefix before the name when the player has one. A bot (controller `m_steamID` is 0) shows a muted blue `BOT ` prefix instead.
- Reserve ammo: with `reserve_ammo` on (default false, Advanced) the clip number in the info pill shows clip / reserve ammo, e.g. `30/90`. It reads `C_BasePlayerWeapon::m_pReserveAmmo`; a stale dump or a weapon with no reserve ammo keeps the plain clip number.
- Equipment icons: with `equipment` on (default false, Advanced) a small row of icon badges under the box shows what the player carries: HE, flash, smoke, molotov or incendiary, decoy, defuse kit and C4. It reads the player's weapon inventory (`m_hMyWeapons`); a stale dump hides the row. The C4 chip and the radar orange ring now also show when the C4 is in the inventory, not only when it is the active weapon.
- Player stats: with `player_stats` on (default false, Advanced) the info pill shows the player's match K/D/A, e.g. `K 12 D 8 A 3`. It reads the controller's action tracking and match stats; a stale dump or a bad pointer hides the segment.
- Player table: with `player_table` on (default false, Advanced) a compact glass card at the top left lists every player in the match, grouped by team (`T` then `CT`) with alive counts. Each row shows the name, K/D/A, MVP, money, health / armor and weapon; the local player row is highlighted. Rows sort by kills, then deaths, then name. The enemy economy pill and the spectator card move down when the table is on. With `table_stats` on (default false, Advanced) the table adds four columns: `ADR` (match damage divided by rounds played, e.g. `113`), `HS%` (headshot kills divided by kills, e.g. `60%`), `UTIL` (match utility damage, e.g. `320`) and `FLASH` (enemies flashed, e.g. `4`); the card grows from 416 to 580 px wide. With `table_rank` on (default false, Advanced) the table adds a `RANK` column after `MVP`: Premier shows the CS Rating in amber (e.g. `18500`), Competitive shows the rank number in cyan (e.g. `12`), and anything else shows `-` in gray; the card grows by 50 px (630 px wide with stats). The MVP column reads `CCSPlayerController::m_iMVPs` and shows `-` when the game gives no value. The rank column reads `CCSPlayerController::m_iCompetitiveRanking` and `m_iCompetitiveRankType` (11 Premier, 12 Competitive); the utility columns read `CSPerRoundStats_t::m_iUtilityDamage` and `m_iEnemiesFlashed` from the match stats. Names come from `CCSPlayerController::m_sSanitizedPlayerName`, a `CUtlString` (an 8-byte pointer to the text: the reader reads the pointer first, then the string, and falls back to `m_iszPlayerName`). The clan tag from `m_sSanitizedClanTag` shows as a muted `[TAG] ` prefix before the name, cut to 8 characters and hidden when it does not fit the name column. A bot row (controller `m_steamID` is 0) shows a small muted blue `BOT` badge at the right edge of the name column and the name shrinks to fit.
- Grenade landing prediction: with `nade_predict` on (default false, Advanced) every grenade in the air shows a dotted arc from the grenade to the predicted landing point, a pulsing landing ring, the seconds until it lands (`LANDS 1.2s`) and the area it will cover (smoke 144 units, molotov 150, HE 350). It uses the grenade velocity (`C_BaseEntity::m_vecAbsVelocity`), gravity 800 and the local floor; there is no wall bounce. The radar shows a small hollow dot at the landing point.
- Last seen marker: with `last_seen` on (default false, Advanced) an enemy hidden by `spotted_only` or `legit_mode` keeps a fading dashed box at the last spot the game marked as spotted, with the name and seconds ago (`s1mple · 2.1s`). It stays for 5 seconds and fades out in the last 1.5 seconds.
- Round end banner: with `round_end` on (default false, Advanced) a big glass banner at the top middle shows `ROUND N`, the winner (`T WIN`, `CT WIN` or `DRAW`), why (`BOMB EXPLODED`, `BOMB DEFUSED`, `T ELIMINATED`, `CT ELIMINATED`, `TIME RAN OUT`, `T SURRENDERED`, `CT SURRENDERED`, `HOSTAGES RESCUED`, `HOSTAGE REACHED`, `ROUND DRAW` or `ROUND OVER`) and the match score (`T 2 - 4 CT`, orange T, blue CT). When a player gets the round MVP, the banner adds a line like `MVP s1mple · MOST KILLS` (amber `MVP`, white name, muted reason: `MOST KILLS`, `BOMB DEFUSED` or `BOMB PLANTED`); it reads `CCSPlayerController::m_eMvpReason` and watches `m_iMVPs` go up. It stays 5 seconds and hides when the next freeze time starts.
- Round history strip: with `round_history` on (default false, Advanced) a thin glass strip under the round HUD shows the last 10 rounds as small pills: orange `T` for a T win, blue `CT` for a CT win, gray `-` for a draw or an unknown code. The newest round has a brighter pill. After 12 rounds the strip adds the first half score (`H1 7-5`) and after 24 rounds it adds the second half score (`H1 7-5 · H2 6-6`), counted from the same round results. Hostage rescue (code 2) counts as a CT round win and time running out with hostages alive (code 7) counts as a T round win. The bomb card moves down when the strip is on.
- Enemy utility pill: with `team_utility` on (default false, Advanced) a small glass pill under the header counts the grenades held by the enemies still alive: HE, flash, smoke, molotov and decoy, each with its icon and count, e.g. `ENEMY UTIL [HE] x2 [flash] x3`. Dead enemies and teammates are skipped. With no enemy utility the pill shows `NONE`; with no enemy alive the pill hides. It sits under the economy pill when both are on.
- Round damage: with `round_damage` on (default false, Advanced) a small glass pill at the bottom center (above the movement HUD when it is on) shows your damage, kills and headshot kills this round, e.g. `ROUND DMG 145 · 2K · 1 HS`. It hides during freeze time and warmup. With `round_end` on, the round end banner also shows `YOU 145 DMG · 2K · 1 HS` and grows to fit the line.
- Kill feed: with `kill_feed` on (default false, Advanced) a glass card at the top right (under the radar when it is on) lists the kills of the round, newest first, up to 5 rows: killer, streak badge (`x2` when the same killer has two or more kills in the feed), weapon icon and name, victim, `HS` tag and time ago (`12s`, `1m`). The killer and victim colors follow the teams; you show as amber `YOU`; an unknown killer shows `?` in gray. It reads `C_CSPlayerPawn::m_nLastKillerIndex` on the dead pawn and matches it to the killer's controller or pawn; the feed clears when a new round starts. Your own death is read from your pawn too, so the feed shows who killed you and the event log shows `YOU DIED HS AWP · 24m · 41hp` with the weapon, the distance to the killer and the killer's health.
- FPS in the header: with `show_fps` on (default false, Advanced) the header status adds the overlay FPS, e.g. `in match · 5 targets · 60 fps`. It uses the smoothed overlay frame time; Simple mode hides it.
- Optional spotted color (yellow when the game's own spotted flag is set), blended smoothly
- Status chips as pills with small icons: FLASH / SCOPED / RESCOPE / DEFUSING / RELOAD / SILENT / C4 / PLANTING / HOSTAGE / KIT / AIMING / PIN / WALK / LOW / HURT / BOOST / SMOKE / REFIRE / AIR / DUCK / BUYING / ZONE A / ZONE B (config: `status_flags`). FLASH shows the blind time left (`FLASH 2.4s`) when the game gives it. RELOAD shows while the enemy's active weapon is reloading; SILENT replaces it during a silent reload. C4 shows when the player holds the bomb, PLANTING while the bomb is being armed (shows the seconds left, e.g. `PLANTING 1.2s`, with a progress ring around its icon), DEFUSING shows a progress ring around its clock icon while the bomb is being defused, KIT when the player carries a defuse kit, AIMING when an enemy's view points at you (config: `aim_warning`), PIN when a held grenade has the pin pulled, WALK when the enemy is shift-walking, LOW when the player has 25 health or less (red chip with a heart icon; dead players get no chip), SMOKE when an active smoke is on the enemy or between you and the enemy (cloud icon), REFIRE when an enemy just fired an AWP, SSG 08, Deagle, R8 or shotgun (bullet icon, shows the seconds until the gun can shoot again, e.g. `REFIRE 1.5s`), AIR when the player is off the ground (cyan chip with an up arrow), NO ARMOR when the player is alive with 0 armor (light blue chip with a shield and a slash icon), TAGGED when the player is slowed or tagged (`C_CSPlayerPawn::m_flVelocityModifier` below 0.9; amber chip with a weight icon), and HURT for 2 seconds after the player takes damage (`C_CSPlayerPawn::m_flTimeOfLastInjury`; red chip with a drop icon). RESCOPE shows when a scoped player will scope again after a shot (`C_CSPlayerPawn::m_bResumeZoom`; light cyan chip with a scope and return arrow icon). BOOST shows the health shot boost time left (`C_CSPlayerPawn::m_flHealthShotBoostExpirationTime`; green chip with a lightning bolt icon, e.g. `BOOST 3.2s`). HOSTAGE shows when the player is grabbing a hostage (`C_CSPlayerPawn::m_bIsGrabbingHostage`; amber chip with a person icon). BURNING shows when the player took fire damage in the last 0.75 seconds (`C_CSPlayerPawn::m_fMolotovDamageTime`; orange red chip with a flame icon). IMMUNE shows when the player has gun game spawn immunity (`C_CSPlayerPawn::m_bGunGameImmunity`; light blue chip with a shield and check icon). DOM shows when you dominate the player (`CCSPlayerController::m_nPlayerDominated`; amber chip with a star icon) and DOM'D shows when the player dominates you (`m_nPlayerDominatingMe`; red chip with a skull icon). DUCK shows when the player is crouched (`C_BaseEntity::m_fFlags` bit 2; blue gray chip with a down chevron icon). BUYING shows when the player has the buy menu open (`C_CSPlayerPawn::m_bIsBuyMenuOpen`; green chip with a cart icon). ZONE A shows in amber and ZONE B in cyan when the player is in a bomb zone (`C_CSPlayerPawn::m_nWhichBombZone`; map pin icon).
- Callout chip: a light blue map pin chip shows the player's map place in uppercase, e.g. `BOMBSITE A`, `MID` or `CT SPAWN`. Long names are cut to 13 letters plus an ellipsis (config: `callout`, default false, Advanced)
- Round HUD: a glass card at the top center shows `ROUND N`, the team score (`T 2 - 3 CT`), the round timer (`1:22`) and alive players per team (`T 1` / `CT 5`). During freeze time it shows `FREEZE 3.2s` in cyan; warmup shows `WARMUP` or `WARMUP m:ss` with the seconds left when the game gives the warmup end time (`C_CSGameRules::m_fWarmupPeriodEnd`). The timer turns amber at 10 seconds and red at 5. The bomb card moves down while the round card is on. It reads the game rules and team managers; a stale dump or bad pointer hides the card. A small pill under the card shows the match state: `OT 1` in cyan during overtime, `MATCH POINT` in pulsing amber when a team is one round from the win, `OT 1 · MATCH POINT` for both, `MATCH OVER · T WIN` / `MATCH OVER · CT WIN` / `MATCH OVER · DRAW` when the match ends, `PAUSED` in amber during a match pause or a technical pause, and `T TIMEOUT 0:45` / `CT TIMEOUT 0:45` with the time left during a team timeout, plus ` · 3 left` when the game gives the timeouts left (`m_nTerroristTimeOuts` / `m_nCTTimeOuts`), and `HOSTAGES N` in amber when the map has a rescue zone (`m_iHostagesRemaining` and `m_bMapHasRescueZone`). It reads `C_CSGameRules::m_nOvertimePlaying`, `m_gamePhase` (5 = game over), `m_bMatchWaitingForResume`, `m_bTechnicalTimeOut`, `m_bTerroristTimeOutActive`, `m_bCTTimeOutActive`, `m_flTerroristTimeOutRemaining` and `m_flCTTimeOutRemaining`; regulation is first to 13 and overtime 1 is first to 16, and a 15-15 overtime or 12-12 regulation ends as a draw. The round number stays on the round that just ended during the round end period. The round history strip and the bomb card move down while the pill shows (config: `round_hud`, default false, Advanced)
- Match summary card: with `match_summary` on (default false, Advanced) a glass card at the center of the screen shows the result when the match is over and replaces the round end banner: `MATCH OVER · T WIN` (or `CT WIN` / `DRAW`), the big score `T 13 - 11 CT`, the half scores `H1 7-5 · H2 6-6` (plus ` · OT 2-1` in overtime, from `C_CSTeam::m_scoreFirstHalf`, `m_scoreSecondHalf` and `m_scoreOvertime`), the top fragger line `TOP FRAGGER Vitaliy 24/15/4 · 121 ADR` and your line `YOU 18/12/5 · 113 ADR · 61% HS · 3 MVP`. When the game gives the predicted rating deltas (`CCSPlayerController::m_iCompetitiveRankingPredicted_Win`, `_Loss` and `_Tie`), the card adds a `RATING` line: `+24` in green for a win, `-18` in red for a loss, `0` in gray for a draw. When the game gives the account's ranked wins (`CCSPlayerController::m_iCompetitiveWins`), the `RATING` line adds `· 120 WINS` in muted gray (or a `WINS 120` line when there is no rating). When the game gives the match start time (`C_CSGameRules::m_flGameStartTime`), the card adds a `TIME` line with the match duration, e.g. `42:15`. When the local controller gives the domination masks (`m_nPlayerDominated` and `m_nPlayerDominatingMe`), the card adds a `DOMINATING 2 · DOMINATED 1` line (amber for players you dominate, red for players that dominate you; only the non-zero side shows). The card fades in and out like the other cards.
- Event log: a small glass card at the bottom right lists the last 6 seconds of round, bomb and death events, newest first, up to 5 rows: `ROUND 5`, `C4 PLANTED A`, `C4 DROPPED`, `C4 PICKED UP`, `C4 DEFUSED`, `C4 EXPLODED`, `YOU DIED` / `YOU DIED HS AWP` and `NAME DIED` / `NAME DIED HS` (with the weapon when the game gives it, e.g. `s1mple DIED HS AWP`). Your own death row adds the distance to the killer and the killer's health, e.g. `YOU DIED HS AWP · 24m · 41hp`. Each row has a color dot and the seconds ago; rows fade out in the last second. `C4 DROPPED` and `C4 PICKED UP` show when the bomb falls on the ground and when a player takes it again (reads `C_CSGameRules::m_bBombDropped`). Events clear when a new round starts or you leave the match. The log keeps tracking while the card is off, so turning it on shows recent events (config: `event_log`, default false, Advanced)
- Sound rings: a ring grows and fades at the enemy's feet when they make a sound, and a small ping ring shows on the radar dot. The color shows the sound: blue for a footstep, amber for scoping in, green for a normal reload and orange for gunfire. A silent reload makes no ring. Sound events are tracked for every enemy, so the radar ping also shows for off-screen enemies (config: `sound_esp`, Advanced)
- Heard list: a small glass card at the bottom left lists the enemies you just heard, newest first, up to 5 rows. Each row has a sound color dot, the name, the sound (`STEP`, `SCOPE`, `RELOAD` or `SHOT`), the distance and the time ago. Entries stay for 4 seconds and fade out in the last 0.5 seconds; a player who dies or leaves the snapshot leaves the list (config: `heard_list`, default false, Advanced)
- Sound arrows: edge arrows that point only at enemies you heard. They work even when normal off-screen arrows are off, and they bypass the spotted-only filter. The arrow uses the sound color (blue footstep, amber scope, green reload, orange shot) and fades with the sound pulse. When sound arrows are on, the normal off-screen arrows show only heard enemies (config: `sound_arrows`, default false, Advanced)
- Arrow info: edge arrow labels also show the enemy's health and weapon, e.g. `s1mple 41m 23hp AWP AIMING`. It works for normal off-screen arrows and sound arrows (config: `arrow_info`, default false, Advanced)
- Legit mode: enemies only show when the game marks them as spotted or they made a sound in the last pulse (footstep, scope, reload or gunfire). It hides boxes, edge arrows and radar dots for enemies you have no reason to know; teammates are not filtered. It uses the game spotted flag and recent sounds, not a map trace (config: `legit_mode`, default false; works in Simple and Advanced mode)
- Clutch ESP: with `clutch_esp` on (default false, Advanced) all enemies show while you are the last alive player on your team and at least one enemy is alive, even when `legit_mode` or `spotted_only` would hide them. It works on screen and on the radar.
- Head dot: a bright dot with a dark outline sits on the center of each player's head, between the two head bones (or the eye point when bones are missing). It works with or without the skeleton (config: `head_dot`, default false, Advanced)
- Velocity vectors: a short cyan arrow from each moving player shows the direction they run. The arrow is hidden below 30 u/s and gets longer with speed, up to a cap. It uses the same position window as player speed (config: `velocity_vectors`, default false, Advanced)
- Death markers: a small X marker stays at the spot where a player died for 10 seconds, with the name, `HS` for a headshot, the weapon when the game gives it and the distance; the radar shows a small X too (config: `death_markers`, Advanced)
- Ghost trail: a fading line with dots behind each player shows where they came from. It keeps the last 8 spots, one every 0.25 seconds (config: `trails`, default false, Advanced)
- Spotted-only filter: draw only enemies the game marks as spotted (box, chips, radar dot, sound ring and edge arrow) (config: `spotted_only`)
- Look direction lines: a short line with an arrowhead from each player's eyes shows where they look. It turns hot red when the enemy is aiming at you (config: `look_lines`)
- Firing glow at the box corner while the player's shots counter keeps rising (config: `firing_dot`)
- Planted C4 card: site, countdown and progress bar from the game's own fuse and defuse lengths. While defusing it shows `DEFUSE OK` when the defuse will finish before the bomb blows, `TOO LATE` when the bomb blows first (with the bomb fuse), the defuser name (`by <name>` or `by you`), and a `KIT` / `NO KIT` tag. A bomb that cannot be defused shows `NO DEFUSE`. The card pulses under 5 seconds and shows `DEFUSED` for a moment. It also shows the distance from you to the bomb, e.g. `20m`.
- Bomb marker in the world: icon, site and timer on the planted C4, an edge arrow when it is off screen with `C4` and the timer (e.g. `C4 12.4s`), and a marker on the dropped C4 with its distance (config: `bomb_marker`)
- Hostage markers: with `hostages` on (default true, Advanced) each hostage shows a marker with its state (`HOSTAGE`, `GRABBED`, `CARRIED`, `RESCUED` or `DEAD`), a color by state (amber, red orange, green or gray), the distance, a radar dot and a full-map dot. A grabbed or carried hostage also shows who holds it under the label (`by s1mple` or `by you`) in the carrier's team color (amber for you, blue for a teammate, red for an enemy). It reads `C_Hostage::m_nHostageState`, `C_Hostage::m_isRescued`, `C_Hostage::m_hHostageGrabber` and the `hostage_entity` designer name; the rescued flag wins over a stale state. The match status pill adds `HOSTAGES N` when the map has a rescue zone.
- Hostage rescue zones: with `rescue_zones` on (default true, Advanced) each rescue zone shows a green flag badge with the `RESCUE` label and the distance in the world, and a green `R` badge on the radar and the full-map radar (far zones clamp to the rim at lower alpha). It reads `C_CSPlayerResource::m_hostageRescueX`, `m_hostageRescueY` and `m_hostageRescueZ` (up to four zones, int world coordinates); a stale dump or an empty slot shows nothing.
- Grenade ESP: grenades in the air with a countdown, smoke timer and fire timer, each with a small icon and a label. A grenade or effect off screen gets an edge arrow with its color and timer, e.g. `HE 1.8s`, `SMOKE 4.0s` or `FIRE 5.0s` (config: `grenades`)
- Grenade thrower: with `nade_thrower` on (default true, Advanced) each grenade and fire marker shows who threw it under the label (`by s1mple` or `by you`) in the thrower's team color (amber for you, blue for a teammate, red for an enemy). Off-screen arrows add the thrower name (`HE 1.8s · s1mple`), and the radar draws a small team-colored ring around the grenade or fire dot. It reads `C_BaseEntity::m_hOwnerEntity` (the thrower's pawn); a stale dump or a missing owner hides the name.
- Grenade warning: when a damaging grenade is close to you and about to pop, its marker turns red with a pulsing ring on screen and on the radar. Ranges: HE 350 units, flash 600 units, molotov and fire 300 units. A burning fire warns while it burns and you stand near it. Smoke and decoy never warn (config: `nade_warning`, default true, Advanced)
- Area effects: a soft circle on the ground shows the smoke radius (144 units) and the fire shape. The fire circle uses the real radius (150 units for a molotov, 110 for an incendiary) and a soft dot marks each burning cell from the game's fire positions; cells that are out do not draw (config: `area_effects`, default true, Advanced)
- Off-screen arrows: enemies outside the view get an arrow at the screen edge with their name and distance; they fade in and out. When an enemy's crosshair is on you, the arrow pulses hot red and the label gets the `AIMING` tag (`s1mple 41m AIMING`). With `arrow_info` on, the label also shows health and weapon (`s1mple 41m 23hp AWP AIMING`). Grenades, effects and the planted C4 outside the view get an arrow too, with their color and timer; a dangerous close grenade pulses red. Arrow labels sit behind the arrow and stay inside the screen edge (config: `offscreen_arrows`)
- Radar: a round radar at the top right that turns with the local player (or stays north-up with `radar_rotate: false`). The player is at the center, with a north tick on the rim. It shows enemies, teammates (when `show_team` is on), the planted bomb (pulsing, colored by state), smokes, fires, grenades, dropped items and dropped weapons. A player holding the C4 gets an orange ring, a defusing player gets a red ring and an enemy that aims at you gets a pulsing amber ring. A short tick on each dot shows where the player looks (config: `radar_look`, default true), the player name can sit next to the dot (config: `radar_names`, default false), and the health number can sit next to the dot too (config: `radar_health`, default false; with names on it reads `Name 100`, with names off just `100`). The seconds left show under the smoke, fire and bomb icons, and move above the icon when they would overlap another label (config: `radar_timers`, default true). With the spotted-only filter on, an enemy that is no longer spotted leaves a fading hollow dot at the last spot they were seen for 5 seconds (config: `radar_last_seen`, default true). Labels show for dots with room inside the circle and skip a spot that would overlap another label, a dot or the bomb. Far points clamp to the rim and every marker stays inside the circle. With `radar_square` on (default false, Advanced) the frame is a rounded square: the rings, cross lines, clip and shadow follow the square, far points clamp to the square rim, names use the square range and the north tick sits on the square rim. With `radar_height` on (default false, Advanced) a dot gets a small up or down chevron when the player is 120 units (about 3 meters) above or below you, so multi-level maps read at a glance. With `radar_sites` on (default true, Advanced) the radar shows a small amber `A` and cyan `B` at the bombsite centers; far sites clamp to the rim at lower alpha. With `radar_fov` on (default false, Advanced) a soft view cone shows where you look on the radar: a 90-degree wedge from the center that turns with your yaw (or stays fixed with `radar_rotate: false`). With `radar_enemy_fov` on (default false, Advanced) each enemy dot gets a small 60-degree view cone that shows where that enemy looks. With `radar_map` on (default false, Advanced) the radar panel shows the whole map instead of the circle around you, using the world-space minimap bounds from `C_CSGameRules::m_vMinimapMins` and `m_vMinimapMaxs`: the map keeps its aspect ratio with a soft fill, a 4x4 grid and a border, north is up, and every player, the bomb, smokes, fires, dropped items, death markers, last seen spots, A/B sites, names, health, height marks, sound pings, look ticks and view cones are placed by world position. The local arrow sits at your world position and turns with your yaw. Points outside the bounds clamp to the map edge. Without the bounds the radar falls back to the normal circle. Range is `radar_range` (600..4000 units, default 1800) and size is `radar_size` (140..260 px, default 184) (config: `radar`)
- Focus target halo: a pulsing rounded halo around the enemy box nearest your crosshair (within 260 px). Teammates, hidden boxes and boxes outside the range are skipped (config: `focus_target`, default false, Advanced)
- Distance fade: far players fade down to 40% between half and full `max_distance` (config: `distance_fade`, default false, Advanced)
- Crosshair fade: a player whose box center is within 90 px of the screen center fades down to 22% alpha and comes back to 100% at the edge of that circle, so your aim spot stays clear (config: `crosshair_fade`, default false, Advanced)
- Far-distance dot: a player with a box shorter than 24 px draws as a small dot with a dark ring and the name pill above it, instead of the full box, skeleton, bars, info pill and chips (config: `far_dot`, default false, Advanced)
- Damage numbers: when an enemy loses health, a `-37` pops up above the name pill, floats up and fades out in 0.9 seconds. The color goes up with the hit: pale gold for 24 or less, orange at 25, orange red at 50 and red at 75 or more. A new hit replaces the number (config: `damage_numbers`, default false, Advanced)
- Projectile trails: every grenade in the air (HE, flashbang, molotov, decoy and a smoke grenade before it lands) leaves a short fading line with dots behind it (config: `projectile_trails`, default false, Advanced)
- Bullet tracers: when a player's shots counter rises, a glowing streak starts at their eyes and runs 900 game units along their aim direction, then fades out in 0.18 seconds. It uses the player color and the spotted blend; a new shot restarts it. Works for enemies and teammates; the player needs eye angles and a shots counter (config: `bullet_tracers`, default false, Advanced)
- Hitmarker: when an enemy loses health, a white X snaps in around your crosshair and fades out in 0.35 seconds. A hit that drops the enemy to 0 health shows a bigger red X. A new hit restarts it and a kill is not overwritten by a normal hit; teammates never show a hitmarker (config: `hitmarker`, default false, Advanced)
- Movement HUD: a small glass card at the bottom center shows your horizontal speed in big digits (`247 u/s`) and a 3-second speed graph. Speed comes from the local player's position changes over a short 0.10-second window, so 64 Hz game updates do not make it jump; a teleport counts as 0 and the graph fills at 20 samples per second. While you jump it also shows your take-off speed (`TAKEOFF 247`) and the air gain (`GAIN +16`, green for gain and red for loss); the row stays for 3 seconds after landing and the card grows to fit it (config: `movement_hud`, default false, Advanced)
- Player speed: the horizontal speed in u/s of each player goes into the info pill (`247 u/s`), worked out from their position changes the same way as the movement HUD (config: `player_speed`, default false, Advanced)
- Spectator list: a small card under the header shows the players watching you, with an eye icon and the count. Each name shows the camera mode too: `eye`, `chase`, `free` or `fixed` (config: `spectators`; mode text: `spectator_mode`, default true, Advanced)
- Enemy economy pill: a small pill under the header shows the enemy team's total money and how many enemies are alive, e.g. `ENEMY $10500 · 5 alive`. Dead enemies and teammates are skipped. The alive count is the whole enemy team, not only the players on screen. The pill also shows the likely next buy from the money per alive enemy: `FULL` (green, 4000 or more each), `FORCE` (amber, 2000 or more), `ECO` (orange, 1000 or more) or `SAVE` (light blue, less). With no enemies alive no buy call shows. The pill also shows the total gear value of the enemies still alive, e.g. `GEAR $15750` (sum of `C_CSPlayerPawn::m_unCurrentEquipmentValue`; hidden when the dump has no field). It also shows the total money the enemies still alive spent this round, e.g. `SPENT $17500` (sum of `CCSPlayerController_InGameMoneyServices::m_iCashSpentThisRound`; hidden when the dump has no field). The pill also shows the loss bonus the enemy team gets if they lose this round, e.g. `LOSS $2900` (1400 base plus 500 per loss counter step, capped at 3400; the counter starts at 1 each half). The spectator card moves down when both are on (config: `enemy_economy`, default false, Advanced)
- Dropped defuse kit marker: a `KIT` marker with distance on a dropped defuse kit (config: `kits`)
- Dropped weapon markers: a small weapon group icon, the weapon name and the distance on dropped guns and utility (AK-47, M4A4, M4A1-S, AWP, pistols, grenades and more) (config: `weapons`). With `dropped_ammo` on (default false, Advanced) dropped guns also show clip / reserve ammo, e.g. `AK-47 30/90` or `USP-S EMPTY`.
- Simple and Advanced modes: Simple keeps the core ESP clean: box, health, name, weapon, distance, the bomb card and a short header with only the toggle and mode keys. It hides the skeleton, status chips, bomb marker, hostage markers, rescue zones and the extra elements (money, ping, armor bar, ammo bar, snaplines, firing dot, arrows, grenades, nade thrower, nade warning, area effects, radar, kit markers, look lines, aim warning, spectators, dropped weapons, sound rings, death markers, ghost trails, focus target, distance fade, crosshair fade, far dot, damage numbers, projectile trails, enemy economy, bullet tracers, hitmarker, movement hud, player speed, radar height, head dot, velocity vectors, sound arrows, heard list, arrow info, round hud, radar sites, callout, radar fov, event log, reserve ammo, equipment, dropped ammo, radar enemy fov, clutch esp, player stats, player table, nade predict, last seen, round end, round history, table stats, team utility, round damage, kill feed, show fps, table rank, match summary, radar map). Advanced shows everything as configured. Legit mode and spotted-only are filters and work in both modes. The header has a `SIMPLE | ADVANCED` switch and the `F7` key cap; the choice is saved in `config.json` as `ui_mode`.
- Paused pill: when `F8` turns the overlay off in a match, a small pill at the top center says `paused` with the toggle key and `to resume`. It fades in and out.
- Follows the CS2 window: fullscreen, borderless, windowed and any monitor line up; per-monitor DPI aware (125%, 150%)
- Scales with the game view: 1080p is 1.0, 4K is 2.0, small windowed views stop at 0.8, so the UI stays the same size on every screen
- Live config reload: edit `config.json` while it runs; a bad file keeps the old config and shows the error in the header
- Header bar with brand mark, ON/OFF badge, Simple/Advanced switch, key caps for the active hotkeys and live status. Short messages show there too: `offsets reloaded` or `offsets reload failed: ...` after `F9`, `config reloaded` after a live edit, and `mode: simple` / `mode: advanced` after `F7`.
- Repo agent: a small rule-based agent runs 28 cheap repo checks (version files, README claims, config defaults, offsets and freshness, docs, workflows and pins, README links, license, security doc, gitignore rules, gitattributes rules, research docs, research coverage, changelog order, layout files, README agent flags, example, check count, action kinds, check names and learning line, memory health and history match), fixes one safe item per run and learns from the result with time-decayed rates, confidence-weighted target rates, target and kind failure-streak penalties, a new-target exploration bonus, win streaks and context-aware cooldowns. In Advanced mode a glass pill under the header shows the last action, hit rate and blocked count from `agent-memory.json` (see [Repo agent](#repo-agent))
- Auto-update: checks GitHub releases, verifies SHA-256, stages the new exe and offsets, installs on the next start or with `F10` (config: `auto_update`)
- Smooth fades, bar smoothing, chip slide and glow fade; `animations: false` jumps to the end value
- Per-frame snapshot read by a reader thread at `reader_hz`; UI thread redraws at up to `render_fps` (frames between redraws are merged into the latest one; fonts are built once and reused)
- Everything tunable in `config.json`, hotkeys: `F8` toggle, `F7` Simple/Advanced, `F9` reload offsets, `F10` install update (when ready), `END` exit (configurable; the header shows the active keys)

## Build

Requirements: Windows 10/11 x64, Visual Studio 2022/2026 with C++ desktop
workload, CMake 3.20+.

```powershell
python tools\test_update_offsets.py          # offline tests for the offsets generator
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
.\build\Release\cs2-wraith-tests.exe .        # selftest: offsets + config + math + ESP style
.\build\Release\cs2-wraith-preview.exe preview.png   # draw a fake scene to a PNG (no game)
.\build\Release\cs2-wraith.exe --version   # prints the app version
.\build\Release\cs2-wraith.exe --agent-run   # one repo agent cycle (see Repo agent)
.\build\Release\cs2-wraith.exe
```

The exe and `offsets.json` end up in `build\Release\`. `config.json` is created
next to the exe on first run. `cs2-wraith-preview` takes `--alt` (full boxes,
armor, money, ping, snaplines, team, Advanced mode), `--idle` (waiting header),
`--update` (update ready note), `--defused` (defused C4 card), `--late` (defuse
that will not finish in time), `--4k` (3840x2160 canvas at scale 2), `--paused`
(paused pill and OFF header), `--world` (grenades, smoke radius, fire shape and an off-screen
enemy arrow, Advanced mode), `--dropped` (dropped C4 marker), `--advanced`
(Advanced mode with the default scene), `--radar` (radar, helmet icon and
world entities on a scaled scene), `--radar-fixed` (same with north up),
`--radar-names` (radar with player names and look ticks), `--kit` (dropped
defuse kit marker), `--look` (look direction lines and the AIMING chip),
`--spectators` (spectator list card), `--weapons` (dropped weapon markers
with their group icons), `--ammo` (ammo bar with low and normal clips),
`--chips` (SILENT, RELOAD, LOW and PIN chips), `--flash` (FLASH timer chip),
`--walk` (WALK chip), `--sound` (blue footstep, amber scope and green reload rings with radar pings), `--death`
(death markers on screen and radar), `--spotted` (spotted-only filter),
`--areas` (smoke radius and fire shape on the ground), `--radar-health`
(radar with names and health numbers), `--trails` (ghost trails behind
players), `--nade-warning` (red warning on close grenades, screen and
radar), `--last-seen` (spotted-only filter with last seen dots on the
radar), `--radar-square` (square radar frame), `--focus` (focus target
halo), `--smoke` (smoke between you and an enemy with the SMOKE chip),
`--refire` (AWP re-fire timer chip), `--distance-fade` (far players fade
out), `--crosshair-fade` (a player near the crosshair fades out),
`--far-dot` (a far player draws as a dot and the name), `--damage-numbers`
(floating damage numbers for two hit sizes), `--speed` (movement HUD with a
3 s speed graph and speed in the info pills), `--hitmarker` (crosshair
hitmarker after a hit), `--radar-height` (up and down chevrons on the radar
for players above or below you), `--head-dot` (head dots with the skeleton
off), `--velocity` (movement heading arrows for moving players),
`--sound-arrows` (blue footstep, amber scope, green reload and orange shot
arrows for off-screen enemies you heard, with a silent enemy that gets no
arrow), `--heard-list` (bottom-left heard list card with four sound kinds),
`--arrow-info` (off-screen arrow labels with health and weapon),
`--legit` (legit mode: only a spotted enemy and a heard enemy show),
`--projectile-trails`
(fading trails behind grenades in the air), `--economy` (enemy money,
alive count, gear value and buy call pill), `--bomb-arrow` (planted bomb edge arrow
with the timer), `--bullet-tracers` (fading tracer streaks from three
shooters), `--round-hud` (round HUD card with score, timer and alive
counts), `--round-freeze` (round HUD during freeze time), `--radar-sites`
(radar with A and B site letters), `--callout` (callout chips for five
players), `--air` (AIR chips on two players), `--plant-timer` (PLANTING
chip with seconds left and a progress ring), `--radar-fov` (radar with the
local view cone), `--event-log` (event log card with five events),
`--reserve-ammo` (clip / reserve ammo in the info pills), `--equipment`
(equipment icon row under the boxes), `--dropped-ammo` (dropped weapon
markers with clip / reserve ammo), `--death-weapon` (death markers and
event log rows with the weapon), `--radar-enemy-fov` (enemy view cones
on the radar), `--radar-map` (full-map radar with names, sites and the local
view cone), `--state-chips` (RESCOPE, BOOST 3.2s and HOSTAGE chips), `--burning`
(BURNING chip on s1mple), `--immune` (IMMUNE chip on device), `--bot-tag`
(BOT tag in the name pills and the player table), `--domination` (DOM and
DOM'D chips), `--duck` (DUCK chip on two players), `--buying` (BUYING chip on two
players), `--zone` (ZONE A and ZONE B chips), `--hostages` (hostage markers,
HOSTAGES status pill and full-map radar), `--warmup` (round HUD with the
WARMUP 0:42 countdown), `--nade-thrower` (grenade and fire markers with
thrower names, team colors, an off-screen arrow and radar rings),
`--rescue-zones` (hostage rescue zones on screen and on the full-map radar,
plus a carried hostage with its carrier name),
`--jump` (movement HUD with take-off speed and air gain),
`--clutch` (clutch ESP with legit mode and spotted-only on), `--stats`
(match K/D/A in the info pills), `--table` (player table card with both teams),
`--nade-predict` (dotted landing arc, landing ring and effect radius for an HE
and a smoke grenade), `--radar-nade-predict` (radar with the landing dots) and
`--last-seen-screen` (dashed last seen boxes for two hidden enemies),
`--round-end` (round end banner with the round HUD at 0:00), `--round-history`
(round HUD with the last 10 rounds strip), `--round-history-halves` (round
history strip with the H1 and H2 half scores), `--table-stats` (player table
with the ADR, HS%, UTIL, FLASH and MVP columns), `--table-rank` (player table
with the RANK column), `--table-clan` (player table with clan tag prefixes),
`--match-summary` (match summary card at match over), `--team-utility` (enemy utility pill with
all five kinds), `--team-utility-none` (enemy utility pill with `NONE`),
`--round-damage` (round damage pill at the bottom center), `--round-damage-speed`
(round damage pill above the movement HUD), `--round-end-damage` (round end
banner with the score and damage lines), `--utility-stack` (economy pill and
utility pill stacked), `--kill-feed` (kill feed card with four kills, a streak,
a headshot, YOU and an unknown killer), `--kill-feed-radar` (radar with the kill
feed card under it), `--you-died` (your own death: kill feed row and event
log `YOU DIED HS AWP · 24m · 41hp`), `--match-point` (round HUD with the amber MATCH
POINT pill), `--overtime` (round HUD with the cyan OT 1 and MATCH POINT
pill), `--round-end-mvp` (round end banner with the score, damage and MVP
lines), `--bomb-events` (event log with C4 DROPPED, C4 PICKED UP and C4
PLANTED A rows), `--radar-aim` (radar with an amber aim ring around an
enemy dot), `--match-over` (round HUD with the MATCH OVER · T WIN pill),
`--match-paused` (round HUD with the PAUSED pill), `--timeout` (round HUD
with the T TIMEOUT 0:45 · 3 left pill), `--hurt` (HURT chip on s1mple), `--tagged`
(TAGGED chip on NiKo), `--fps` (header with `60 fps`)
and `--agent` (repo agent pill under the header with the last action, hit rate and blocked
count) and `--no-bg` (transparent PNG). `--world` shows off-screen
grenade arrows and an aiming arrow; `--radar` shows the rim arrowhead on a
far enemy. `--spectators` shows the camera mode next to each name.

## Repo agent

cs2-wraith has its own small repo agent. No LLM, not a chat bot: a loop of
rules and a memory file that learns from results.

- OBSERVE: runs 28 cheap repo checks (version files, README claims, config
  defaults, offsets and offsets freshness, docs, workflows and workflow pins,
  README links, license match, security doc, gitignore rules, gitattributes
  rules, English check, research docs, research coverage, changelog order,
  layout files, README agent flags, README agent example, README agent check
  count, README action kinds, README check names, README learning line,
  memory health and memory history match). It reads README, CHANGELOG,
  SECURITY.md, .gitignore, .gitattributes and every research doc once per
  cycle, computes the README Repo agent section once for all agent checks,
  reads every workflow file once for the release workflow, workflow pin and
  CI checks, reads only the first 16 KB of the vendored JSON header for the
  version, scans docs with a single byte pass for accents and a plain word
  pass, and parses the memory file once for both memory checks, so a cycle
  stays fast. No game process, no build.
- DECIDE: rules rank fix actions by priority and by the learned rate of each
  action kind and target (`base * (0.25 + 0.75 * rate)`). The rate blends the
  target rate, the kind rate and a recency-weighted rate that reacts faster to
  the newest results; each older row counts less by position and by age (24
  hour half-life), and the target weight grows with its confidence
  (`tries / (tries + 2)`), so one lucky result does not outweigh the kind.
  Each consecutive failure of a target lowers the rate by 0.04, up to two
  failures, each consecutive failure of a kind lowers it by 0.02 for every
  target, up to two failures, an untried target of a known kind gets a 0.05
  exploration bonus, and ties prefer the action kind with fewer tries.
- ACT: applies one safe, idempotent fix (version header, README version
  mentions, README selftest count, README config block, README agent flags,
  README agent check count, README action kinds, README check names, README
  agent learning line, README agent example line, memory repair, offsets
  refresh, .gitignore rules, .gitattributes rules). Memory repair also fixes
  negative win streaks and rebuilds stats, contexts and blocks from a
  complete history.
- LEARN: saves every result in `agent-memory.json` (wins, losses, streaks,
  win streaks, per-target stats, blocked actions, last 200 history rows, last
  observation with its duration, total cycles and idle cycles). Two failures
  in a row for the same action and target block it; a success resets the
  failure streak and clears the block. A blocked action waits 30 minutes (15
  for a hot target with 2 wins in a row, a hot kind with 3 wins in a row, a
  reliable kind or a strong target, 60 for a weak target with at least 2
  losses) before one retry probe, and each failed probe doubles the wait.
  When the top action is blocked, the agent explores the next ranked action.
  Each success raises the rate of that action kind and target, and a history
  check catches any drift between the saved stats and the history rows, so
  the agent picks better over time. Status shows the recent hit rate over the
  last 20 actions, the current win streak and the recent rate for every kind
  and target.

```powershell
.\build\Release\cs2-wraith.exe --agent-run                 # one cycle
.\build\Release\cs2-wraith.exe --agent-run --agent-dry-run # observe and decide only
.\build\Release\cs2-wraith.exe --agent-status              # memory summary
.\build\Release\cs2-wraith.exe --agent-run --agent-json    # JSON report
.\build\Release\cs2-wraith.exe --agent-status --agent-json # JSON status
.\build\Release\cs2-wraith.exe --agent-reset               # archive memory, start fresh
```

Memory: `agent-memory.json` in the repo root. The report line names the chosen
action, the hit rate and the blocked count:

```
agent: Sync README selftest count to 2364 · hit rate 67% (4/6) · 1 blocked
```

In Advanced mode the overlay shows the same line in a small glass pill under
the header when `agent-memory.json` is present: last action kind, hit rate
and blocked count, e.g. `agent: sync_readme_config · hit rate 67% (4/6) · 1 blocked`.
The preview flag `--agent` draws it too. The agent also runs a cycle when the
overlay starts from a repo checkout and every 6 hours after that.

Extra flags for custom paths: `--agent-memory <file>` (memory file) and `--agent-root <dir>` (repo folder).

Action kinds: `sync_version_header`, `sync_readme_version`, `sync_readme_selftest`, `sync_readme_config`, `refresh_offsets`, `sync_gitignore`, `sync_gitattributes`, `sync_readme_agent_flags`, `sync_readme_agent_checks`, `sync_readme_agent_kinds`, `sync_readme_agent_check_names`, `sync_readme_agent_example`, `repair_memory`, `sync_readme_agent_learning`.

Checks: `version_consistency`, `changelog_latest`, `readme_selftest`, `docs_research`, `config_defaults`, `readme_preview_flags`, `layout_files`, `readme_links`, `license_match`, `security_doc`, `gitignore_rules`, `gitattributes_rules`, `offsets_valid`, `offsets_fresh`, `english_docs`, `release_workflow`, `workflow_pins`, `research_docs`, `research_coverage`, `changelog_order`, `readme_agent_flags`, `readme_agent_example`, `memory_health`, `memory_history_match`, `readme_agent_kinds`, `readme_agent_check_names`, `readme_agent_learning`, `readme_agent_checks`.

Learning: Laplace rate, 0.8 decay over 20 rows, 24 h half-life, 0.04 target / 0.02 kind failure streak penalty, 0.05 new-target explore bonus, 15/30/60 min cooldown up to 1440 min, 2 failures block.

## Auto-update

The app updates itself. No manual download.

- On start (5 seconds in) and every 6 hours it asks GitHub for the latest
  release: `https://api.github.com/repos/ezurinho/cs2-wraith/releases/latest`.
- If the release is newer than the running version, it downloads
  `cs2-wraith.exe` and (when the release has it) `offsets.json`, plus
  `SHA256SUMS.txt`.
- Every file is checked before staging: exact size, SHA-256 against GitHub's
  asset digest (the checksum file itself too), the same hash in
  `SHA256SUMS.txt`, and the new exe must print the new version with
  `--version`.
- Only https URLs on the GitHub hosts are allowed. The app follows redirects
  itself (max 5) and checks every hop.
- If anything is wrong, there is no update: no digest, missing checksum file,
  hash or size mismatch, older version, wrong host, bad JSON or a failed
  version check. The old exe stays.
- Verified files wait in `update/` next to the exe. On the next start the app
  runs a hidden helper that waits for exit, backs up the old files to
  `update/backup/`, swaps the new files in and checks the new exe again. If
  the check fails it rolls back to the backup. One helper runs at a time.
- When an update is ready the header shows `update 1.52.0 ready` and the
  `F10 install` key cap. Press `F10` (config: `update_key`) to install and
  restart now. `update/update.log` keeps a short log.
- An update never touches `config.json`.
- Turn it off with `"auto_update": false` in `config.json`.

## Offsets

Nothing is hard-coded. `offsets.json` is generated from
[a2x/cs2-dumper](https://github.com/a2x/cs2-dumper) output:

```powershell
python tools\update_offsets.py
```

Then press `F9` in-game (no restart) or restart the exe. The generator keeps
only the fields cs2-wraith reads. A missing required field fails loudly and
writes nothing. A missing optional field is skipped with a warning, so a
stale dump still refreshes the rest and the feature turns off. If the game
updates and an offset is wrong, the reader stops drawing that entity instead
of reading garbage.

### When to regenerate

- After every CS2 game update (patch or hotfix).
- Whenever the overlay stops lining up with players or the bomb card looks
  wrong.
- After adding a new field to `src/offsets.cpp` and `tools/update_offsets.py`.

Steps:

1. Run `python tools\update_offsets.py`. It reads the live
   [a2x/cs2-dumper](https://github.com/a2x/cs2-dumper) output and writes
   `offsets.json`. `generated_utc` records the dump age.
2. Run `python tools\test_update_offsets.py` (offline; checks the generator
   lists match `src/offsets.cpp` and `offsets.json`).
3. Run `cs2-wraith-tests.exe offsets.json` (checks the values load and are in
   sane ranges).
4. Press `F9` in-game or restart the exe.

The 1.1.0 fields (`m_flFlashDuration`, `m_bIsScoped`, `m_iShotsFired`), the
1.4.0 fields (`m_bInReload`, `m_flDefuseLength`, `m_flTimerLength`,
`m_bBombDefused`), the 1.6.0 fields (`m_bPawnHasDefuser`, `m_bStartedArming`,
`m_bCannotBeDefused`), the 1.9.0 fields (`m_angEyeAngles`,
`m_bPawnHasHelmet`), the 1.10.0 fields (`m_pObserverServices`,
`m_hObserverTarget`), the 1.13.0 fields (`m_bIsInStealthReload`,
`m_bPinPulled`), the 1.14.0 fields (`m_flFlashBangTime`,
`m_flEmitSoundTime`, `m_bIsWalking`), the 1.15.0 fields
(`m_vRagdollServerOrigin`, `m_bKilledByHeadshot`, `m_flDeathTime`), the
1.16.0 field (`m_nInfernoType`), the 1.18.0 field (`m_iObserverMode`), the
1.28.0 fields (`dwGameRules`, `m_pGameRules`, `m_bFreezePeriod`,
`m_bWarmupPeriod`, `m_iFreezeTime`, `m_iRoundTime`, `m_fRoundStartTime`,
`m_totalRoundsPlayed`, `m_szLastPlaceName`, `m_bOnGroundLastTick`,
`m_fArmedTime`, `m_bombsiteCenterA`, `m_bombsiteCenterB`, `m_iScore` and
`m_iTeamNum`), the 1.29.0 field (`m_pReserveAmmo`), the 1.30.0 fields
(`m_hMyWeapons` and `m_szRagdollDamageWeaponName`), the 1.31.0 fields
(`m_pActionTrackingServices`, `m_matchStats`, `m_iKills`, `m_iDeaths` and
`m_iAssists`), the 1.33.0 field (`m_vecAbsVelocity`) and the 1.34.0 fields
(`m_iRoundWinStatus`, `m_eRoundWinReason`, `m_iRoundEndWinnerTeam`,
`m_eRoundEndReason`, `m_iMatchStats_RoundResults`, `m_iDamage` and
`m_iHeadShotKills`), the 1.35.0 fields (`m_flTotalRoundDamageDealt`,
`m_iNumRoundKills`, `m_iNumRoundKillsHeadshots`,
`m_iNumConsecutiveCTLoses` and `m_iNumConsecutiveTerroristLoses`) and the
1.36.0 fields (`m_nLastKillerIndex`, `m_unCurrentEquipmentValue` and
`m_iMVPs`), the 1.37.0 fields (`m_nOvertimePlaying`, `m_eMvpReason`,
`m_iCashSpentThisRound` and `m_bBombDropped`) and the 1.38.0 fields
(`m_gamePhase`, `m_bMatchWaitingForResume`, `m_bTechnicalTimeOut`,
`m_bTerroristTimeOutActive`, `m_bCTTimeOutActive`,
`m_flTerroristTimeOutRemaining`, `m_flCTTimeOutRemaining`,
`m_flTimeOfLastInjury` and `m_flVelocityModifier`), the 1.39.0 fields
(`m_iCompetitiveRanking`, `m_iCompetitiveRankType`, `m_iUtilityDamage` and
`m_iEnemiesFlashed`) and the 1.40.0 fields (`m_sSanitizedClanTag`,
`m_nTerroristTimeOuts`, `m_nCTTimeOuts`, `m_scoreFirstHalf`,
`m_scoreSecondHalf` and `m_scoreOvertime`) and the 1.41.0 fields
(`m_bResumeZoom`, `m_flHealthShotBoostExpirationTime`,
`m_bIsGrabbingHostage`, `m_vMinimapMins`, `m_vMinimapMaxs`,
`m_iCompetitiveRankingPredicted_Win`, `m_iCompetitiveRankingPredicted_Loss`
and `m_iCompetitiveRankingPredicted_Tie`) and the 1.42.0 fields
(`m_fMolotovDamageTime`, `m_bGunGameImmunity`, `m_steamID`,
`m_nPlayerDominated`, `m_nPlayerDominatingMe`, `m_flGameStartTime` and
`m_iCompetitiveWins`) and the 1.43.0 fields (`m_fFlags`, `m_bIsBuyMenuOpen`,
`m_nWhichBombZone`, `m_iHostagesRemaining`, `m_bMapHasRescueZone`,
`m_fWarmupPeriodEnd` and `m_nHostageState`) and the 1.44.0 field
(`m_hOwnerEntity`) and the 1.45.0 fields (`m_hostageRescueX`,
`m_hostageRescueY`, `m_hostageRescueZ`, `m_isRescued` and
`m_hHostageGrabber`) are optional on load: a stale
dump without them turns those features off instead of refusing to start. The generator follows the same
rule and prints a warning for each skipped optional field.

## Config

`config.json` next to the exe. A bad or unknown value rejects the whole file.
Ranges are checked on load.

```json
{
  "enabled": true,
  "show_enemies": true,
  "show_team": false,
  "box": false,
  "corner_box": true,
  "skeleton": true,
  "health_bar": true,
  "armor_bar": false,
  "ammo_bar": false,
  "name": true,
  "weapon": true,
  "weapon_icons": true,
  "distance": true,
  "money": false,
  "ping": false,
  "snapline": false,
  "spotted_color": true,
  "bomb": true,
  "bomb_marker": true,
  "grenades": true,
  "offscreen_arrows": true,
  "radar": true,
  "kits": true,
  "look_lines": true,
  "aim_warning": true,
  "spectators": true,
  "radar_rotate": true,
  "radar_names": false,
  "radar_look": true,
  "weapons": true,
  "sound_esp": true,
  "death_markers": true,
  "spotted_only": false,
  "area_effects": true,
  "radar_health": false,
  "trails": false,
  "nade_warning": true,
  "radar_timers": true,
  "radar_last_seen": true,
  "spectator_mode": true,
  "radar_square": false,
  "focus_target": false,
  "distance_fade": false,
  "crosshair_fade": false,
  "far_dot": false,
  "damage_numbers": false,
  "projectile_trails": false,
  "enemy_economy": false,
  "bullet_tracers": false,
  "movement_hud": false,
  "player_speed": false,
  "radar_height": false,
  "hitmarker": false,
  "head_dot": false,
  "velocity_vectors": false,
  "sound_arrows": false,
  "legit_mode": false,
  "heard_list": false,
  "arrow_info": false,
  "round_hud": false,
  "radar_sites": true,
  "callout": false,
  "radar_fov": false,
  "event_log": false,
  "reserve_ammo": false,
  "equipment": false,
  "dropped_ammo": false,
  "radar_enemy_fov": false,
  "radar_map": false,
  "clutch_esp": false,
  "player_stats": false,
  "player_table": false,
  "nade_predict": false,
  "last_seen": false,
  "round_end": false,
  "round_history": false,
  "table_stats": false,
  "team_utility": false,
  "round_damage": false,
  "kill_feed": false,
  "show_fps": false,
  "table_rank": false,
  "match_summary": false,
  "hostages": true,
  "nade_thrower": true,
  "rescue_zones": true,
  "status_flags": true,
  "firing_dot": true,
  "animations": true,
  "auto_update": true,
  "ui_mode": "simple",
  "max_distance": 3000.0,
  "radar_range": 1800.0,
  "radar_size": 184.0,
  "reader_hz": 120,
  "render_fps": 90,
  "toggle_key": "F8",
  "mode_key": "F7",
  "reload_key": "F9",
  "exit_key": "END",
  "update_key": "F10",
  "enemy_color": "#FF4A4A",
  "team_color": "#4AA8FF",
  "visible_color": "#FFD84A",
  "text_color": "#F2F2F2"
}
```

`ui_mode` is `"simple"` (default) or `"advanced"`. Simple keeps the core ESP clean: box, health, name, weapon, distance, the bomb card and a short header with only the toggle and mode keys. It hides the skeleton, status chips, bomb marker, hostage markers, rescue zones and the extra
elements (money, ping, armor bar, snaplines, firing dot, off-screen arrows,
grenades, nade thrower, nade warning, area effects, radar, kit markers, look lines, aim
warning, spectators, dropped weapons, ghost trails, focus target, distance
fade, crosshair fade, far dot, damage numbers, projectile trails, enemy economy, bullet tracers, hitmarker, movement hud, player speed, radar height, head dot, velocity vectors, sound arrows, heard list, arrow info, round hud, radar sites, callout, radar fov, event log, reserve ammo, equipment, dropped ammo, radar enemy fov, clutch esp, player stats, player table, round end, round history, table stats, team utility, round damage, kill feed, show fps, table rank, match summary, radar map); Advanced shows everything as configured. Legit mode and spotted-only are filters and work in both modes.
`mode_key` (default `F7`)
switches the mode and saves it to `config.json`; the header shows the current
mode. `bomb_marker`, `grenades`, `offscreen_arrows`, `radar`, `kits`,
`look_lines`, `aim_warning`, `spectators`, `radar_rotate`, `radar_look`,
`weapons`, `sound_esp`, `death_markers`, `area_effects`, `nade_warning`,
`radar_timers`, `radar_sites`, `hostages` and `rescue_zones` default to `true`
and are used in Advanced mode. `sound_esp` draws a ring at the feet and a
radar ping on each footstep. `death_markers` keeps a small X marker at the
spot where a player died for 10 seconds. `area_effects` draws the smoke
radius circle and the fire shape on the ground. `nade_warning` turns the
marker red with a pulsing ring when a damaging grenade is close to you and
about to pop. `radar_timers` shows the seconds left under the smoke, fire
and bomb icons on the radar, and moves a timer above its icon when it
would overlap another label. `radar_last_seen` (default `true`) keeps a
fading dot at the last spot a hidden enemy was seen when the spotted-only
filter is on. `spectator_mode` (default `true`) shows the camera mode next
to each spectator name. `radar_square` (default `false`, Advanced) draws
the radar as a rounded square instead of a circle. `radar_map` (default
`false`, Advanced) draws the whole map in the radar panel from the game
minimap bounds, north up, with every player and world marker. `hostages`
(default `true`, Advanced) shows hostage markers on screen, on the radar and
on the full map, and adds `HOSTAGES N` to the match status pill. A grabbed or
carried hostage also shows `by <name>` or `by you` under the label in the
carrier's team color, and the `m_isRescued` flag wins over a stale state.
`rescue_zones` (default `true`, Advanced) shows each hostage rescue zone as a
green flag badge with the `RESCUE` label and distance in the world, and a
green `R` badge on the radar and the full-map radar. `nade_thrower`
(default `true`, Advanced) shows who threw each grenade and fire: a `by <name>`
or `by you` pill under the marker in the thrower's team color, the thrower
name on off-screen arrows (`HE 1.8s · s1mple`), and a small team-colored ring
around the grenade or fire dot on the radar. `focus_target` (default
`false`, Advanced) draws a pulsing halo around the enemy box nearest your
crosshair. `distance_fade` (default `false`, Advanced) fades far players
down to 40% between half and full `max_distance`. `crosshair_fade` (default
`false`, Advanced) fades a player whose box center is within 90 px of the
screen center down to 22% alpha, then back to 100% at the edge of that
circle. `far_dot` (default `false`, Advanced) draws a player with a box
shorter than 24 px as a small dot and the name pill only. `damage_numbers`
(default `false`, Advanced) shows a floating `-37` when an enemy loses
health: it holds for a moment, then fades out over 0.9 seconds while it
floats up 16 px. The color goes up with the hit: pale gold for 24 or
less, orange at 25, orange red at 50 and red at 75 or more.
`projectile_trails` (default `false`, Advanced) draws a
short fading trail with dots behind every grenade in the air; one point
is saved every 0.06 seconds, up to 8 points, and the trail stays for half
a second after the grenade is gone. `enemy_economy` (default `false`,
Advanced) shows a small pill under the header with the enemy team's
total money and how many enemies are alive; dead enemies and teammates
are skipped, and the alive count is the whole enemy team. The pill also
shows the likely next buy from the money per alive enemy: `FULL`
(4000 or more each), `FORCE` (2000 or more), `ECO` (1000 or more) or
`SAVE` (less); it is a guide, not a promise. `bullet_tracers` (default
`false`, Advanced) draws a fading streak from a player's eyes along
their aim direction when their shots counter rises; the streak is 900
units long and fades out in 0.18 seconds. `movement_hud` (default
`false`, Advanced) shows your speed in big digits and a 3-second graph
at the bottom center; the graph fills at 20 samples per second and its
top follows the fastest speed in the window (350 u/s at least). While you
jump it also shows the take-off speed and the air gain or loss, and keeps
the row for 3 seconds after landing.
`player_speed` (default `false`, Advanced) adds each player's speed in
u/s to the info pill. Both use a 0.10-second position window and need
the local player position to be read; a teleport counts as 0.
`radar_height` (default `false`, Advanced) puts a small up or down
chevron next to a radar dot when that player is 3 meters or more above
or below you. `hitmarker` (default `false`, Advanced) shows a white X
around your crosshair when an enemy loses health, or a red X when the
hit kills; it fades out in 0.35 seconds and never shows for teammates.
`head_dot` (default `false`, Advanced) puts a bright dot on the center of
each player's head, between the two head bones or at the eye point when
bones are missing. `velocity_vectors` (default `false`, Advanced) draws a
short cyan arrow from each moving player along their movement direction;
it hides below 30 u/s and gets longer with speed. `sound_arrows` (default
`false`, Advanced) draws edge arrows only for enemies you heard, with the
sound color and pulse; it works without normal off-screen arrows and
bypasses the spotted-only filter. When it is on, normal off-screen arrows
show only heard enemies. `sound_esp` uses blue for footsteps, amber for
scopes, green for normal reloads and orange for gunfire, and its radar
ping works for off-screen enemies too. `heard_list` (default `false`,
Advanced) shows a bottom-left card with the enemies you heard in the last
4 seconds: sound color dot, name, kind, distance and time ago. `arrow_info`
(default `false`, Advanced) adds health and weapon to edge arrow labels.
`legit_mode` (default `false`, works in Simple and Advanced) shows an
enemy only when the game spotted them or they made a sound in the last
pulse; it hides boxes, edge arrows and radar dots for unknown enemies and
keeps teammates. `round_hud` (default `false`, Advanced) shows the
top-center round card with round number, team score, timer and alive
counts; the timer is amber at 10 seconds and red at 5, and freeze time
shows `FREEZE 3.2s`. `radar_sites` (default `true`, Advanced) shows the
amber `A` and cyan `B` bombsite letters on the radar. `callout` (default
`false`, Advanced) adds a map pin chip with the player's place name in
uppercase. `radar_fov` (default `false`, Advanced) draws a soft 90-degree
view cone on the radar from the center along your yaw. `event_log` (default
`false`, Advanced) shows the bottom-right card with the last 6 seconds of
round, bomb and death events, up to 5 rows. `reserve_ammo` (default `false`,
Advanced) shows clip / reserve ammo in the info pill, e.g. `30/90`.
`equipment` (default `false`, Advanced) shows the equipment icon row under
the box. `dropped_ammo` (default `false`, Advanced) shows clip / reserve
ammo on dropped weapon markers. `radar_enemy_fov` (default `false`,
Advanced) draws a small 60-degree view cone on each enemy radar dot.
`clutch_esp` (default `false`, Advanced) shows all enemies while you are
the last alive player on your team and at least one enemy is alive, even
with `legit_mode` or `spotted_only` on, on screen and on the radar.
`player_stats` (default `false`, Advanced) adds match K/D/A to the info
pill, e.g. `K 12 D 8 A 3`. `player_table` (default `false`, Advanced) shows
the compact player table card at the top left with team, name, K/D/A,
money, health / armor and weapon; the local row is highlighted and the
left cards move down to make room. `nade_predict` (default `false`,
Advanced) draws a dotted arc from each grenade in the air to its predicted
landing point, a pulsing landing ring, the seconds until it lands
(`LANDS 1.2s`) and the area it will cover (smoke 144 units, molotov 150,
HE 350); the radar shows a hollow dot at the landing point. `last_seen`
(default `false`, Advanced) keeps a fading dashed box at the last spotted
spot of an enemy hidden by `spotted_only` or `legit_mode`, with the name and
seconds ago (`s1mple · 2.1s`). `round_end` (default `false`, Advanced) shows
a big banner at the top middle when the round ends: the round number, the
winner (`T WIN`, `CT WIN` or `DRAW`) and the reason (`BOMB EXPLODED`,
`BOMB DEFUSED`, `T ELIMINATED`, `CT ELIMINATED`, `TIME RAN OUT`, `T
SURRENDERED`, `CT SURRENDERED`, `HOSTAGES RESCUED`, `HOSTAGE REACHED`,
`ROUND DRAW` or `ROUND OVER`), plus the match score (`T 2 - 4 CT`) and the round MVP line (`MVP s1mple · MOST KILLS`) when the
game gives them; it stays 5 seconds and hides when the next freeze time starts.
`round_history` (default `false`, Advanced) shows a thin
strip under the round HUD with the last 10 rounds as small pills: orange `T`
for a T win, blue `CT` for a CT win, gray `-` for a draw or an unknown code;
the newest round has a brighter pill, and the strip adds the half scores
(`H1 7-5`, then `H1 7-5 · H2 6-6`) after 12 and 24 rounds. `table_stats`
(default `false`, Advanced) adds `ADR`, `HS%`, `UTIL` and `FLASH` columns to
the player table. `table_rank` (default `false`, Advanced) adds the `RANK`
column (Premier rating in amber, Competitive rank in cyan, `-` when unknown).
`match_summary` (default `false`, Advanced) shows the match summary card at
match over instead of the round end banner.
The table always shows the `MVP` column from `CCSPlayerController::m_iMVPs`.
`team_utility` (default `false`, Advanced) shows the enemy utility pill
under the header: counts of HE, flash, smoke, molotov and decoy grenades
held by the enemies still alive, or `NONE` when they have none. It sits
under the economy pill when both are on. `round_damage` (default `false`,
Advanced) shows your damage, kills and headshot kills this round in a pill
at the bottom center (`ROUND DMG 145 · 2K · 1 HS`), above the movement HUD
when it is on, and adds a `YOU 145 DMG · 2K · 1 HS` line to the round end
banner. The enemy economy pill also shows the enemy gear value
(`GEAR $15750`), the enemy spent this round (`SPENT $17500`) and the enemy
loss bonus (`LOSS $2900`) when the game gives them. `kill_feed` (default `false`, Advanced) shows the kill feed card at
the top right: the kills of the round, newest first, with killer, streak,
weapon, victim, `HS` and time ago. `show_fps` (default `false`, Advanced)
adds the overlay FPS to the header status, e.g. `in match · 5 targets · 60 fps`.
The round HUD also shows the match state pill (overtime, match point, match
over, pause and timeouts), the radar draws an amber ring around an enemy that aims
at you, and the event log adds `C4 DROPPED` and `C4 PICKED UP` rows and the
killer distance and health on your own death row. The `TAGGED` and `HURT`
chips, the `AIR` chip and the `PLANTING` timer and ring are part of
`status_flags` and work in both modes.
`trails` (default `false`)
draws a ghost trail
behind each player. `spotted_only` (default
`false`) draws only enemies the
game marks as spotted; it works in Simple and Advanced mode. `radar_names`
(default `false`) shows player names next to the radar dots. `radar_health`
(default `false`) shows the health number next to the radar dots. `radar_range`
(600..4000, default 1800) is the radar world radius in game units;
`radar_size` (140..260, default 184) is the radar circle size in pixels.
`weapon_icons` (default `true`) shows the weapon group icon before the weapon
name in the info pill; it works in Simple and Advanced mode. `ammo_bar`
(default `false`, Advanced) draws a thin clip bar under the box: clip / max
clip, red at 20% or less, warm white otherwise. It uses a small table of
magazine sizes by item definition index, so knives, grenades and the C4 get
no bar.

`reader_hz` (30..1000) is the memory-read poll rate; `render_fps` (30..360)
caps how often the overlay redraws — frames read between redraws are merged
into the latest snapshot. `animations` (default `true`) turns on fades, bar
smoothing, the damage trail, the spotted color blend, chip slide and the firing
glow; `false` draws every frame at its end value. `auto_update` (default
`true`) turns the GitHub update check on; `update_key` (default `F10`) installs a
ready update and restarts.

Edit `config.json` while the app runs: it reloads in about a second. A bad
file is ignored and the header shows `config error: ...` until you fix it. Keys
you remove go back to their default. The `F8` on/off state stays as you left it
unless you change `enabled` in the file. `reader_hz`, `render_fps`, hotkeys and
`auto_update` apply live too.

### Window and monitors

The overlay finds the CS2 window and draws inside its client area. Fullscreen,
borderless and windowed all line up, on any monitor. If no game window is
found, it uses the primary monitor. The app is per-monitor DPI aware, so
scaled displays (125%, 150%) line up too. The UI also scales with the game
view height: 1080p is 1.0, 4K is 2.0, small windowed views stop at 0.8.

## How it reads the game

- `client.dll` base from a Toolhelp module walk, then pointer chains off
  `dwEntityList`, `dwLocalPlayerPawn`, `dwViewMatrix`, `dwGlobalVars`, `dwPlantedC4`
  and `dwGameRules`.
- Entity list: a chunk array at `entityList + 0x10` (8-byte chunk pointers,
  512 slots per chunk). Slot `idx` reads the chunk pointer at
  `entityList + 0x10 + 8 * (idx >> 9)`, then the entity pointer at
  `chunk + 0x70 * (idx & 0x1FF)`. Controllers are slots 1..64; each
  controller's `m_hPawn` handle resolves to a pawn through the same table.
- Player origin from `CGameSceneNode::m_vecAbsOrigin`; bones from
  `*(scene + m_modelState + 0x80)` (32-byte bone records).
- Weapon definition index from `C_EconEntity -> m_AttributeManager -> m_Item -> m_iItemDefinitionIndex`.
- World entities (grenades, fire, dropped C4, dropped defuse kit, dropped
  weapons): every 500 ms the reader walks the first 16 chunks (8192 slots),
  reads each entity's designer name through `m_pEntity -> m_designerName`, and
  keeps the addresses of `smokegrenade_projectile`, `flashbang_projectile`,
  `hegrenade_projectile`, `molotov_projectile`, `decoy_projectile`,
  `inferno`, `weapon_c4`, `item_defuser` and the dropped weapon names
  (`weapon_ak47`, `weapon_awp`, `weapon_m4a1_silencer`, ...). Each frame only
  those few entities are read: origin, detonate time, smoke tick, fire
  lifetime, fire tick, fire type, up to 16 burning cell positions from
  `C_Inferno::m_firePositions` and the burning flags from
  `C_Inferno::m_bFireIsBurning`.
- Grenade velocity: `C_BaseEntity::m_vecAbsVelocity` (a plain Vector) on each
  grenade in the air feeds the landing prediction; values above 4096 u/s are
  ignored.
- Eye angles for the radar and the look lines from
  `C_CSPlayerPawn::m_angEyeAngles` (pitch and yaw). Helmet flag from
  `CCSPlayerController::m_bPawnHasHelmet`.
- Spectator list: for each dead player, `C_BasePlayerPawn::m_pObserverServices`
  points to `CPlayer_ObserverServices`; `m_hObserverTarget` is resolved through
  the entity list and compared to the local pawn. `m_iObserverMode` gives the
  camera mode shown next to the name.
- Round HUD: `dwGameRules` points to the game rules proxy; `m_pGameRules`
  points to the rules object with freeze, warmup, round time, freeze time,
  round start and total rounds. Team scores come from `cs_team_manager`
  entities (`m_iScore`), bombsite centers from `cs_player_manager`
  (`m_bombsiteCenterA/B`), found by designer name every 2 seconds. The
  values are checked before use; a bad pointer or a stale dump hides the
  card.
- Round end and round history: `C_CSGameRules::m_iRoundWinStatus` (0 none,
  1 draw, 2 T, 3 CT), `m_eRoundWinReason` (1 bomb exploded, 7 bomb defused,
  8 T eliminated, 9 CT eliminated, 10 draw, 11 hostages rescued, 12 time ran
  out, 13 hostages not rescued, 14 terrorists not escaped, 17 T surrendered,
  18 CT surrendered, 20 hostage reached), `m_iRoundEndWinnerTeam` (2 or 3),
  `m_eRoundEndReason` and `m_iMatchStats_RoundResults` (30 ints: 1 CT
  elimination, 3 bomb defused, 4 time ran out for CT, 5 T elimination,
  6 bomb exploded). Values outside the known ranges are ignored.
- Enemy utility: the same weapon inventory bits as the equipment row
  (`m_hMyWeapons`), counted for the enemies still alive. No new offsets.
- Round damage: `CCSPlayerController_ActionTrackingServices` (the same
  pointer as match K/D/A) with `m_flTotalRoundDamageDealt` (0..9999),
  `m_iNumRoundKills` and `m_iNumRoundKillsHeadshots` (0..99) for the local
  player.
- Loss bonus: `C_CSGameRules::m_iNumConsecutiveCTLoses` and
  `m_iNumConsecutiveTerroristLoses` (0..20). The enemy team's counter gives
  the loss bonus: 1400 + 500 per step, capped at 4 steps (3400).
- Kill feed: `C_CSPlayerPawn::m_nLastKillerIndex` (a `CEntityIndex`) on the
  dead pawn. The reader resolves the entity at that index and matches it to
  the killer's controller or pawn address, then falls back to the controller
  entity index (slot + 1) and the raw slot. The killer name and team come from
  the controller and pawn; an unknown killer shows `?`. The local player's
  death info (origin, time, headshot, weapon and killer) is read from the
  local pawn the same way.
- Enemy gear: `C_CSPlayerPawn::m_unCurrentEquipmentValue` (0..20000) for each
  alive enemy, summed for the `GEAR` segment of the economy pill.
- MVPs: `CCSPlayerController::m_iMVPs` (0..999) for the local player and each
  player row in the table.
- Rank: `CCSPlayerController::m_iCompetitiveRanking` (0..100000) and
  `m_iCompetitiveRankType` (0..20; 11 Premier, 12 Competitive). Premier shows
  the rating, Competitive shows the rank number (1..18), anything else shows
  `-`.
- Match point and overtime: `C_CSGameRules::m_nOvertimePlaying` (0..20; 0 is
  regulation, 1 and up is overtime). Target wins = 13 + 3 * overtime. A team
  is on match point when it has target - 1 wins and the other team has less.
- Round MVP: `CCSPlayerController::m_eMvpReason` (1 most kills, 2 bomb
  defused, 3 bomb planted) and `m_iMVPs` (0..999). The animator watches
  `m_iMVPs` go up at round end and resets when the round changes.
- Enemy spent: `CCSPlayerController_InGameMoneyServices::m_iCashSpentThisRound`
  (0..100000) for each alive enemy, summed for the `SPENT` segment of the
  economy pill.
- C4 dropped: `C_CSGameRules::m_bBombDropped` (bool). False to true logs
  `C4 DROPPED`; true to false with no planted bomb logs `C4 PICKED UP`.
- Match over, pause and timeouts: `C_CSGameRules::m_gamePhase` (5 = game
  over), `m_bMatchWaitingForResume`, `m_bTechnicalTimeOut`,
  `m_bTerroristTimeOutActive`, `m_bCTTimeOutActive`,
  `m_flTerroristTimeOutRemaining` and `m_flCTTimeOutRemaining` (0..300 s).
  Match over also comes from the score: first to 13 + 3 * overtime, and a
  draw at target - 1 each in overtime.
- Hurt and tagged chips: `C_CSPlayerPawn::m_flTimeOfLastInjury` (HURT for
  2 seconds after the last damage) and `m_flVelocityModifier` (TAGGED below
  0.9).
- Rescope, boost and hostage chips: `C_CSPlayerPawn::m_bResumeZoom`
  (RESCOPE), `m_flHealthShotBoostExpirationTime` (BOOST with the seconds
  left, 0.05..20 s) and `m_bIsGrabbingHostage` (HOSTAGE).
- Full-map radar: `C_CSGameRules::m_vMinimapMins` and `m_vMinimapMaxs`
  (world-space corners of the minimap box). Bounds are checked: width and
  height 100..20000 units. North (+Y) is up.
- Predicted rating: `CCSPlayerController::m_iCompetitiveRankingPredicted_Win`,
  `_Loss` and `_Tie` (-500..500) for the local player. The card picks the
  value that matches the match result and the local team.
- Burning and immune chips: `C_CSPlayerPawn::m_fMolotovDamageTime` (BURNING
  when the last fire damage was 0..0.75 s ago) and `m_bGunGameImmunity`
  (IMMUNE).
- Bot tag: `CBasePlayerController::m_steamID` (uint64). A value of 0 means
  a bot; the name pill and the player table show `BOT`.
- Domination: `CCSPlayerController::m_nPlayerDominated` and
  `m_nPlayerDominatingMe` are 64-bit masks of player slots (bit N = slot N).
  The local controller's masks set the DOM and DOM'D chips and the summary
  counts.
- Match time and wins: `C_CSGameRules::m_flGameStartTime` (game time when
  the first live round started; the card shows `curtime - start` as
  `MM:SS`, 0..4 hours) and `CCSPlayerController::m_iCompetitiveWins`
  (0..100000).
- Duck, buying and zone chips: `C_BaseEntity::m_fFlags` (bit 2 =
  `FL_DUCKING`), `C_CSPlayerPawn::m_bIsBuyMenuOpen` and
  `C_CSPlayerPawn::m_nWhichBombZone` (1 = A, 2 = B).
- Hostages: `C_Hostage::m_nHostageState` (0 idle, 1 grabbed, 2 carried,
  3 rescued, 4 dead) on `hostage_entity` world entities, plus
  `C_CSGameRules::m_iHostagesRemaining` (0..12) and `m_bMapHasRescueZone`.
- Grenade and fire thrower: `C_BaseEntity::m_hOwnerEntity` on each grenade
  projectile and inferno is a handle to the thrower's pawn. The reader
  resolves it through the entity list and matches it to the local player or a
  player slot for the name and team. A missing or bad handle hides the name.
- Hostage rescue zones: `C_CSPlayerResource::m_hostageRescueX`,
  `m_hostageRescueY` and `m_hostageRescueZ` are `int32[4]` arrays on the
  player manager (`cs_player_manager`): the game fills them from each
  `func_hostage_rescue` world center, up to four zones, and leaves unused
  slots at 0. The reader converts each int triple to world units, skips
  empty slots, out-of-range values and duplicates, and stores up to four
  zones.
- Hostage carrier and rescued flag: `C_Hostage::m_isRescued` (bool) forces
  the rescued state; `C_Hostage::m_hHostageGrabber` is a handle to the
  carrier's pawn and uses the same resolver as the grenade thrower. A
  missing field hides the carrier name and keeps the state label.
- Warmup countdown: `C_CSGameRules::m_fWarmupPeriodEnd` (game time when
  warmup ends; 0..3600 s away shows `WARMUP m:ss`).
- Killer distance and health: the killer pawn's health (1..100) and origin;
  the distance in meters from the death spot to the killer.
- Round number: `m_totalRoundsPlayed` counts completed rounds, so the reader
  keeps the round that just ended during the round end period.
- FPS in the header: the overlay frame time, smoothed over recent frames.
- Radar aim ring: the same aim check as the AIMING chip. The ring has
  priority over the C4 ring and under the defuse ring.
- Callout, air and plant timer: `C_CSPlayerPawn::m_szLastPlaceName`,
  `C_CSPlayerPawn::m_bOnGroundLastTick` and `C_C4::m_fArmedTime`.
- Reserve ammo: `C_BasePlayerWeapon::m_pReserveAmmo` on the active weapon
  (an int pair; the first value is the reserve ammo). Values outside 0..999
  are ignored.
- Equipment: `CPlayer_WeaponServices::m_hMyWeapons` is a network vector
  (size at +0, handle array pointer at +8). Each handle resolves through the
  entity list to a weapon, and its item definition index sets the equipment
  icon bits. Up to 32 handles are read per player.
- Death weapon: `C_CSPlayerPawn::m_szRagdollDamageWeaponName` (64-byte
  string) is mapped to the same short weapon names as the dropped weapons.
  Both `weapon_awp` and `awp` forms are accepted.
- Match K/D/A: `CCSPlayerController::m_pActionTrackingServices` points to
  action tracking; `m_matchStats` is the match stats block with
  `m_iKills`, `m_iDeaths` and `m_iAssists`. Values outside 0..9999 are
  ignored. `m_iDamage` (0..999999) and `m_iHeadShotKills` (0..9999) feed the
  ADR and HS% columns when `table_stats` is on. `m_iUtilityDamage` (0..999999)
  and `m_iEnemiesFlashed` (0..99999) feed the UTIL and FLASH columns.
- Names and clan tags: `CCSPlayerController::m_sSanitizedPlayerName` and
  `m_sSanitizedClanTag` are `CUtlString` values: an 8-byte pointer to the
  text. The reader reads the pointer first, then the string (with smaller
  reads as fallback), and uses `m_iszPlayerName` (char array) when the
  pointer is null or the text is empty. Clan tags are cut to 8 characters.
- Timeouts left: `C_CSGameRules::m_nTerroristTimeOuts` and `m_nCTTimeOuts`
  (0..20). The value is the timeouts left after the current one.
- Half scores: `C_CSTeam::m_scoreFirstHalf`, `m_scoreSecondHalf` and
  `m_scoreOvertime` (0..30 each). The game values win over counting the
  round results when they are not zero.
- Player table: the local row reads the local controller and pawn for the
  name, health, armor, money, ping, K/D/A, damage, headshot kills and active
  weapon. The other rows use the same player snapshot as the ESP.

## Detection

Honest read, not marketing:

- **What it never does**, and why that matters: no `OpenProcess` with write
  access, no `WriteProcessMemory`, no `CreateRemoteThread`, no `SetWindowsHookEx`,
  no manual mapping, no driver. Those are the things anti-cheats and kernel
  drivers flag first.
- **What is still visible**: an extra top-level layered window in the desktop
  window list, `OpenProcess` on `cs2.exe` with `PROCESS_VM_READ`, and the
  timing of a process polling game memory. VAC/Valve's trusted-mode and
  faceit-style kernel anti-cheats can see far more than VAC alone. A kernel
  driver can list every handle and window on the PC.
- **What helps here**: low read rate (~120 Hz, small reads, stops drawing when a
  pointer looks wrong), no writes, `WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`
  overlay with no taskbar button. The app does not hide itself from screen
  capture (`WDA_EXCLUDEFROMCAPTURE`) on purpose, because that can look more
  suspicious to some drivers. Test it in your own setup.
- **No guarantee**: offsets break when the game updates. Unsigned exes can be
  flagged by reputation systems. No external tool can promise your main
  account is safe. Test a new offset set on an alt you can lose. Keep
  `max_distance` and the features modest if you want to look normal.

## Layout

```
src/main.cpp          hotkeys, reader thread, message pump, config watch
src/process.*         read-only process handle + module base
src/game_window.*     finds the CS2 window client area
src/window_track.hpp  pure window pick and viewport rules
src/entities.*        snapshot of players, weapon, bones, bomb, world entities
src/esp_style.hpp     pure layout, palette, formatting and animation state
src/esp_render.*      GDI+ drawing shared by the overlay and the preview
src/overlay.*         layered window, surface and message pump
src/firing.hpp        shots_fired delta -> firing dot state
src/frame_pace.hpp    render_fps pacing with a deadline (coalesces frames)
src/toast.hpp         short header message with a deadline
src/config.*          JSON config load/save/validate + reload watcher
src/offsets.*         offsets.json loader
src/update.*          auto-update: check, download, verify, stage and apply
src/agent.*           repo agent: observe, decide, act, learn, memory
src/math.hpp          world-to-screen
tools/update_offsets.py
tools/test_update_offsets.py
tests/selftest.cpp
tests/preview.cpp     fake-scene PNG renderer (no game)
agent-memory.json     repo agent memory (stats, blocked actions, history)
```

## Tested and not tested

- Tested headless: `cs2-wraith-tests.exe offsets.json` prints **2364 checks, 0 failures** at 1.52.0.
  It covers offsets loading (including every optional field and the fail-soft
  path), config ranges and live reload, math, window picking and viewport rules,
  the status flag paths, box/bar layout, info segments, chips (including C4,
  PLANTING, KIT, AIMING, SILENT, PIN, WALK, LOW, SMOKE, REFIRE, AIR, NO ARMOR,
  callout and chip icons), the plant timer and ring, the callout label, the
  round HUD text, colors, alive counts and fade, the radar site projection,
  the radar view cone angles, the event log text, age, fade, expiry, round
  change clear, bomb and death events, the reserve ammo info segment and
  offsets, the equipment icon order and colors, the dropped weapon ammo
  label, the ragdoll weapon name mapping, the death marker and event log
  weapon text, the enemy radar cone angles, the jump take-off, gain, hold
  and reset rules, the clutch detection and bypass, the player stats text
  and info segment, the match K/D/A offsets, the player table rows, sorting,
  team counts, K/D/A, health and weapon text, layout shift and fade,
  the grenade landing prediction (landing point, time, fuse pop, time cap,
  effect radius, ground fallback), the last seen label, fade and eye point,
  the bomb distance text, the round end winner, titles and reason text, the
  round result codes (including hostage rescue and T time) and last 10
  history cap, the half scores after 12 and 24 rounds, the round end and
  history animator, the ADR and HS% text, rounding and caps, the UTIL and
  FLASH text and caps, the RANK text, colors and ranges, the table rows with
  damage, headshots, rounds, utility and rank, the enemy utility counts, order, empty
  state, icon map and fade, the round damage text, rounding, caps, banner
  line, visibility and fade, the kill feed names, streak, age, colors, top
  position, animator rows, streaks, local death, unknown killer, five row cap
  and round clear, the enemy gear sum and text, the round end score line, the
  MVP text and table rows, the match point and overtime text, target wins and
  visibility, the round MVP reason text, banner line, animator detection and
  reset, the enemy spent sum and text, the radar aim ring priority, the bomb
  dropped and picked up events, the match over, pause and timeout pill parts
  and priority, the timeouts left text and clamp, the CUtlString name read
  and fallbacks, the clan tag text and table rows, the match summary winner,
  accent, top fragger, local line, halves, overtime score and animator, the
  game half scores and counting fallback, the minimap bounds, map rect, map
  point, clamping and scale, the rescope, boost and hostage chips and icons,
  the burning, immune, dom and dom'd chips and icons, the bot tag table
  rows, the match time, domination counts and wins text, the duck, buying
  and zone chips and icons, the hostage state labels, colors and markers,
  the hostage status part, the warmup countdown, the grenade and fire thrower
  text, colors, arrow label and config flag, the hostage rescue zone
  validity, label, color and radar gate, the hostage carrier text and colors,
  the rescued flag rule, the new optional offset checks and strip tests,
  the repo agent checks, rate and score, context-aware and recency-weighted
  rates, time-decayed recency, confidence-weighted target rates, failure
  streak and cooldown rules, target and kind failure-streak penalties,
  new-target exploration bonus, win streaks and hot-streak cooldowns,
  adaptive and context-aware cooldown, recent status hit rate and recent
  per-kind/context rates, cycle and idle counters, blocked top action
  exploration, memory health, history match and repair, README agent flags,
  example, check count, action kinds, check names and learning line checks,
  layout files, offsets freshness, workflow pins, README links, license
  match, security doc, gitignore rules and sync, gitattributes rules and
  sync, research coverage, memory history and last observe validation,
  memory round-trip, dry-run,
  actions, real cycle and line formats, the simple mode rules, the predicted
  rating text and delta, the HURT and TAGGED chips and icons, the killer distance and
  health text, the FPS header text, the round number during round end, the
  loss bonus ladder, cap, text and enemy
  counter, the flash timer label, the re-fire timer label and delays, the smoke between
  rule, the distance fade rule, the crosshair fade rule, the far dot height,
  the radar timer label boxes, the damage number label, fade, rise and
  color by hit size, the projectile trail rule and points, the defusing
  chip ring rule, the enemy economy sum, money text and pill fade, the
  enemy buy call thresholds, the grenade, fire and C4 arrow labels, the
  bullet tracer fade and trigger rule, the aiming arrow label and pulse,
  the radar rim arrowhead, the arrow label position and view clamp, the
  movement speed window, teleport and gap reset, the movement HUD fade, graph
  top and samples, the player speed info segment, the radar height mark
  and chevron, the hitmarker fade, spread, color and trigger rule, the
  teammate damage rule, the head dot point and fallback, the velocity vector
  length and direction, the sound colors and arrow alpha, the footstep, scope
  and reload sound pulses, the silent reload rule, the off-screen sound
  tracking and sound arrow filter, the gunfire sound pulse, the heard list
  labels, time, distance, fade and expiry, the arrow info label, the legit
  mode filter, the sound
  ring pulse, the spotted-only filter,
  the edge arrow name label and screen bounds, the units-to-meters rule, the smoke radius, the
  fire radius by type, the ground circle points, the radar health label, the
  ghost trail points, the grenade warning ranges, the radar timer text, the
  burning fire cells, the radar last seen spot, the spectator camera mode text,
  the fire warning cells, the low HP chip, the square radar math, the focus
  target pick, the ammo bar fractions,
  colors and magazine table, the clip segment rule for grenades, knives and
  the C4, bomb text, defuse outcome (DEFUSE OK /
  TOO LATE), defuser name, KIT / NO KIT / NO DEFUSE tags, defused state, the
  animation logic, the paused pill fade, the responsive `ui_scale` rule, the
  entity list chunk addressing, the off-screen arrow math, the world timers
  (smoke, fire, grenades), the dropped weapon names and groups, the weapon
  names for knives and grenades, the weapon group icons on the info pill, the
  radar math, options, gates and fade, the radar player rings, the radar name
  layout and overlap rule, the radar look ticks, the look direction math, the
  aim warning cone, the helmet flag, the dropped defuse kit, the spectator card
  fade, the header target count, the Simple / Advanced rules, the header toast,
  the `render_fps` frame pacer and the auto-update flow: semver, SHA-256, URL
  allowlist, release JSON, a local HTTP mock server with redirects, download,
  staging, apply, backup, rollback and every fail-closed path (including a
  checksum file without a GitHub digest).
- `python tools/test_update_offsets.py` runs offline (12 tests): parent-chain
  lookup, missing required field fails, missing optional field is skipped with a
  warning, and the generator field lists match `src/offsets.cpp` and
  `offsets.json`. CI runs it on every push.
- The auto-update flow is tested offline against a local HTTP mock server on
  `127.0.0.1`. No real GitHub request runs during tests.
- `cs2-wraith-preview.exe` draws the fake scene with the same `render_scene`
  code as the live overlay and writes a PNG; CI runs it on every push.
- Built and run on Windows 11 x64 with MSVC (Visual Studio 18, cl 14.51) and
  CMake 4.5: selftest, preview and `--version` pass. Local benchmark (5
  players, 1920x1080, Release): `render_scene` went from 42.9 ms/frame to
  7.0 ms/frame after cached fonts, default compositing and batched skeleton
  paths. The preview PNGs were checked by eye.
- Window picking and viewport rules are tested headless; `find_game_window` is
  checked against a process with no visible window. No live game window was
  attached in this environment.
- **Not tested against a live CS2 match or a live anti-cheat.** No game process was
  opened in this environment. The offsets come from a public dump; check them with
  the selftest and test on an account you can lose. The 1.8.0 entity list fix
  follows the chunk-pointer layout used by two open-source CS2 readers
  (IMXNOOBX/cs2-external-esp and tiansongyu/cs2_cheat); the selftest checks the
  address math, not a live game.
- The overlay window was not opened on the user's desktop; the selftest, preview and build ran headless.

## License

MIT — see [LICENSE](LICENSE).
