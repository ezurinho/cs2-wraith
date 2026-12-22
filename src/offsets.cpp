#include "offsets.hpp"

#include <fstream>
#include <nlohmann/json.hpp>

namespace wraith {
namespace {

using json = nlohmann::json;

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
    if (!doc.is_object() || !doc.contains("client") || !doc.contains("fields") || !doc.contains("relative")) {
        err = "offsets.json: expected client/fields/relative objects";
        return false;
    }

    const json& client = doc["client"];
    const json& fields = doc["fields"];
    const json& rel = doc["relative"];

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

    if (!pull(rel, "model_state_bones", modelBonesRel, err) ||
        !pull(rel, "globalvars_curtime", globalVarsCurtime, err) ||
        !pull(rel, "controller_list_start", entityListStart, err) ||
        !pull(rel, "controller_stride", entityStride, err) ||
        !pull(rel, "entity_chunk_shift", entityChunkShift, err) ||
        !pull(rel, "entity_chunk_stride", entityChunkStride, err)) {
        return false;
    }

    generatedUtc = doc.value("generated_utc", std::string("unknown"));
    source = doc.value("source", std::string("unknown"));
    return true;
}

}  // namespace wraith
