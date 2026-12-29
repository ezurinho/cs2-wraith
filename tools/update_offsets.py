#!/usr/bin/env python3
"""Refresh offsets.json from a2x/cs2-dumper.

Downloads the dumper's offsets.json and client_dll.json, keeps only the
fields cs2-wraith reads, and writes a flat offsets.json next to the exe.

Required fields must exist in the dump or the tool fails and writes nothing.
Optional fields (the ones the app can turn off) are skipped with a warning
when the dump does not have them, so a stale dump still refreshes the rest.

Usage:
    python tools/update_offsets.py [--out offsets.json]
"""

from __future__ import annotations

import argparse
import datetime as dt
import json
import sys
import urllib.request
from pathlib import Path

BASE = "https://raw.githubusercontent.com/a2x/cs2-dumper/main/output"
MAX_DUMP_BYTES = 16 << 20

CLIENT_OFFSETS = (
    "dwEntityList",
    "dwLocalPlayerPawn",
    "dwLocalPlayerController",
    "dwViewMatrix",
    "dwPlantedC4",
    "dwGlobalVars",
)

# 1.28.0: optional client globals. A dump without them turns the feature off.
CLIENT_OPTIONAL = ("dwGameRules",)

# class -> fields the cheat reads. Every one must exist in the dump.
REQUIRED_FIELDS = {
    "C_CSPlayerPawn": (
        "m_pGameSceneNode",
        "m_iHealth",
        "m_iTeamNum",
        "m_lifeState",
        "m_ArmorValue",
        "m_entitySpottedState",
        "m_pWeaponServices",
        "m_vecViewOffset",
        "m_bIsDefusing",
    ),
    "CBasePlayerController": ("m_hPawn", "m_iszPlayerName"),
    "CCSPlayerController": (
        "m_iPing",
        "m_pInGameMoneyServices",
        "m_sSanitizedPlayerName",
    ),
    "CCSPlayerController_InGameMoneyServices": ("m_iAccount",),
    "CPlayer_WeaponServices": ("m_hActiveWeapon",),
    "C_BasePlayerWeapon": ("m_iClip1",),
    "CGameSceneNode": ("m_vecAbsOrigin",),
    "CSkeletonInstance": ("m_modelState",),
    "EntitySpottedState_t": ("m_bSpotted",),
    "C_EconEntity": ("m_AttributeManager",),
    "C_AttributeContainer": ("m_Item",),
    "C_EconItemView": ("m_iItemDefinitionIndex",),
    "C_PlantedC4": (
        "m_bBombTicking",
        "m_nBombSite",
        "m_flC4Blow",
        "m_bBeingDefused",
        "m_flDefuseCountDown",
    ),
}

