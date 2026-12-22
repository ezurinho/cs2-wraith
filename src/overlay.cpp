#include "overlay.hpp"

// GDI+ headers expect objidl.h (IStream) to be visible first under
// WIN32_LEAN_AND_MEAN.
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <string>

#include "firing.hpp"

namespace wraith {
namespace {

using namespace Gdiplus;

constexpr UINT kMsgFrame = WM_APP + 1;
constexpr const wchar_t* kClassName = L"Cs2WraithOverlay";

const int kBoneLinks[][2] = {
    {1, 3},   {3, 4},   {4, 23},  {23, 6}, {6, 7},
    {6, 9},   {9, 10},  {10, 11},
    {6, 13},  {13, 14}, {14, 15},
    {1, 17},  {17, 18}, {18, 19},
    {1, 20},  {20, 21}, {21, 22},
};

Color to_color(const Rgba& c, uint8_t alpha = 255) {
    const uint8_t a = static_cast<uint8_t>((static_cast<unsigned>(c.a) * alpha) / 255u);
    return Color(a, c.r, c.g, c.b);
}

void fill_rect(Graphics& g, const SolidBrush& brush, float x, float y, float w, float h) {
    if (w <= 0.0f || h <= 0.0f) return;
    g.FillRectangle(&brush, x, y, w, h);
}

void stroke_rect(Graphics& g, const Pen& pen, float x, float y, float w, float h) {
    if (w <= 0.0f || h <= 0.0f) return;
    g.DrawRectangle(&pen, x, y, w, h);
}

void draw_corners(Graphics& g, const Pen& pen, float x, float y, float w, float h) {
    const float arm = std::clamp(std::min(w, h) * 0.24f, 5.0f, 18.0f);
    // top-left
    g.DrawLine(&pen, x, y, x + arm, y);
    g.DrawLine(&pen, x, y, x, y + arm);
    // top-right
    g.DrawLine(&pen, x + w - arm, y, x + w, y);
    g.DrawLine(&pen, x + w, y, x + w, y + arm);
    // bottom-left
    g.DrawLine(&pen, x, y + h, x + arm, y + h);
    g.DrawLine(&pen, x, y + h - arm, x, y + h);
    // bottom-right
    g.DrawLine(&pen, x + w - arm, y + h, x + w, y + h);
    g.DrawLine(&pen, x + w, y + h - arm, x + w, y + h);
}

void draw_text(Graphics& g, const wchar_t* text, const Font& font, const Rgba& color,
               float x, float y, float w, float h, StringAlignment align, uint8_t alpha = 255) {
    if (!text || text[0] == L'\0') return;
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(StringAlignmentNear);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush shadow(Color(190, 0, 0, 0));
    SolidBrush brush(to_color(color, alpha));
    RectF rect(x, y, w, h);
    g.DrawString(text, -1, &font, rect, &fmt, &shadow);
    rect.X += 1.0f;  // deliberate 1px shadow offset
    g.DrawString(text, -1, &font, rect, &fmt, &brush);
}

Rgba health_color(int health) {
    if (health > 60) return Rgba{86, 224, 122, 255};
    if (health > 30) return Rgba{255, 205, 74, 255};
    return Rgba{255, 74, 74, 255};
}

std::wstring widen_ascii(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        out.push_back(u < 128 ? static_cast<wchar_t>(u) : L'?');
    }
    return out;
}

void draw_player(Graphics& g, const Snapshot& snap, const Config& cfg, const PlayerEsp& p,
                bool firing,
                 float W, float H, const Font& name_font, const Font& small_font) {
    if (p.teammate && !cfg.show_team) return;
    if (!p.teammate && !cfg.show_enemies) return;

    const float dist = distance_3d(p.origin, snap.local_origin);
    if (dist > cfg.max_distance) return;

    Vec2 feet{};
    Vec2 eye{};
    if (!snap.view.world_to_screen(p.origin, W, H, feet)) return;
    if (!snap.view.world_to_screen(p.head, W, H, eye)) return;

    const float eye_to_feet = feet.y - eye.y;
    if (!(eye_to_feet > 4.0f) || eye_to_feet > H * 2.0f) return;

    // The eye sits below the crown; lift the top by ~10% of the eye-to-feet height.
    const float top = eye.y - eye_to_feet * 0.10f;
    const float bottom = feet.y;
    const float height = bottom - top;
    const float width = std::clamp(height * 0.42f, 8.0f, 220.0f);
    const float left = (eye.x + feet.x) * 0.5f - width * 0.5f;

    if (left > W + width || left + width < 0.0f || top > H + height || bottom < -height) return;

    Rgba color = p.teammate ? cfg.team_color : cfg.enemy_color;
    if (cfg.spotted_color && !p.teammate && p.spotted) {
        color = cfg.visible_color;
    }

    const Pen pen(to_color(color), 1.6f);
    const SolidBrush fill(to_color(color, 210));

    if (cfg.corner_box) {
        draw_corners(g, pen, left, top, width, height);
    } else if (cfg.box) {
        stroke_rect(g, pen, left, top, width, height);
    }

    if (cfg.health_bar) {
        const float bx = left - 5.0f;
        const float bh = height;
        const float by = top;
        SolidBrush bg(Color(150, 0, 0, 0));
        fill_rect(g, bg, bx, by, 3.0f, bh);
        const float frac = std::clamp(p.health / 100.0f, 0.0f, 1.0f);
        SolidBrush hb(to_color(health_color(p.health)));
        fill_rect(g, hb, bx, by + bh * (1.0f - frac), 3.0f, bh * frac);
    }

    if (cfg.armor_bar) {
        const float bx = left + width + 2.0f;
        SolidBrush bg(Color(150, 0, 0, 0));
        fill_rect(g, bg, bx, top, 3.0f, height);
        const float frac = std::clamp(p.armor / 100.0f, 0.0f, 1.0f);
        SolidBrush ab(Color(210, 240, 240, 240));
        fill_rect(g, ab, bx, top + height * (1.0f - frac), 3.0f, height * frac);
    }

    if (cfg.skeleton && p.has_bones) {
        const Pen bone_pen(to_color(color, 190), 1.5f);
        Vec2 pts[kBoneCount]{};
        bool ok[kBoneCount]{};
        for (int i = 0; i < kBoneCount; ++i) {
            ok[i] = snap.view.world_to_screen(p.bones[i], W, H, pts[i]);
        }
        for (const auto& link : kBoneLinks) {
            if (ok[link[0]] && ok[link[1]]) {
                g.DrawLine(&bone_pen, pts[link[0]].x, pts[link[0]].y, pts[link[1]].x, pts[link[1]].y);
            }
        }
    }

    if (cfg.snapline) {
        const Pen line(to_color(color, 150), 1.0f);
        g.DrawLine(&line, W * 0.5f, H, feet.x, feet.y);
    }

    const float text_w = std::max(width + 90.0f, 120.0f);
    const float text_x = (left + width * 0.5f) - text_w * 0.5f;

    if (cfg.name && p.name[0] != '\0') {
        wchar_t wname[48]{};
        MultiByteToWideChar(CP_UTF8, 0, p.name, -1, wname, 48);
        draw_text(g, wname, name_font, cfg.text_color, text_x, top - 17.0f, text_w, 16.0f,
                  StringAlignmentCenter);
    }

    std::wstring info;
    wchar_t part[64]{};
    if (cfg.weapon && p.weapon[0] != '\0') {
        if (p.clip >= 0) {
            swprintf(part, 64, L"%hs  %d", p.weapon, p.clip);
        } else {
            swprintf(part, 64, L"%hs", p.weapon);
        }
        info += part;
    }
    if (cfg.distance) {
        if (!info.empty()) info += L"  ";
        swprintf(part, 64, L"%.0fm", dist);
        info += part;
    }
    if (cfg.money) {
        if (!info.empty()) info += L"  ";
        swprintf(part, 64, L"$%d", p.money);
        info += part;
    }
    if (cfg.ping) {
        if (!info.empty()) info += L"  ";
        swprintf(part, 64, L"%dms", p.ping);
        info += part;
    }
    if (!info.empty()) {
        draw_text(g, info.c_str(), small_font, cfg.text_color, text_x, bottom + 1.0f, text_w, 15.0f,
                  StringAlignmentCenter);
    }
    // 1.1.0: status chips — a second row under the info line, drawn only for
    // the flags that are on. Empty for a clean, standing, unscoped player.
    if (cfg.status_flags) {
        std::wstring chips;
        if (p.flashed) chips += L"FLASH ";
        if (p.scoped) chips += L"SCOPED ";
        if (p.defusing) chips += L"DEFUSING ";
        if (!chips.empty()) {
            chips.pop_back();
            const Rgba chip_color{255, 190, 74, 255};
            draw_text(g, chips.c_str(), small_font, chip_color, text_x, bottom + 18.0f, text_w,
                      15.0f, StringAlignmentCenter);
        }
    }
    // 1.1.0: firing dot at the box top — lit while shots_fired keeps rising.
    if (firing) {
        SolidBrush dot(Color(230, 255, 120, 60));
        g.FillEllipse(&dot, left + width * 0.5f - 3.0f, top - 8.0f, 6.0f, 6.0f);
    }
}

}  // namespace

