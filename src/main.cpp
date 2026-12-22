#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <string>
#include <thread>

#include "config.hpp"
#include "entities.hpp"
#include "offsets.hpp"
#include "overlay.hpp"
#include "process.hpp"
#include "update.hpp"

namespace {

using namespace wraith;

struct Options {
    std::filesystem::path offsets;
    std::filesystem::path config;
    bool show_version = false;
    bool apply_update = false;
    std::filesystem::path apply_dir;
    unsigned long wait_pid = 0;
    bool restart = false;
};

std::filesystem::path exe_dir() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n == MAX_PATH) return std::filesystem::current_path();
    return std::filesystem::path(buf).parent_path();
}

Options parse_args(int argc, wchar_t** argv) {
    Options opt;
    opt.offsets = exe_dir() / "offsets.json";
    opt.config = exe_dir() / "config.json";
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--offsets" && i + 1 < argc) {
            opt.offsets = argv[++i];
        } else if (a == L"--config" && i + 1 < argc) {
            opt.config = argv[++i];
        } else if (a == L"--version") {
            opt.show_version = true;
        } else if (a == L"--apply-update") {
            opt.apply_update = true;
        } else if (a == L"--exe-dir" && i + 1 < argc) {
            opt.apply_dir = argv[++i];
        } else if (a == L"--wait-pid" && i + 1 < argc) {
            opt.wait_pid = static_cast<unsigned long>(wcstoul(argv[++i], nullptr, 10));
        } else if (a == L"--restart") {
            opt.restart = true;
        }
    }
    return opt;
}

void show_error(const std::wstring& title, const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
}

struct Shared {
    std::atomic<bool> running{true};
    std::atomic<bool> reload{false};
};

