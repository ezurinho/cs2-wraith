#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "config.hpp"
#include "math.hpp"
#include "offsets.hpp"

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool cond, const char* what) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

}  // namespace

int main(int argc, char** argv) {
    using namespace wraith;

    const std::filesystem::path arg = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::current_path();
    std::error_code ec;
    const auto offsets_path = std::filesystem::is_directory(arg, ec) ? arg / "offsets.json" : arg;
    const auto tmp_dir = std::filesystem::temp_directory_path() / "cs2-wraith-selftest";
    std::filesystem::create_directories(tmp_dir, ec);

    // ---- offsets.json ----
    Offsets off;
    std::string err;
    const bool offsets_loaded = off.load(offsets_path, err);
    check(offsets_loaded, ("offsets.json loads: " + err).c_str());
    check(off.dwEntityList > 0x1000000u && off.dwEntityList < 0x8000000u, "dwEntityList in sane range");
    check(off.dwLocalPlayerPawn > 0x1000000u && off.dwLocalPlayerPawn < 0x8000000u, "dwLocalPlayerPawn sane");
    check(off.dwViewMatrix > 0x1000000u && off.dwViewMatrix < 0x8000000u, "dwViewMatrix sane");
    check(off.pawnSceneNode == 0x330u, "C_CSPlayerPawn.m_pGameSceneNode is 0x330");
    check(off.sceneOrigin == 0xC8u, "CGameSceneNode.m_vecAbsOrigin is 0xC8");
    check(off.skeletonModelState > 0 && off.modelBonesRel == 0x80u, "bone array relative offset is 0x80");
    check(off.entityChunkShift == 9u && off.entityStride == 0x70u, "entity list stride/shift");
    check(off.controllerPawn > 0 && off.pawnHealth > 0 && off.weaponClip > 0, "core fields present");
    // 1.1.0: the optional fields must load from the current dump (they ride
    // the real offsets.json), or the generator dropped them.
    check(off.havePawnFlash && off.pawnFlashDuration > 0, "flash duration offset present");
    check(off.havePawnScoped && off.pawnScoped > 0, "scoped offset present");
    check(off.havePawnShots && off.pawnShotsFired > 0, "shots fired offset present");
    // An offsets file without the optional fields still loads, features off.
    {
        std::ifstream src(offsets_path);
        std::stringstream body;
        body << src.rdbuf();
        std::string text = body.str();
        // strip the flash field line
        const std::size_t at = text.find("C_CSPlayerPawnBase.m_flFlashDuration");
        if (at != std::string::npos) {
            const std::size_t line_end = text.find('\n', at);
            const std::size_t line_start = text.rfind('\n', at);
            text.erase(line_start, line_end - line_start);
            const auto stripped = tmp_dir / "no-flash-offsets.json";
            std::ofstream(stripped) << text;
            Offsets softer;
            std::string soft_err;
            check(softer.load(stripped, soft_err) && !softer.havePawnFlash,
                  "missing optional field loads with feature off");
        }
    }

    // Missing/malformed offsets must fail closed.
    {
        Offsets bad;
        check(!bad.load(tmp_dir / "does-not-exist.json", err), "missing offsets fails");
        const auto bad_json = tmp_dir / "bad-offsets.json";
        std::ofstream(bad_json) << "{ not json";
        check(!bad.load(bad_json, err), "malformed offsets fails");
        check(bad.load(bad_json, err) == false && err.find("parse error") != std::string::npos,
              "malformed offsets reports parse error");
        std::ofstream(tmp_dir / "partial-offsets.json") << "{\"client\":{},\"fields\":{},\"relative\":{}}";
        check(!bad.load(tmp_dir / "partial-offsets.json", err), "empty offsets fails");
        std::ofstream(tmp_dir / "array-offsets.json") << "[]";
        check(!bad.load(tmp_dir / "array-offsets.json", err), "non-object offsets root fails");

        // Structural mutations of a real dump, each refused with a diagnostic.
        std::ifstream base_in(offsets_path, std::ios::binary);
        nlohmann::json base;
        base_in >> base;
        auto write_variant = [&](const char* name, const nlohmann::json& doc) {
            const auto p = tmp_dir / name;
            std::ofstream(p) << doc.dump();
            return p;
        };
        {
            nlohmann::json doc = base;
            doc["client"]["dwEntityList"] = -1;
            check(!bad.load(write_variant("neg-offsets.json", doc), err), "negative offset rejected");
        }
        {
            nlohmann::json doc = base;
            doc["client"]["dwEntityList"] = 12.5;
            check(!bad.load(write_variant("float-offsets.json", doc), err), "fractional offset rejected");
        }
        {
            nlohmann::json doc = base;
            doc["client"] = nlohmann::json::array();
            check(!bad.load(write_variant("array-client.json", doc), err), "non-object client section rejected");
        }
        {
            nlohmann::json doc = base;
            doc["relative"]["entity_chunk_shift"] = 32;
            check(!bad.load(write_variant("shift-offsets.json", doc), err), "oversized chunk shift rejected");
        }
        {
            nlohmann::json doc = base;
            doc["relative"]["controller_stride"] = 4;
            check(!bad.load(write_variant("stride-offsets.json", doc), err), "tiny controller stride rejected");
        }
        {
            // Non-string metadata used to throw out of load(); it must stay diagnostic-only.
            nlohmann::json doc = base;
            doc["generated_utc"] = 12345;
            doc["source"] = nlohmann::json::object();
            Offsets meta;
            const bool ok = meta.load(write_variant("meta-offsets.json", doc), err);
            check(ok, ("non-string metadata still loads: " + err).c_str());
            check(ok && meta.generatedUtc == "unknown" && meta.source == "unknown",
                  "non-string metadata replaced with unknown");
        }
        {
            nlohmann::json doc = base;
            doc["fields"]["C_CSPlayerPawn.m_iHealth"] = 0;
            check(!bad.load(write_variant("zero-field.json", doc), err), "zero field rejected");
        }
        {
            const auto huge = tmp_dir / "huge-offsets.json";
            std::ofstream(huge) << std::string((1u << 20) + 16, ' ');
            check(!bad.load(huge, err) && err.find("too large") != std::string::npos,
                  "oversized offsets rejected before parse");
        }
    }

    // ---- world to screen ----
    {
        ViewMatrix identity{};
        identity.m[0] = identity.m[5] = identity.m[10] = identity.m[15] = 1.0f;
        Vec2 out{};
        check(identity.world_to_screen(Vec3{0, 0, 0}, 1920, 1080, out) && out.x == 960.0f && out.y == 540.0f,
              "origin projects to screen center");
        // +Y in clip space is up, so a point at y=+1 draws above center.
        check(identity.world_to_screen(Vec3{0, 1, 0}, 1920, 1080, out) && out.y == 0.0f,
              "positive clip Y maps upward on screen");
        ViewMatrix depth{};
        depth.m[0] = depth.m[5] = 1.0f;
        depth.m[14] = 1.0f;  // w = z
        check(!depth.world_to_screen(Vec3{0, 0, -5}, 1920, 1080, out), "negative w rejected");
        check(depth.world_to_screen(Vec3{0, 0, 5}, 1920, 1080, out), "positive w accepted");
        ViewMatrix zero{};
        check(!zero.world_to_screen(Vec3{0, 0, 0}, 1920, 1080, out), "zero matrix fails closed");
    }

    // ---- color parsing ----
    {
        Rgba c;
        check(parse_color("#FF8040", c) && c.r == 255 && c.g == 128 && c.b == 64 && c.a == 255, "hex rgb");
        check(parse_color("#11223344", c) && c.a == 0x44, "hex rgba");
        check(!parse_color("FF8040", c), "missing # rejected");
        check(!parse_color("#FFF", c), "short hex rejected");
        check(!parse_color("#GG8040", c), "non-hex rejected");
    }

    // ---- key names ----
    check(vk_from_name("F8") == 0x77, "F8 maps to VK_F8");
    check(vk_from_name("insert") == 0x2D, "case-insensitive INSERT");
    check(vk_from_name("END") == 0x23, "END key");
    check(vk_from_name("NOPE") == 0, "unknown key is 0");

    // ---- config round trip ----
    {
        Config cfg;
        cfg.enabled = false;
        cfg.box = true;
        cfg.corner_box = false;
        cfg.max_distance = 1500.0f;
        cfg.toggle_key = "F7";
        cfg.enemy_color = Rgba{1, 2, 3, 200};
        const auto cfg_path = tmp_dir / "config.json";
        std::string cerr;
        const bool saved = cfg.save(cfg_path, cerr);
        check(saved, ("config saves: " + cerr).c_str());

        Config loaded;
        loaded.enemy_color = Rgba{9, 9, 9, 255};
        loaded.max_distance = 42.0f;
        const bool config_loaded = loaded.load(cfg_path, cerr);
        check(config_loaded, ("config loads: " + cerr).c_str());
        check(!loaded.enabled && loaded.box && !loaded.corner_box, "bool fields round-trip");
        check(loaded.max_distance == 1500.0f, "max_distance round-trips");
        check(loaded.toggle_key == "F7", "key round-trips");
        check(loaded.enemy_color.r == 1 && loaded.enemy_color.g == 2 && loaded.enemy_color.b == 3 &&
                  loaded.enemy_color.a == 200,
              "color round-trips with alpha");

        // Malformed value rejects the whole file.
        const auto bad_cfg = tmp_dir / "bad-config.json";
        std::ofstream(bad_cfg) << "{\"max_distance\": 5}";
        Config refused;
        check(!refused.load(bad_cfg, cerr), "out-of-range max_distance rejected");
        std::ofstream(tmp_dir / "bad-config2.json") << "{\"toggle_key\": \"NOTAKEY\"}";
        check(!refused.load(tmp_dir / "bad-config2.json", cerr), "unknown key rejected");
        std::ofstream(tmp_dir / "bad-config3.json") << "{\"enemy_color\": \"red\"}";
        check(!refused.load(tmp_dir / "bad-config3.json", cerr), "bad color rejected");
        std::ofstream(tmp_dir / "bad-config4.json") << "{\"reader_hz\": \"fast\"}";
        check(!refused.load(tmp_dir / "bad-config4.json", cerr), "non-int hz rejected");
        std::ofstream(tmp_dir / "bad-config5.json") << "[1, 2, 3]";
        check(!refused.load(tmp_dir / "bad-config5.json", cerr), "non-object config root rejected");
        std::ofstream(tmp_dir / "bad-config6.json") << "{\"render_fps\": 29}";
        check(!refused.load(tmp_dir / "bad-config6.json", cerr), "render_fps below 30 rejected");
        std::ofstream(tmp_dir / "bad-config7.json") << "{\"enabled\": 1}";
        check(!refused.load(tmp_dir / "bad-config7.json", cerr), "integer for bool rejected");
        std::ofstream(tmp_dir / "bad-config8.json") << "{\"max_distance\": 10001}";
        check(!refused.load(tmp_dir / "bad-config8.json", cerr), "max_distance above 10000 rejected");
        {
            const auto huge_cfg = tmp_dir / "huge-config.json";
            std::ofstream(huge_cfg) << std::string((1u << 20) + 16, ' ');
            check(!refused.load(huge_cfg, cerr) && cerr.find("too large") != std::string::npos,
                  "oversized config rejected before parse");
        }

        const auto missing_cfg = tmp_dir / "created-config.json";
        std::filesystem::remove(missing_cfg, ec);
        Config fresh;
        check(fresh.load_or_create(missing_cfg, cerr) && std::filesystem::exists(missing_cfg),
              "missing config gets created with defaults");

        const auto nested_cfg = tmp_dir / "nested" / "dir" / "config.json";
        std::filesystem::remove_all(tmp_dir / "nested", ec);
        std::string nerr;
        check(fresh.save(nested_cfg, nerr) && std::filesystem::exists(nested_cfg),
              ("save creates missing parent directories: " + nerr).c_str());
    }

    std::filesystem::remove_all(tmp_dir, ec);
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