Overlay::~Overlay() {
    destroy();
}

bool Overlay::create(HINSTANCE instance, const Config& cfg, std::string& err) {
    if (hwnd_) return true;

    GdiplusStartupInput input;
    if (GdiplusStartup(&token_, &input, nullptr) != Ok) {
        err = "GdiplusStartup failed";
        return false;
    }
    gdiplus_ready_ = true;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Overlay::wnd_proc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        err = "RegisterClassEx failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kClassName, L"cs2-wraith", WS_POPUP, x, y, w, h, nullptr, nullptr, instance, this);
    if (!hwnd_) {
        err = "CreateWindowEx failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_ = cfg;
        status_ = L"cs2-wraith · waiting for cs2.exe";
        status_color_ = Rgba{255, 205, 74, 220};
    }

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return true;
}

void Overlay::destroy() {
    release_surface();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (gdiplus_ready_) {
        GdiplusShutdown(token_);
        gdiplus_ready_ = false;
    }
}

void Overlay::release_surface() {
    if (mem_dc_ && old_bmp_) {
        SelectObject(mem_dc_, old_bmp_);
        old_bmp_ = nullptr;
    }
    if (dib_) {
        DeleteObject(dib_);
        dib_ = nullptr;
    }
    if (mem_dc_) {
        DeleteDC(mem_dc_);
        mem_dc_ = nullptr;
    }
    dib_bits_ = nullptr;
    surface_w_ = 0;
    surface_h_ = 0;
}