# Fields the app treats as optional: a dump without them turns the feature
# off instead of refusing to start (see src/offsets.cpp).
OPTIONAL_FIELDS = {
    "C_CSPlayerPawn": (
        "m_flFlashDuration",
        "m_flFlashBangTime",
        "m_bIsScoped",
        "m_iShotsFired",
        "m_angEyeAngles",
        "m_flEmitSoundTime",
        "m_bIsWalking",
        "m_vRagdollServerOrigin",
        "m_bKilledByHeadshot",
        "m_szLastPlaceName",
        "m_bOnGroundLastTick",
        "m_szRagdollDamageWeaponName",
        # 1.36.0: killer index for the kill feed and equipment value for the gear pill.
        "m_nLastKillerIndex",
        "m_unCurrentEquipmentValue",
        # 1.38.0: hurt and tagged chips.
        "m_flTimeOfLastInjury",
        "m_flVelocityModifier",
        # 1.41.0: rescope, health shot boost and hostage chips.
        "m_bResumeZoom",
        "m_flHealthShotBoostExpirationTime",
        "m_bIsGrabbingHostage",
        # 1.42.0: burning and gun game immunity chips.
        "m_fMolotovDamageTime",
        "m_bGunGameImmunity",
        # 1.43.0: buy menu and bomb zone chips.
        "m_bIsBuyMenuOpen",
        "m_nWhichBombZone",
    ),
    # 1.42.0: bot tag from the controller SteamID (bots have SteamID 0).
    "CBasePlayerController": ("m_steamID",),
    "C_CSWeaponBase": ("m_bInReload", "m_bIsInStealthReload"),
    # 1.29.0: reserve ammo for the info pill.
    "C_BasePlayerWeapon": ("m_pReserveAmmo",),
    # 1.30.0: weapon inventory for equipment icons.
    "CPlayer_WeaponServices": ("m_hMyWeapons",),
    "C_PlantedC4": ("m_flDefuseLength", "m_flTimerLength", "m_bBombDefused", "m_bCannotBeDefused"),
    # 1.36.0: MVPs for the player table. 1.37.0: MVP reason for the banner.
    "CCSPlayerController": (
        "m_bPawnHasDefuser",
        "m_bPawnHasHelmet",
        "m_pActionTrackingServices",
        "m_iMVPs",
        "m_eMvpReason",
        # 1.39.0: rank column in the player table.
        "m_iCompetitiveRanking",
        "m_iCompetitiveRankType",
        # 1.40.0: clan tag in the player table.
        "m_sSanitizedClanTag",
        # 1.41.0: predicted rating delta in the match summary card.
        "m_iCompetitiveRankingPredicted_Win",
        "m_iCompetitiveRankingPredicted_Loss",
        "m_iCompetitiveRankingPredicted_Tie",
        # 1.42.0: domination masks and ranked wins for the summary card.
        "m_nPlayerDominated",
        "m_nPlayerDominatingMe",
        "m_iCompetitiveWins",
    ),
    # 1.37.0: cash spent this round for the enemy economy pill.
    "CCSPlayerController_InGameMoneyServices": ("m_iCashSpentThisRound",),
    # 1.31.0: match K/D/A for the info pill. 1.35.0: round damage and kills.
    "CCSPlayerController_ActionTrackingServices": (
        "m_matchStats",
        "m_flTotalRoundDamageDealt",
        "m_iNumRoundKills",
        "m_iNumRoundKillsHeadshots",
    ),
    # 1.39.0: utility damage and enemies flashed columns in the player table.
    "CSPerRoundStats_t": (
        "m_iKills",
        "m_iDeaths",
        "m_iAssists",
        "m_iDamage",
        "m_iHeadShotKills",
        "m_iUtilityDamage",
        "m_iEnemiesFlashed",
    ),
    "C_C4": ("m_bStartedArming", "m_fArmedTime"),
    # 1.8.0: world entities (grenades, fire, dropped C4) and the entity name.
    "CEntityInstance": ("m_pEntity",),
    "CEntityIdentity": ("m_designerName",),
    "C_BaseGrenade": ("m_flDetonateTime",),
    "C_SmokeGrenadeProjectile": ("m_nSmokeEffectTickBegin", "m_bDidSmokeEffect", "m_vSmokeDetonationPos"),
    "C_Inferno": (
        "m_firePositions",
        "m_fireCount",
        "m_nInfernoType",
        "m_nFireLifetime",
        "m_nFireEffectTickBegin",
        "m_bFireIsBurning",
    ),
    # 1.10.0: spectator list (observer services and target).
    "C_BasePlayerPawn": ("m_pObserverServices", "m_flDeathTime"),
    "CPlayer_ObserverServices": ("m_hObserverTarget", "m_iObserverMode"),
    # 1.13.0: silent reload and pulled grenade pin chips.
    "C_BaseCSGrenade": ("m_bPinPulled",),
    # 1.28.0: round HUD, radar sites and team scores.
    "C_CSGameRulesProxy": ("m_pGameRules",),
    "C_CSGameRules": (
        "m_bFreezePeriod",
        "m_bWarmupPeriod",
        "m_iFreezeTime",
        "m_iRoundTime",
        "m_fRoundStartTime",
        "m_totalRoundsPlayed",
        # 1.34.0: round end banner and round history.
        "m_iRoundWinStatus",
        "m_eRoundWinReason",
        "m_iRoundEndWinnerTeam",
        "m_eRoundEndReason",
        "m_iMatchStats_RoundResults",
        # 1.35.0: loss bonus for the enemy economy pill.
        "m_iNumConsecutiveCTLoses",
        "m_iNumConsecutiveTerroristLoses",
        # 1.37.0: overtime for the round HUD and bomb dropped for the event log.
        "m_nOvertimePlaying",
        "m_bBombDropped",
        # 1.38.0: match over, pause and timeouts for the match status pill.
        "m_gamePhase",
        "m_bMatchWaitingForResume",
        "m_bTechnicalTimeOut",
        "m_bTerroristTimeOutActive",
        "m_bCTTimeOutActive",
        "m_flTerroristTimeOutRemaining",
        "m_flCTTimeOutRemaining",
        # 1.40.0: timeouts left for the timeout pill.
        "m_nTerroristTimeOuts",
        "m_nCTTimeOuts",
        # 1.41.0: minimap bounds for the full-map radar.
        "m_vMinimapMins",
        "m_vMinimapMaxs",
        # 1.42.0: match start time for the match summary card.
        "m_flGameStartTime",
        # 1.43.0: hostage count, rescue zone and warmup countdown.
        "m_iHostagesRemaining",
        "m_bMapHasRescueZone",
        "m_fWarmupPeriodEnd",
    ),
    # 1.45.0: hostage rescue zone centers (int32[4] each).
    "C_CSPlayerResource": (
        "m_bombsiteCenterA",
        "m_bombsiteCenterB",
        "m_hostageRescueX",
        "m_hostageRescueY",
        "m_hostageRescueZ",
    ),
    "C_Team": ("m_iScore",),
    # 1.40.0: half scores from the team entities.
    "C_CSTeam": ("m_scoreFirstHalf", "m_scoreSecondHalf", "m_scoreOvertime"),
    # 1.33.0: grenade velocity for landing prediction.
    # 1.43.0: m_fFlags for the duck chip.
    # 1.44.0: m_hOwnerEntity for the grenade and fire thrower name.
    "C_BaseEntity": ("m_iTeamNum", "m_vecAbsVelocity", "m_fFlags", "m_hOwnerEntity"),
    # 1.43.0: hostage state for hostage markers.
    # 1.45.0: rescued flag and carrier pawn for hostage markers.
    "C_Hostage": ("m_nHostageState", "m_isRescued", "m_hHostageGrabber"),
}

