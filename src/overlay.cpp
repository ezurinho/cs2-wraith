#include "overlay.hpp"

// GDI+ headers expect objidl.h (IStream) to be visible first under
// WIN32_LEAN_AND_MEAN.
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <chrono>
#include <string>

#include "esp_render.hpp"
#include "window_track.hpp"

namespace wraith {
namespace {

using namespace Gdiplus;

constexpr UINT kMsgFrame = WM_APP + 1;
constexpr const wchar_t* kClassName = L"Cs2WraithOverlay";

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
    fonts_ = std::make_unique<RenderFonts>();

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
        status_ = L"waiting for cs2.exe";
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
    fonts_.reset();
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
        const auto now_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count();
        post = pacer_.due(now_us, cfg_.render_fps);
    }
    if (post) PostMessageW(hwnd_, kMsgFrame, 0, 0);
}

void Overlay::set_status(const std::wstring& text, Rgba color) {
    std::lock_guard<std::mutex> lock(mu_);
    status_ = text;
    status_color_ = color;
}

void Overlay::set_update_note(const std::wstring& text, bool ready) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        update_note_ = text;
        update_ready_.store(ready);
    }
    if (hwnd_) PostMessageW(hwnd_, kMsgFrame, 0, 0);
}

void Overlay::set_config_note(const std::wstring& text) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        config_note_ = text;
    }
    if (hwnd_) PostMessageW(hwnd_, kMsgFrame, 0, 0);
}

void Overlay::set_agent_line(const std::wstring& text) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        agent_line_ = text;
    }
    if (hwnd_) PostMessageW(hwnd_, kMsgFrame, 0, 0);
}

void Overlay::set_toast(const std::wstring& text, Rgba color, int duration_ms) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count();
        toast_.show(text, color, now_ms, duration_ms);
    }
    if (hwnd_) PostMessageW(hwnd_, kMsgFrame, 0, 0);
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

bool Overlay::toggle_mode() {
    bool advanced = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_.advanced_ui = !cfg_.advanced_ui;
        advanced = cfg_.advanced_ui;
    }
    if (hwnd_) PostMessageW(hwnd_, kMsgFrame, 0, 0);
    return advanced;
}

Config Overlay::config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return cfg_;
}

void Overlay::set_config(const Config& cfg) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        cfg_ = cfg;
    }
    if (hwnd_) PostMessageW(hwnd_, kMsgFrame, 0, 0);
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
        case WM_DPICHANGED:
        case WM_DISPLAYCHANGE: {
            const int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
            const int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
            const int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
            SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            release_surface();
            anim_.reset();
            last_render_ = {};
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

    const auto now = std::chrono::steady_clock::now();
    const int64_t now_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();

    Snapshot snap;
    Config cfg;
    std::wstring status;
    Rgba status_color;
    std::wstring update_note;
    std::wstring config_note;
    std::wstring agent_line;
    std::wstring toast_text;
    Rgba toast_color{255, 255, 255, 235};
    bool update_ready = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        snap = frame_;
        cfg = cfg_;
        status = status_;
        status_color = status_color_;
        update_note = update_note_;
        config_note = config_note_;
        agent_line = agent_line_;
        update_ready = update_ready_.load();
        if (toast_.active(now_ms)) {
            toast_text = toast_.text;
            toast_color = toast_.color;
        } else if (!toast_.text.empty()) {
            toast_.clear();
        }
        // The latch clears only now that a frame carrying the flag is drawn;
        // submits between PostMessage and this copy keep the transition alive.
        firing_.consume();
    }

    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (!fonts_ || !ensure_surface(width, height)) return;

    // The game's view matrix maps to the CS2 client area, not the whole
    // virtual desktop. Follow the game window when it is known (windowed,
    // borderless or any monitor); fall back to the primary monitor. The
    // surface still covers every monitor, so move the drawing origin to the
    // game view inside it.
    const int primary_w = GetSystemMetrics(SM_CXSCREEN);
    const int primary_h = GetSystemMetrics(SM_CYSCREEN);
    const Viewport vp = choose_viewport(snap.window, primary_w, primary_h);
    const float W = static_cast<float>(vp.w);
    const float H = static_cast<float>(vp.h);
    const float scale = ui_scale(H);

    float dt = 0.0f;
    if (last_render_.time_since_epoch().count() != 0) {
        dt = std::chrono::duration<float>(now - last_render_).count();
    }
    last_render_ = now;
    dt = std::clamp(dt, 0.0f, 0.1f);
    if (dt > 0.0f) {
        const float inst = 1.0f / dt;
        fps_ = fps_ <= 0.0f ? inst : fps_ + (inst - fps_) * 0.12f;
    }

    {
        // PixelFormat32bppPARGB makes GDI+ write premultiplied pixels, which
        // is exactly what UpdateLayeredWindow(ULW_ALPHA) expects.
        Bitmap canvas(surface_w_, surface_h_, surface_w_ * 4, PixelFormat32bppPARGB,
                      static_cast<BYTE*>(dib_bits_));
        Graphics g(&canvas);
        g.Clear(Color(0, 0, 0, 0));
        g.TranslateTransform(static_cast<float>(vp.x - vx), static_cast<float>(vp.y - vy));
        g.ScaleTransform(scale, scale);

        RenderOptions opt;
        opt.width = W / scale;
        opt.height = H / scale;
        opt.dt = dt;
        opt.draw_header = true;
        opt.status = status;
        opt.status_color = status_color;
        if (!config_note.empty()) {
            opt.update_note = config_note;
            opt.note_color = Rgba{255, 107, 94, 235};
        } else if (!toast_text.empty()) {
            opt.update_note = toast_text;
            opt.note_color = toast_color;
        } else {
            opt.update_note = update_note;
            opt.note_color = Rgba{111, 211, 255, 235};
        }
        opt.update_ready = update_ready;
        opt.fps = fps_;
        opt.agent_line = agent_line;
        render_scene(g, snap, effective_config(cfg), anim_, opt, *fonts_);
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