bool Overlay::ensure_surface(int width, int height) {
    if (width <= 0 || height <= 0) return false;
    if (surface_w_ == width && surface_h_ == height && dib_) return true;
    release_surface();

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        return false;
    }
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) {
        DeleteObject(dib);
        return false;
    }
    HGDIOBJ old = SelectObject(dc, dib);
    mem_dc_ = dc;
    dib_ = dib;
    dib_bits_ = bits;
    old_bmp_ = old;
    surface_w_ = width;
    surface_h_ = height;
    return true;
}

void Overlay::submit(const Snapshot& frame) {
    if (!hwnd_) return;
    bool post = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        // 1.1.0: a rising shots_fired marks the player as firing this frame;
        // the dot drops when the count stops moving or resets. The flag rides
        // the snapshot copy so render() never touches the tracking state, and
        // a rising transition stays latched until a rendered frame consumes it.
        frame_ = frame;
        firing_.update(frame_);
        // render_fps: coalesce frames instead of posting one message per read.
        const auto now = std::chrono::steady_clock::now();
        const int fps = std::clamp(cfg_.render_fps, 1, 1000);
        const auto interval = std::chrono::microseconds(1000000 / fps);
        if (now - last_post_ >= interval) {
            last_post_ = now;
            post = true;
        }
    }
    if (post) PostMessageW(hwnd_, kMsgFrame, 0, 0);
}

void Overlay::set_status(const std::wstring& text, Rgba color) {
    std::lock_guard<std::mutex> lock(mu_);
    status_ = text;
    status_color_ = color;
}

bool Overlay::pump() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return true;
}

void Overlay::request_quit() {
    if (hwnd_) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

void Overlay::toggle_enabled() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_.enabled = !cfg_.enabled;
    }
    if (hwnd_) PostMessageW(hwnd_, kMsgFrame, 0, 0);
}

Config Overlay::config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return cfg_;
}

void Overlay::set_config(const Config& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    cfg_ = cfg;
}

bool Overlay::enabled() const {
    std::lock_guard<std::mutex> lock(mu_);
    return cfg_.enabled;
}