# Values that are pointers inside a sub-object, not schema fields. The bone
# array pointer lives at CSkeletonInstance::m_modelState + 0x80 (CModelState
# does not expose it as a netvar, so the dumper cannot list it).
RELATIVE = {
    "model_state_bones": 0x80,
    "globalvars_curtime": 0x10,
    "controller_list_start": 0x10,
    "controller_stride": 0x70,
    "entity_chunk_shift": 9,
    "entity_chunk_stride": 0x8,
}


def fetch_json(url: str) -> dict:
    req = urllib.request.Request(url, headers={"User-Agent": "cs2-wraith-offsets"})
    with urllib.request.urlopen(req, timeout=30) as resp:
        raw = resp.read(MAX_DUMP_BYTES + 1)
    if len(raw) > MAX_DUMP_BYTES:
        raise ValueError(f"{url} is larger than {MAX_DUMP_BYTES} bytes")
    return json.loads(raw)


def resolve_field(classes: dict, cls: str, field: str) -> int:
    """Walk the parent chain like the game does, child overrides parent."""
    seen = set()
    cur = cls
    while cur:
        if cur in seen:
            raise KeyError(f"inheritance cycle at {cur}")
        seen.add(cur)
        node = classes.get(cur)
        if node is None:
            break
        fields = node.get("fields", {})
        if field in fields:
            return int(fields[field])
        cur = node.get("parent")
    raise KeyError(f"{cls}.{field} missing from dump")


def build(offsets_raw: dict, client_raw: dict, warnings: list[str] | None = None) -> dict:
    client = offsets_raw["client.dll"]
    classes = client_raw["client.dll"]["classes"]

    client_out = {}
    for key in CLIENT_OFFSETS:
        if key not in client:
            raise KeyError(f"client.dll.{key} missing from dump")
        client_out[key] = int(client[key])
    for key in CLIENT_OPTIONAL:
        if key in client:
            client_out[key] = int(client[key])
        elif warnings is not None:
            warnings.append(f"optional client offset {key} missing from dump, feature off")

    fields = {}
    for cls, names in REQUIRED_FIELDS.items():
        for name in names:
            fields[f"{cls}.{name}"] = resolve_field(classes, cls, name)
    for cls, names in OPTIONAL_FIELDS.items():
        for name in names:
            key = f"{cls}.{name}"
            try:
                fields[key] = resolve_field(classes, cls, name)
            except KeyError:
                if warnings is not None:
                    warnings.append(f"optional field {key} missing from dump, feature off")

    return {
        "source": "https://github.com/a2x/cs2-dumper",
        "generated_utc": dt.datetime.now(dt.timezone.utc).strftime(
            "%Y-%m-%dT%H:%M:%SZ"
        ),
        "client": client_out,
        "fields": fields,
        "relative": RELATIVE,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "--out", default=str(Path(__file__).resolve().parent.parent / "offsets.json")
    )
    args = ap.parse_args()

    warnings: list[str] = []
    try:
        offsets_raw = fetch_json(f"{BASE}/offsets.json")
        client_raw = fetch_json(f"{BASE}/client_dll.json")
        data = build(offsets_raw, client_raw, warnings)
    except Exception as exc:  # noqa: BLE001 - report and fail closed
        print(f"[update_offsets] failed: {exc}", file=sys.stderr)
        return 1

    for warning in warnings:
        print(f"[update_offsets] warning: {warning}", file=sys.stderr)

    out = Path(args.out)
    out.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")
    print(
        f"[update_offsets] wrote {out} ({len(data['fields'])} fields, {len(data['client'])} globals)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