void reader_thread(Shared* shared, Overlay* overlay, std::filesystem::path offsets_path, int reader_hz) {
    Offsets off;
    std::string err;
    if (!off.load(offsets_path, err)) {
        overlay->set_status(L"offsets error: " + std::wstring(err.begin(), err.end()),
                            Rgba{255, 80, 80, 230});
        return;
    }

    const int hz = std::clamp(reader_hz, 1, 1000);
    const auto period = std::chrono::microseconds(1000000 / hz);
    auto next_tick = std::chrono::steady_clock::now();

    Process proc;
    bool process_ok = false;
    bool client_ok = false;
    uintptr_t client = 0;

    while (shared->running.load()) {
        if (shared->reload.exchange(false)) {
            std::string rel_err;
            Offsets fresh;
            if (fresh.load(offsets_path, rel_err)) {
                off = fresh;
            }
            proc.close();
            process_ok = false;
            client_ok = false;
        }

        if (!process_ok) {
            std::string open_err;
            if (!proc.open(L"cs2.exe", open_err)) {
                overlay->set_status(L"waiting for cs2.exe", Rgba{255, 205, 74, 220});
                overlay->submit(Snapshot{});
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            process_ok = true;
            client_ok = false;
        }

        if (!proc.alive()) {
            proc.close();
            process_ok = false;
            overlay->submit(Snapshot{});
            continue;
        }

        if (!client_ok) {
            client = proc.module_base(L"client.dll");
            if (client == 0) {
                overlay->set_status(L"waiting for client.dll", Rgba{255, 205, 74, 220});
                overlay->submit(Snapshot{});
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }
            client_ok = true;
        }

        Snapshot snap;
        if (read_frame(proc, client, off, snap)) {
            overlay->set_status(L"", Rgba{120, 235, 160, 225});
        } else {
            Snapshot empty;
            snap = empty;
            overlay->set_status(L"not in match", Rgba{255, 205, 74, 220});
        }
        overlay->submit(snap);
        // Deadline-based cadence: read+submit time counts toward the period,
        // and a slow iteration resyncs instead of bursting to catch up.
        next_tick += period;
        const auto now = std::chrono::steady_clock::now();
        if (next_tick > now) {
            std::this_thread::sleep_for(next_tick - now);
        } else {
            next_tick = now;
        }
    }
    proc.close();
}

// 1.3.0: check GitHub in the background, stage a verified update and show a
// note in the header. Nothing blocks the overlay and nothing pops up.
void update_thread(Shared* shared, Overlay* overlay, std::filesystem::path dir) {
    auto wait_ms = [&](long long total_ms) {
        for (long long waited = 0; waited < total_ms && shared->running.load(); waited += 250) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    };
    wait_ms(5000);
    while (shared->running.load()) {
        UpdateOptions uopt;
        uopt.exe_dir = dir;
        const UpdateResult res = check_and_stage(uopt);
        if (res.state == UpdateResult::State::Staged) {
            append_update_log(dir, "staged " + res.version);
            const std::wstring ver(res.version.begin(), res.version.end());
            overlay->set_update_note(L"update " + ver + L" ready", true);
            return;
        }
        if (res.state == UpdateResult::State::Failed) {
            append_update_log(dir, "check failed: " + res.message);
        }
        wait_ms(6LL * 60 * 60 * 1000);
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    const Options opt = parse_args(__argc, __wargv);

    if (opt.show_version) {
        std::printf("cs2-wraith %s\n", kWraithVersion);
        std::fflush(stdout);
        return 0;
    }
    if (opt.apply_update) {
        ApplyOptions apply;
        apply.exe_dir = opt.apply_dir.empty() ? exe_dir() : opt.apply_dir;
        apply.wait_pid = opt.wait_pid;
        apply.restart = opt.restart;
        return run_apply_update(apply);
    }

    const std::filesystem::path dir = exe_dir();
    // A staged update installs itself before anything else starts.
    if (staged_update_ready(dir)) {
        std::string uerr;
        if (spawn_apply_helper(dir, uerr)) return 0;
        append_update_log(dir, "helper start failed: " + uerr);
    }

    Config cfg;
    std::string err;
    if (!cfg.load_or_create(opt.config, err)) {
        show_error(L"cs2-wraith", L"config error: " + std::wstring(err.begin(), err.end()));
        return 1;
    }

    Offsets check_off;
    if (!check_off.load(opt.offsets, err)) {
        show_error(L"cs2-wraith", L"offsets error: " + std::wstring(err.begin(), err.end()) +
                                      L"\nRun: python tools/update_offsets.py");
        return 1;
    }

    Overlay overlay;
    if (!overlay.create(instance, cfg, err)) {
        show_error(L"cs2-wraith", L"overlay error: " + std::wstring(err.begin(), err.end()));
        return 1;
    }

    Shared shared;
    timeBeginPeriod(1);
    std::thread reader(&reader_thread, &shared, &overlay, opt.offsets, cfg.reader_hz);
    std::thread updater;
    if (cfg.auto_update) {
        updater = std::thread(&update_thread, &shared, &overlay, dir);
    }

    const uint32_t toggle_vk = vk_from_name(cfg.toggle_key);
    const uint32_t reload_vk = vk_from_name(cfg.reload_key);
    const uint32_t exit_vk = vk_from_name(cfg.exit_key);
    const uint32_t update_vk = vk_from_name(cfg.update_key);

    bool prev_toggle = false;
    bool prev_reload = false;
    bool prev_exit = false;
    bool prev_update = false;

    while (overlay.pump()) {
        const bool t_down = toggle_vk && (GetAsyncKeyState(static_cast<int>(toggle_vk)) & 0x8000) != 0;
        const bool r_down = reload_vk && (GetAsyncKeyState(static_cast<int>(reload_vk)) & 0x8000) != 0;
        const bool e_down = exit_vk && (GetAsyncKeyState(static_cast<int>(exit_vk)) & 0x8000) != 0;
        const bool u_down = update_vk && (GetAsyncKeyState(static_cast<int>(update_vk)) & 0x8000) != 0;

        if (t_down && !prev_toggle) {
            overlay.toggle_enabled();
        }
        if (r_down && !prev_reload) {
            shared.reload.store(true);
        }
        if (e_down && !prev_exit) {
            overlay.request_quit();
        }
        if (u_down && !prev_update && overlay.update_ready()) {
            std::string uerr;
            if (spawn_apply_helper(dir, uerr)) {
                overlay.request_quit();
            } else {
                append_update_log(dir, "helper start failed: " + uerr);
            }
        }
        prev_toggle = t_down;
        prev_reload = r_down;
        prev_exit = e_down;
        prev_update = u_down;

        Sleep(10);
    }

    shared.running.store(false);
    if (updater.joinable()) updater.join();
    if (reader.joinable()) reader.join();
    timeEndPeriod(1);
    overlay.destroy();
    return 0;
}
