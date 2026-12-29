#include "offsets.hpp"

#include <fstream>
#include <nlohmann/json.hpp>

namespace wraith {
namespace {

using json = nlohmann::json;

// offsets.json is ~2 KB; anything larger is refused before parsing so a
// malformed or hostile file cannot turn into an unbounded allocation.
constexpr uintmax_t kMaxOffsetsBytes = 1u << 20;

// Metadata strings are diagnostic only: a missing or non-string value becomes
// "unknown" instead of throwing out of load().
std::string meta_string(const json& doc, const char* key) {
    const auto it = doc.find(key);
    if (it == doc.end() || !it->is_string()) return "unknown";
    std::string value = it->get<std::string>();
    if (value.size() > 256) value.resize(256);
    return value;
}

bool pull(const json& obj, const char* key, uint32_t& out, std::string& err) {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_number_unsigned()) {
        err = std::string("offsets.json: missing or non-numeric ") + key;
        return false;
    }
    const uint64_t v = it->get<uint64_t>();
    if (v == 0 || v > 0xFFFFFFFFull) {
        err = std::string("offsets.json: out-of-range value for ") + key;
        return false;
    }
    out = static_cast<uint32_t>(v);
    return true;
}

// 1.1.0: optional variant — absent or malformed leaves out at 0 and returns
// false without touching err (the caller turns the feature off).
bool pullFieldOptional(const json& fields, const char* name, uint32_t& out) {
    const auto it = fields.find(name);
    if (it == fields.end() || !it->is_number_unsigned()) return false;
    const uint64_t n = it->get<uint64_t>();
    if (n == 0 || n > 0xFFFFFFFFull) return false;
    out = static_cast<uint32_t>(n);
    return true;
}

// 1.28.0: optional client global — absent leaves the feature off.
bool pullClientOptional(const json& client, const char* key, uint32_t& out) {
    const auto it = client.find(key);
    if (it == client.end() || !it->is_number_unsigned()) return false;
    const uint64_t v = it->get<uint64_t>();
    if (v == 0 || v > 0xFFFFFFFFull) return false;
    out = static_cast<uint32_t>(v);
    return true;
}

bool pullField(const json& fields, const char* name, uint32_t& out, std::string& err) {
    const auto it = fields.find(name);
    if (it == fields.end()) {
        err = std::string("offsets.json: missing field ") + name;
        return false;
    }
    const json& v = *it;
    if (!v.is_number_unsigned()) {
        err = std::string("offsets.json: non-numeric field ") + name;
        return false;
    }
    const uint64_t n = v.get<uint64_t>();
    if (n == 0 || n > 0xFFFFFFFFull) {
        err = std::string("offsets.json: out-of-range field ") + name;
        return false;
    }
    out = static_cast<uint32_t>(n);
    return true;
}

}  // namespace