LRESULT CALLBACK Overlay::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    auto* self = reinterpret_cast<Overlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->handle_message(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Overlay::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case kMsgFrame:
            render();
            return 0;
        case WM_DISPLAYCHANGE: {
            const int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
            const int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            const int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
            SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            release_surface();
            render();
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

void Overlay::render() {
    if (!hwnd_) return;

    Snapshot snap;
    Config cfg;
    std::wstring status;
    Rgba status_color;
    {
        std::lock_guard<std::mutex> lock(mu_);
        snap = frame_;
        cfg = cfg_;
        status = status_;
        status_color = status_color_;
        // The latch clears only now that a frame carrying the flag is drawn;
        // submits between PostMessage and this copy keep the transition alive.
        firing_.consume();
    }

    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (!ensure_surface(width, height)) return;

    // The game's view matrix maps to its own viewport, not the whole virtual
    // desktop. Assume a fullscreen game on the primary monitor (whose origin
    // is (0,0) in virtual-screen coordinates) and translate the canvas so
    // drawing coordinates stay in that space while the surface still covers
    // every monitor.
    const int primary_w = GetSystemMetrics(SM_CXSCREEN);
    const int primary_h = GetSystemMetrics(SM_CYSCREEN);
    const float W = static_cast<float>(primary_w > 0 ? primary_w : width);
    const float H = static_cast<float>(primary_h > 0 ? primary_h : height);

    {
        // PixelFormat32bppPARGB makes GDI+ write premultiplied pixels, which
        // is exactly what UpdateLayeredWindow(ULW_ALPHA) expects.
        Bitmap canvas(surface_w_, surface_h_, surface_w_ * 4, PixelFormat32bppPARGB,
                      static_cast<BYTE*>(dib_bits_));
        Graphics g(&canvas);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.Clear(Color(0, 0, 0, 0));
        g.TranslateTransform(-static_cast<float>(vx), -static_cast<float>(vy));

        Font name_font(L"Segoe UI", 12.0f, FontStyleBold, UnitPixel);
        Font small_font(L"Segoe UI", 10.5f, FontStyleBold, UnitPixel);
        Font header_font(L"Segoe UI", 11.0f, FontStyleBold, UnitPixel);

        if (snap.in_game && cfg.enabled) {
            for (int i = 0; i < snap.player_count; ++i) {
                draw_player(g, snap, cfg, snap.players[i], cfg.firing_dot && snap.players[i].firing,
                            W, H, name_font, small_font);
            }

            if (cfg.bomb && snap.bomb.valid) {
                wchar_t bomb_text[96]{};
                const float left_s = snap.bomb.blow_time - snap.curtime;
                if (snap.bomb.being_defused) {
                    swprintf(bomb_text, 96, L"DEFUSING  %.1fs", std::max(0.0f, snap.bomb.defuse_countdown - snap.curtime));
                } else {
                    const wchar_t* site = snap.bomb.site == 1 ? L"B" : L"A";
                    swprintf(bomb_text, 96, L"C4  SITE %ls  %.1fs", site, std::max(0.0f, left_s));
                }
                const Rgba bomb_color = snap.bomb.being_defused ? Rgba{110, 200, 255, 255} : Rgba{255, 80, 80, 255};
                draw_text(g, bomb_text, name_font, bomb_color, W * 0.5f - 150.0f, 44.0f, 300.0f, 24.0f,
                          StringAlignmentCenter);
            }
        }

        // Header: tiny, always present so the state is obvious without a menu.
        std::wstring header = L"cs2-wraith  ·  ";
        header += cfg.enabled ? L"ON" : L"OFF";
        if (snap.in_game) {
            header += L"  ·  in match";
        }
        header += L"  ·  " + widen_ascii(cfg.toggle_key) + L" toggle  " +
                  widen_ascii(cfg.reload_key) + L" reload  " + widen_ascii(cfg.exit_key) + L" exit";
        if (!status.empty()) {
            header += L"  ·  ";
            header += status;
        }
        draw_text(g, header.c_str(), header_font, status_color, 14.0f, 10.0f, W - 28.0f, 18.0f,
                  StringAlignmentNear);
    }

    POINT dst{vx, vy};
    SIZE size{surface_w_, surface_h_};
    POINT src{0, 0};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd_, nullptr, &dst, &size, mem_dc_, &src, 0, &blend, ULW_ALPHA);
}

}  // namespace wraith