bool Offsets::load(const std::filesystem::path& file, std::string& err) {
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) {
        err = "cannot open " + file.string();
        return false;
    }
    if (size > kMaxOffsetsBytes) {
        err = "offsets.json: file too large";
        return false;
    }

    std::ifstream in(file, std::ios::binary);
    if (!in) {
        err = "cannot open " + file.string();
        return false;
    }

    json doc;
    try {
        in >> doc;
    } catch (const std::exception& e) {
        err = std::string("offsets.json parse error: ") + e.what();
        return false;
    }
    if (!doc.is_object()) {
        err = "offsets.json: root must be an object";
        return false;
    }
    for (const char* section : {"client", "fields", "relative"}) {
        const auto it = doc.find(section);
        if (it == doc.end() || !it->is_object()) {
            err = std::string("offsets.json: expected ") + section + " object";
            return false;
        }
    }

    const json& client = doc["client"];
    const json& fields = doc["fields"];
    const json& rel = doc["relative"];

    haveGameRules = pullClientOptional(client, "dwGameRules", dwGameRules);
    if (!pull(client, "dwEntityList", dwEntityList, err) ||
        !pull(client, "dwLocalPlayerPawn", dwLocalPlayerPawn, err) ||
        !pull(client, "dwLocalPlayerController", dwLocalPlayerController, err) ||
        !pull(client, "dwViewMatrix", dwViewMatrix, err) ||
        !pull(client, "dwPlantedC4", dwPlantedC4, err) ||
        !pull(client, "dwGlobalVars", dwGlobalVars, err)) {
        return false;
    }

    if (!pullField(fields, "C_CSPlayerPawn.m_pGameSceneNode", pawnSceneNode, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_iHealth", pawnHealth, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_iTeamNum", pawnTeam, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_lifeState", pawnLifeState, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_ArmorValue", pawnArmor, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_entitySpottedState", pawnSpotted, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_pWeaponServices", pawnWeaponServices, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_vecViewOffset", pawnViewOffset, err) ||
        !pullField(fields, "C_CSPlayerPawn.m_bIsDefusing", pawnDefusing, err) ||
        !pullField(fields, "CBasePlayerController.m_hPawn", controllerPawn, err) ||
        !pullField(fields, "CBasePlayerController.m_iszPlayerName", controllerName, err) ||
        !pullField(fields, "CCSPlayerController.m_iPing", controllerPing, err) ||
        !pullField(fields, "CCSPlayerController.m_pInGameMoneyServices", controllerMoneyServices, err) ||
        !pullField(fields, "CCSPlayerController.m_sSanitizedPlayerName", controllerSanitizedName, err) ||
        !pullField(fields, "CCSPlayerController_InGameMoneyServices.m_iAccount", moneyAccount, err) ||
        !pullField(fields, "CPlayer_WeaponServices.m_hActiveWeapon", weaponActive, err) ||
        !pullField(fields, "C_BasePlayerWeapon.m_iClip1", weaponClip, err) ||
        !pullField(fields, "CGameSceneNode.m_vecAbsOrigin", sceneOrigin, err) ||
        !pullField(fields, "CSkeletonInstance.m_modelState", skeletonModelState, err) ||
        !pullField(fields, "EntitySpottedState_t.m_bSpotted", spottedFlag, err) ||
        !pullField(fields, "C_EconEntity.m_AttributeManager", econAttributeManager, err) ||
        !pullField(fields, "C_AttributeContainer.m_Item", attributeItem, err) ||
        !pullField(fields, "C_EconItemView.m_iItemDefinitionIndex", itemDefinitionIndex, err) ||
        !pullField(fields, "C_PlantedC4.m_bBombTicking", c4Ticking, err) ||
        !pullField(fields, "C_PlantedC4.m_nBombSite", c4Site, err) ||
        !pullField(fields, "C_PlantedC4.m_flC4Blow", c4Blow, err) ||
        !pullField(fields, "C_PlantedC4.m_bBeingDefused", c4BeingDefused, err) ||
        !pullField(fields, "C_PlantedC4.m_flDefuseCountDown", c4DefuseCountdown, err)) {
        return false;
    }

    // 1.1.0: optional fields, absent -> feature off, never a refused load.
    havePawnFlash = pullFieldOptional(fields, "C_CSPlayerPawn.m_flFlashDuration", pawnFlashDuration);
    havePawnScoped = pullFieldOptional(fields, "C_CSPlayerPawn.m_bIsScoped", pawnScoped);
    havePawnShots = pullFieldOptional(fields, "C_CSPlayerPawn.m_iShotsFired", pawnShotsFired);
    // 1.4.0: optional fields, same fail-soft rule.
    haveWeaponReload = pullFieldOptional(fields, "C_CSWeaponBase.m_bInReload", weaponInReload);
    haveC4DefuseLength = pullFieldOptional(fields, "C_PlantedC4.m_flDefuseLength", c4DefuseLength);
    haveC4TimerLength = pullFieldOptional(fields, "C_PlantedC4.m_flTimerLength", c4TimerLength);
    haveC4Defused = pullFieldOptional(fields, "C_PlantedC4.m_bBombDefused", c4Defused);
    // 1.6.0: optional fields, same fail-soft rule.
    haveControllerDefuser =
        pullFieldOptional(fields, "CCSPlayerController.m_bPawnHasDefuser", controllerDefuser);
    haveC4Arming = pullFieldOptional(fields, "C_C4.m_bStartedArming", c4StartedArming);
    haveC4CannotBeDefused =
        pullFieldOptional(fields, "C_PlantedC4.m_bCannotBeDefused", c4CannotBeDefused);
    // 1.8.0: optional fields for the world scan (grenades, fire, dropped C4).
    haveEntityIdentity = pullFieldOptional(fields, "CEntityInstance.m_pEntity", entityIdentity);
    haveEntityDesignerName =
        pullFieldOptional(fields, "CEntityIdentity.m_designerName", entityDesignerName);
    haveGrenadeDetonateTime =
        pullFieldOptional(fields, "C_BaseGrenade.m_flDetonateTime", grenadeDetonateTime);
    haveSmokeEffectTick =
        pullFieldOptional(fields, "C_SmokeGrenadeProjectile.m_nSmokeEffectTickBegin", smokeEffectTickBegin);
    haveSmokeDidEffect =
        pullFieldOptional(fields, "C_SmokeGrenadeProjectile.m_bDidSmokeEffect", smokeDidEffect);
    haveSmokeDetonationPos =
        pullFieldOptional(fields, "C_SmokeGrenadeProjectile.m_vSmokeDetonationPos", smokeDetonationPos);
    haveInfernoFirePositions =
        pullFieldOptional(fields, "C_Inferno.m_firePositions", infernoFirePositions);
    haveInfernoFireCount = pullFieldOptional(fields, "C_Inferno.m_fireCount", infernoFireCount);
    haveInfernoFireLifetime =
        pullFieldOptional(fields, "C_Inferno.m_nFireLifetime", infernoFireLifetime);
    haveInfernoFireTick =
        pullFieldOptional(fields, "C_Inferno.m_nFireEffectTickBegin", infernoFireTickBegin);
    haveInfernoFireBurning =
        pullFieldOptional(fields, "C_Inferno.m_bFireIsBurning", infernoFireIsBurning);
    // 1.9.0: optional fields for the radar yaw and the helmet icon.
    havePawnEyeAngles = pullFieldOptional(fields, "C_CSPlayerPawn.m_angEyeAngles", pawnEyeAngles);
    haveControllerHelmet =
        pullFieldOptional(fields, "CCSPlayerController.m_bPawnHasHelmet", controllerHelmet);
    // 1.10.0: optional fields for the spectator list.
    const bool haveObserverServices =
        pullFieldOptional(fields, "C_BasePlayerPawn.m_pObserverServices", pawnObserverServices);
    const bool haveObserverTargetField =
        pullFieldOptional(fields, "CPlayer_ObserverServices.m_hObserverTarget", observerTarget);
    haveObserverTarget = haveObserverServices && haveObserverTargetField;
    // 1.13.0: optional fields for the silent reload and grenade pin chips.
    haveWeaponStealthReload =
        pullFieldOptional(fields, "C_CSWeaponBase.m_bIsInStealthReload", weaponStealthReload);
    haveWeaponPinPulled =
        pullFieldOptional(fields, "C_BaseCSGrenade.m_bPinPulled", weaponPinPulled);
    // 1.14.0: optional fields for the flash timer, sound rings and walk chip.
    havePawnFlashEnd = pullFieldOptional(fields, "C_CSPlayerPawn.m_flFlashBangTime", pawnFlashEnd);
    havePawnEmitSound = pullFieldOptional(fields, "C_CSPlayerPawn.m_flEmitSoundTime", pawnEmitSound);
    havePawnWalking = pullFieldOptional(fields, "C_CSPlayerPawn.m_bIsWalking", pawnWalking);
    // 1.15.0: optional fields for the death markers.
    haveRagdollOrigin =
        pullFieldOptional(fields, "C_CSPlayerPawn.m_vRagdollServerOrigin", ragdollOrigin);
    haveDeathTime = pullFieldOptional(fields, "C_BasePlayerPawn.m_flDeathTime", deathTime);
    haveKilledByHeadshot =
        pullFieldOptional(fields, "C_CSPlayerPawn.m_bKilledByHeadshot", killedByHeadshot);
    // 1.16.0: optional field for the fire type (molotov or incendiary).
    haveInfernoType = pullFieldOptional(fields, "C_Inferno.m_nInfernoType", infernoType);
    // 1.18.0: optional field for the spectator camera mode.
    haveObserverMode =
        pullFieldOptional(fields, "CPlayer_ObserverServices.m_iObserverMode", observerMode);
    // 1.28.0: optional fields for the round HUD, radar sites, callout, air
    // chip and plant timer.
    haveGameRulesProxy = pullFieldOptional(fields, "C_CSGameRulesProxy.m_pGameRules", gameRulesProxy);
    const bool haveFreeze = pullFieldOptional(fields, "C_CSGameRules.m_bFreezePeriod", matchFreezePeriod);
    const bool haveWarmup = pullFieldOptional(fields, "C_CSGameRules.m_bWarmupPeriod", matchWarmupPeriod);
    const bool haveFreezeTime = pullFieldOptional(fields, "C_CSGameRules.m_iFreezeTime", matchFreezeTime);
    const bool haveRoundTime = pullFieldOptional(fields, "C_CSGameRules.m_iRoundTime", matchRoundTime);
    const bool haveRoundStart = pullFieldOptional(fields, "C_CSGameRules.m_fRoundStartTime", matchRoundStart);
    const bool haveTotalRounds = pullFieldOptional(fields, "C_CSGameRules.m_totalRoundsPlayed", matchTotalRounds);
    haveMatchRules = haveGameRules && haveGameRulesProxy && haveFreeze && haveWarmup &&
                     haveFreezeTime && haveRoundTime && haveRoundStart && haveTotalRounds;
    havePawnPlace = pullFieldOptional(fields, "C_CSPlayerPawn.m_szLastPlaceName", pawnPlace);
    havePawnOnGround = pullFieldOptional(fields, "C_CSPlayerPawn.m_bOnGroundLastTick", pawnOnGround);
    haveC4ArmedTime = pullFieldOptional(fields, "C_C4.m_fArmedTime", c4ArmedTime);
    haveBombsiteA = pullFieldOptional(fields, "C_CSPlayerResource.m_bombsiteCenterA", bombsiteA);
    haveBombsiteB = pullFieldOptional(fields, "C_CSPlayerResource.m_bombsiteCenterB", bombsiteB);
    haveTeamScore = pullFieldOptional(fields, "C_Team.m_iScore", teamScore);
    haveEntityTeam = pullFieldOptional(fields, "C_BaseEntity.m_iTeamNum", entityTeam);
    // 1.29.0: optional field for reserve ammo in the info pill.
    haveWeaponReserve = pullFieldOptional(fields, "C_BasePlayerWeapon.m_pReserveAmmo", weaponReserve);
    // 1.30.0: optional fields for equipment icons and the death weapon name.
    haveWeaponList = pullFieldOptional(fields, "CPlayer_WeaponServices.m_hMyWeapons", weaponList);
    haveRagdollWeapon =
        pullFieldOptional(fields, "C_CSPlayerPawn.m_szRagdollDamageWeaponName", ragdollWeapon);
    // 1.31.0: optional fields for match K/D/A in the info pill.
    haveActionTracking =
        pullFieldOptional(fields, "CCSPlayerController.m_pActionTrackingServices", actionTracking);
    haveMatchStats = pullFieldOptional(fields, "CCSPlayerController_ActionTrackingServices.m_matchStats", matchStats);
    haveMatchKills = pullFieldOptional(fields, "CSPerRoundStats_t.m_iKills", matchKills);
    haveMatchDeaths = pullFieldOptional(fields, "CSPerRoundStats_t.m_iDeaths", matchDeaths);
    haveMatchAssists = pullFieldOptional(fields, "CSPerRoundStats_t.m_iAssists", matchAssists);
    // 1.33.0: optional field — grenade velocity for landing prediction.
    haveEntityVelocity = pullFieldOptional(fields, "C_BaseEntity.m_vecAbsVelocity", entityVelocity);
    // 1.34.0: optional fields — round end banner, round history and table stats.
    haveRoundWinStatus = pullFieldOptional(fields, "C_CSGameRules.m_iRoundWinStatus", roundWinStatus);
    haveRoundWinReason = pullFieldOptional(fields, "C_CSGameRules.m_eRoundWinReason", roundWinReason);
    haveRoundEndWinner = pullFieldOptional(fields, "C_CSGameRules.m_iRoundEndWinnerTeam", roundEndWinner);
    haveRoundEndReason = pullFieldOptional(fields, "C_CSGameRules.m_eRoundEndReason", roundEndReason);
    haveRoundResults = pullFieldOptional(fields, "C_CSGameRules.m_iMatchStats_RoundResults", roundResults);
    haveMatchDamage = pullFieldOptional(fields, "CSPerRoundStats_t.m_iDamage", matchDamage);
    haveMatchHeadshots = pullFieldOptional(fields, "CSPerRoundStats_t.m_iHeadShotKills", matchHeadshots);
    // 1.35.0: optional fields — round damage, round kills and loss bonus.
    haveRoundDamage = pullFieldOptional(fields, "CCSPlayerController_ActionTrackingServices.m_flTotalRoundDamageDealt", roundDamageDealt);
    haveRoundKills = pullFieldOptional(fields, "CCSPlayerController_ActionTrackingServices.m_iNumRoundKills", roundKills);
    haveRoundKillsHeadshots = pullFieldOptional(fields, "CCSPlayerController_ActionTrackingServices.m_iNumRoundKillsHeadshots", roundKillsHeadshots);
    const bool haveLossCT = pullFieldOptional(fields, "C_CSGameRules.m_iNumConsecutiveCTLoses", lossBonusCT);
    const bool haveLossT = pullFieldOptional(fields, "C_CSGameRules.m_iNumConsecutiveTerroristLoses", lossBonusT);
    haveLossBonus = haveLossCT && haveLossT;
    // 1.36.0: optional fields — killer index, equipment value and MVPs.
    haveKillerIndex = pullFieldOptional(fields, "C_CSPlayerPawn.m_nLastKillerIndex", killerIndex);
    haveEquipmentValue = pullFieldOptional(fields, "C_CSPlayerPawn.m_unCurrentEquipmentValue", equipmentValue);
    haveMvps = pullFieldOptional(fields, "CCSPlayerController.m_iMVPs", mvps);
    // 1.37.0: optional fields — overtime, MVP reason, cash spent and bomb dropped.
    haveOvertime = pullFieldOptional(fields, "C_CSGameRules.m_nOvertimePlaying", overtimePlaying);
    haveMvpReason = pullFieldOptional(fields, "CCSPlayerController.m_eMvpReason", mvpReason);
    haveMoneySpent = pullFieldOptional(fields, "CCSPlayerController_InGameMoneyServices.m_iCashSpentThisRound", moneySpent);
    haveBombDropped = pullFieldOptional(fields, "C_CSGameRules.m_bBombDropped", bombDropped);
    // 1.38.0: optional fields — game phase, pause, timeouts, hurt and tagged.
    haveGamePhase = pullFieldOptional(fields, "C_CSGameRules.m_gamePhase", gamePhase);
    haveMatchPause = pullFieldOptional(fields, "C_CSGameRules.m_bMatchWaitingForResume", matchPause);
    haveTechPause = pullFieldOptional(fields, "C_CSGameRules.m_bTechnicalTimeOut", techPause);
    haveTimeoutT = pullFieldOptional(fields, "C_CSGameRules.m_bTerroristTimeOutActive", timeoutT);
    haveTimeoutCT = pullFieldOptional(fields, "C_CSGameRules.m_bCTTimeOutActive", timeoutCT);
    haveTimeoutTRemaining = pullFieldOptional(fields, "C_CSGameRules.m_flTerroristTimeOutRemaining", timeoutTRemaining);
    haveTimeoutCTRemaining = pullFieldOptional(fields, "C_CSGameRules.m_flCTTimeOutRemaining", timeoutCTRemaining);
    haveLastInjury = pullFieldOptional(fields, "C_CSPlayerPawn.m_flTimeOfLastInjury", lastInjury);
    haveVelocityModifier = pullFieldOptional(fields, "C_CSPlayerPawn.m_flVelocityModifier", velocityModifier);
    // 1.39.0: optional fields — player rank and match utility stats.
    haveRanking = pullFieldOptional(fields, "CCSPlayerController.m_iCompetitiveRanking", ranking);
    haveRankType = pullFieldOptional(fields, "CCSPlayerController.m_iCompetitiveRankType", rankType);
    haveMatchUtility = pullFieldOptional(fields, "CSPerRoundStats_t.m_iUtilityDamage", matchUtility);
    haveMatchFlashes = pullFieldOptional(fields, "CSPerRoundStats_t.m_iEnemiesFlashed", matchFlashes);
    // 1.40.0: optional fields — clan tag, timeout counts and half scores.
    haveClanTag = pullFieldOptional(fields, "CCSPlayerController.m_sSanitizedClanTag", clanTag);
    haveTimeoutsT = pullFieldOptional(fields, "C_CSGameRules.m_nTerroristTimeOuts", timeoutsT);
    haveTimeoutsCT = pullFieldOptional(fields, "C_CSGameRules.m_nCTTimeOuts", timeoutsCT);
    haveScoreFirstHalf = pullFieldOptional(fields, "C_CSTeam.m_scoreFirstHalf", scoreFirstHalf);
    haveScoreSecondHalf = pullFieldOptional(fields, "C_CSTeam.m_scoreSecondHalf", scoreSecondHalf);
    haveScoreOvertime = pullFieldOptional(fields, "C_CSTeam.m_scoreOvertime", scoreOvertime);
    // 1.41.0: optional fields — rescope, boost, hostage, minimap bounds and predicted rating.
    haveResumeZoom = pullFieldOptional(fields, "C_CSPlayerPawn.m_bResumeZoom", resumeZoom);
    haveHealthShotBoost = pullFieldOptional(fields, "C_CSPlayerPawn.m_flHealthShotBoostExpirationTime", healthShotBoost);
    haveGrabbingHostage = pullFieldOptional(fields, "C_CSPlayerPawn.m_bIsGrabbingHostage", grabbingHostage);
    haveMinimapMins = pullFieldOptional(fields, "C_CSGameRules.m_vMinimapMins", minimapMins);
    haveMinimapMaxs = pullFieldOptional(fields, "C_CSGameRules.m_vMinimapMaxs", minimapMaxs);
    havePredWin = pullFieldOptional(fields, "CCSPlayerController.m_iCompetitiveRankingPredicted_Win", predWin);
    havePredLoss = pullFieldOptional(fields, "CCSPlayerController.m_iCompetitiveRankingPredicted_Loss", predLoss);
    havePredTie = pullFieldOptional(fields, "CCSPlayerController.m_iCompetitiveRankingPredicted_Tie", predTie);
    // 1.42.0: optional fields — burning, gun game immunity, bot tag, domination, match time and wins.
    haveMolotovDamage = pullFieldOptional(fields, "C_CSPlayerPawn.m_fMolotovDamageTime", molotovDamage);
    haveGunGameImmunity = pullFieldOptional(fields, "C_CSPlayerPawn.m_bGunGameImmunity", gunGameImmunity);
    haveSteamId = pullFieldOptional(fields, "CBasePlayerController.m_steamID", steamId);
    haveDominated = pullFieldOptional(fields, "CCSPlayerController.m_nPlayerDominated", dominated);
    haveDominatingMe = pullFieldOptional(fields, "CCSPlayerController.m_nPlayerDominatingMe", dominatingMe);
    haveGameStartTime = pullFieldOptional(fields, "C_CSGameRules.m_flGameStartTime", gameStartTime);
    haveCompetitiveWins = pullFieldOptional(fields, "CCSPlayerController.m_iCompetitiveWins", competitiveWins);
    // 1.43.0: optional fields — duck, buy menu, bomb zone, hostages and warmup end.
    havePawnFlags = pullFieldOptional(fields, "C_BaseEntity.m_fFlags", pawnFlags);
    haveBuyMenuOpen = pullFieldOptional(fields, "C_CSPlayerPawn.m_bIsBuyMenuOpen", buyMenuOpen);
    haveWhichBombZone = pullFieldOptional(fields, "C_CSPlayerPawn.m_nWhichBombZone", whichBombZone);
    haveHostagesRemaining = pullFieldOptional(fields, "C_CSGameRules.m_iHostagesRemaining", hostagesRemaining);
    haveMapHasRescueZone = pullFieldOptional(fields, "C_CSGameRules.m_bMapHasRescueZone", mapHasRescueZone);
    haveWarmupEnd = pullFieldOptional(fields, "C_CSGameRules.m_fWarmupPeriodEnd", warmupEnd);
    haveHostageState = pullFieldOptional(fields, "C_Hostage.m_nHostageState", hostageState);
    // 1.44.0: optional field — grenade and fire thrower.
    haveOwnerEntity = pullFieldOptional(fields, "C_BaseEntity.m_hOwnerEntity", ownerEntity);
    // 1.45.0: optional fields — hostage rescue zones, rescued flag and carrier.
    const bool haveRescueX =
        pullFieldOptional(fields, "C_CSPlayerResource.m_hostageRescueX", hostageRescueX);
    const bool haveRescueY =
        pullFieldOptional(fields, "C_CSPlayerResource.m_hostageRescueY", hostageRescueY);
    const bool haveRescueZ =
        pullFieldOptional(fields, "C_CSPlayerResource.m_hostageRescueZ", hostageRescueZ);
    haveRescueZones = haveRescueX && haveRescueY && haveRescueZ;
    haveHostageRescued = pullFieldOptional(fields, "C_Hostage.m_isRescued", hostageRescued);
    haveHostageGrabber = pullFieldOptional(fields, "C_Hostage.m_hHostageGrabber", hostageGrabber);
    if (!pull(rel, "model_state_bones", modelBonesRel, err) ||
        !pull(rel, "globalvars_curtime", globalVarsCurtime, err) ||
        !pull(rel, "controller_list_start", entityListStart, err) ||
        !pull(rel, "controller_stride", entityStride, err) ||
        !pull(rel, "entity_chunk_shift", entityChunkShift, err) ||
        !pull(rel, "entity_chunk_stride", entityChunkStride, err)) {
        return false;
    }

    // Handle index is masked to 15 bits before shifting; anything past that
    // still shifts legally but indexes chunks that can never be addressed.
    if (entityChunkShift > 15) {
        err = "offsets.json: entity_chunk_shift out of range (0..15)";
        return false;
    }
    // A chunk entry has to be large enough to hold a pointer; a tiny stride
    // would make every entity overlap the same slot.
    if (entityStride < 8 || entityStride > 4096 || entityChunkStride > 4096) {
        err = "offsets.json: entity stride out of range";
        return false;
    }

    generatedUtc = meta_string(doc, "generated_utc");
    source = meta_string(doc, "source");
    return true;
}

}  // namespace wraith
