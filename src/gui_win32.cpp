#include "gui.h"

#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <mutex>
#include <new>
#include <string>

namespace anachronaut {
namespace {

constexpr wchar_t window_class_name[] = L"AnachronautPlayerWindow";
constexpr UINT_PTR refresh_timer_id = 1;
constexpr double track_x = 190.0;
constexpr double track_width = 430.0;
constexpr double row_y[4] = {174.0, 224.0, 324.0, 374.0};
constexpr double track_height = 42.0;
constexpr double standard_fader_height = 30.0;
constexpr double loop_x = track_x;
constexpr double loop_y = 274.0;
constexpr double loop_width = track_width;
constexpr double loop_height = standard_fader_height;
constexpr double loop_gap = 6.0;
constexpr double loop_button_width = (loop_width - 2.0 * loop_gap) / 3.0;
constexpr double latch_x = 528.0;
constexpr double latch_y = 92.0;
constexpr double latch_right = 664.0;
constexpr double latch_bottom = 126.0;
constexpr double velocity_x = 672.0;
constexpr double velocity_y = 92.0;
constexpr double velocity_right = 808.0;
constexpr double velocity_bottom = 126.0;
constexpr double panel_frame_left = 24.0;
constexpr double panel_frame_right = 816.0;
constexpr double header_frame_top = 6.0;
constexpr double header_frame_bottom = 138.0;
constexpr double settings_frame_top = 162.0;
constexpr double settings_frame_bottom = 428.0;
constexpr double keyboard_frame_top = 452.0;
constexpr double keyboard_frame_bottom = 607.0;
constexpr double pedal_row_top = 476.0;
constexpr double pedal_row_bottom = 490.0;
constexpr double sustain_indicator_left = 584.0;
constexpr double sustain_indicator_right = 688.0;
constexpr double sostenuto_indicator_left = 696.0;
constexpr double sostenuto_indicator_right = 808.0;
constexpr double keyboard_x = 32.0;
constexpr double keyboard_y = 500.0;
constexpr double keyboard_width = 776.0;
constexpr double keyboard_height = 96.0;
constexpr double keyboard_black_width_ratio = 0.6;
constexpr double keyboard_black_height_ratio = 0.63;
constexpr int keyboard_first_key = 21;
constexpr int keyboard_last_key = 96;
constexpr int keyboard_white_keys = 45;
constexpr int meter_segments = 24;

HINSTANCE module_handle = nullptr;
std::mutex module_mutex;
unsigned module_users = 0;

void shutdown_editor() noexcept;

HINSTANCE get_module_handle() noexcept {
    HINSTANCE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&get_module_handle), &module);
    return module;
}

std::wstring wide_from_utf8(const char* text) {
    if (text == nullptr || *text == '\0')
        return std::wstring();
    const int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (length <= 1)
        return std::wstring();
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), length) <= 0)
        return std::wstring();
    result.resize(static_cast<std::size_t>(length - 1));
    return result;
}

std::string utf8_from_wide(const wchar_t* text) {
    if (text == nullptr || *text == L'\0')
        return std::string();
    const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1)
        return std::string();
    std::string result(static_cast<std::size_t>(length), '\0');
    if (WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr) <= 0)
        return std::string();
    result.resize(static_cast<std::size_t>(length - 1));
    return result;
}

struct Layout {
    double scale = 1.0;
    double offset_x = 0.0;
    double offset_y = 0.0;

    explicit Layout(const RECT& client) noexcept {
        const double width = std::max<LONG>(1, client.right - client.left);
        const double height = std::max<LONG>(1, client.bottom - client.top);
        scale = std::max(0.01, std::min(width / editor_base_width, height / editor_base_height));
        offset_x = (width - editor_base_width * scale) * 0.5;
        offset_y = (height - editor_base_height * scale) * 0.5;
    }

    int x(double value) const noexcept {
        return static_cast<int>(std::lround(offset_x + value * scale));
    }

    int y(double value) const noexcept {
        return static_cast<int>(std::lround(offset_y + value * scale));
    }

    int length(double value) const noexcept {
        return std::max(1, static_cast<int>(std::lround(value * scale)));
    }

    RECT rect(double left, double top, double right, double bottom) const noexcept {
        return RECT{x(left), y(top), x(right), y(bottom)};
    }

    POINT point(POINT client_point) const noexcept {
        return POINT{
            static_cast<LONG>((client_point.x - offset_x) / scale),
            static_cast<LONG>((client_point.y - offset_y) / scale)
        };
    }
};

bool is_black_key(int key) noexcept {
    const int pitch = key % 12;
    return pitch == 1 || pitch == 3 || pitch == 6 || pitch == 8 || pitch == 10;
}

int white_key_index(int key) noexcept {
    int index = 0;
    for (int note = keyboard_first_key; note < key && note <= keyboard_last_key; ++note) {
        if (!is_black_key(note))
            ++index;
    }
    return index;
}

COLORREF mix_color(COLORREF from, COLORREF to, double amount) noexcept {
    amount = std::clamp(amount, 0.0, 1.0);
    const auto channel = [amount](int a, int b) {
        return static_cast<BYTE>(std::lround(a + (b - a) * amount));
    };
    return RGB(channel(GetRValue(from), GetRValue(to)),
        channel(GetGValue(from), GetGValue(to)),
        channel(GetBValue(from), GetBValue(to)));
}

class Win32Editor final : public Editor {
public:
    explicit Win32Editor(GuiDelegate& delegate) noexcept : delegate_(delegate) {}

    ~Win32Editor() override {
        destroy_window();
        shutdown_editor();
    }

    void refresh() noexcept override {
        if (hwnd_ != nullptr)
            InvalidateRect(hwnd_, nullptr, FALSE);
    }

    bool set_parent(const clap_window& window) noexcept override {
        if (window.api == nullptr || std::strcmp(window.api, CLAP_WINDOW_API_WIN32) != 0 ||
            window.win32 == nullptr)
            return false;
        floating_ = false;
        return ensure_window(static_cast<HWND>(window.win32), false);
    }

    void set_transient(const clap_window& window) noexcept override {
        if (window.api != nullptr && *window.api != '\0' &&
            std::strcmp(window.api, CLAP_WINDOW_API_WIN32) != 0)
            return;
        floating_ = true;
        (void)ensure_window(static_cast<HWND>(window.win32), true);
    }

    void suggest_title(const char*) noexcept override {
        if (hwnd_ != nullptr)
            SetWindowTextW(hwnd_, L"Anachronaut Player");
    }

    bool show() noexcept override {
        if (hwnd_ == nullptr)
            return false;
        ShowWindow(hwnd_, SW_SHOWNA);
        SetTimer(hwnd_, refresh_timer_id, 33, nullptr);
        refresh();
        return true;
    }

    bool hide() noexcept override {
        if (hwnd_ == nullptr)
            return false;
        cancel_drag();
        KillTimer(hwnd_, refresh_timer_id);
        ShowWindow(hwnd_, SW_HIDE);
        return true;
    }

    bool set_scale(double scale) noexcept override {
        if (!std::isfinite(scale) || scale <= 0.0)
            return false;
        scale_ = std::clamp(scale, editor_min_scale, editor_max_scale);
        update_size_from_scale();
        resize_window();
        return true;
    }

    bool get_size(std::uint32_t* width, std::uint32_t* height) const noexcept override {
        if (width == nullptr || height == nullptr)
            return false;
        *width = width_;
        *height = height_;
        return true;
    }

    bool can_resize() const noexcept override {
        return true;
    }

    bool get_resize_hints(clap_gui_resize_hints* hints) const noexcept override {
        if (hints == nullptr)
            return false;
        hints->can_resize_horizontally = true;
        hints->can_resize_vertically = true;
        hints->preserve_aspect_ratio = true;
        hints->aspect_ratio_width = editor_base_width;
        hints->aspect_ratio_height = editor_base_height;
        return true;
    }

    bool adjust_size(std::uint32_t* width, std::uint32_t* height) noexcept override {
        if (width == nullptr || height == nullptr || *width == 0 || *height == 0)
            return false;
        const double requested = std::min(static_cast<double>(*width) / editor_base_width,
                                          static_cast<double>(*height) / editor_base_height);
        const double adjusted = std::clamp(requested, editor_min_scale, editor_max_scale);
        *width = static_cast<std::uint32_t>(std::lround(editor_base_width * adjusted));
        *height = static_cast<std::uint32_t>(std::lround(editor_base_height * adjusted));
        return true;
    }

    bool set_size(std::uint32_t width, std::uint32_t height) noexcept override {
        if (width == 0 || height == 0)
            return false;
        const double requested = std::min(static_cast<double>(width) / editor_base_width,
                                          static_cast<double>(height) / editor_base_height);
        scale_ = std::clamp(requested, editor_min_scale, editor_max_scale);
        update_size_from_scale();
        resize_window();
        return true;
    }

private:
    ParamId row_param(int row) const noexcept {
        if (row == 0)
            return ParamId::attack_offset;
        if (row == 1)
            return ParamId::release_offset;
        if (row == 2)
            return ParamId::panorama;
        return ParamId::volume_db;
    }

    void update_size_from_scale() noexcept {
        width_ = static_cast<std::uint32_t>(std::lround(editor_base_width * scale_));
        height_ = static_cast<std::uint32_t>(std::lround(editor_base_height * scale_));
    }

    void cancel_drag() noexcept {
        if (drag_row_ >= 0) {
            delegate_.end_parameter_gesture(row_param(drag_row_));
            drag_row_ = -1;
        }
        release_keyboard_note();
    }

    void release_keyboard_note() noexcept {
        if (keyboard_mouse_key_ < 0)
            return;
        delegate_.gui_note_off(keyboard_mouse_key_);
        keyboard_mouse_key_ = -1;
    }

    void destroy_window() noexcept {
        cancel_drag();
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, refresh_timer_id);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
    }

    bool ensure_window(HWND parent, bool floating) noexcept {
        if (hwnd_ != nullptr) {
            if (floating)
                SetWindowLongPtrW(hwnd_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(parent));
            else
                SetParent(hwnd_, parent);
            resize_window();
            return true;
        }
        const DWORD style = floating ? WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN
                                     : WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
        const DWORD ex_style = floating ? WS_EX_TOOLWINDOW : 0;
        hwnd_ = CreateWindowExW(ex_style, window_class_name, L"Anachronaut Player", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, static_cast<int>(width_),
                                static_cast<int>(height_), parent, nullptr, module_handle, this);
        if (hwnd_ == nullptr)
            return false;
        if (floating && parent != nullptr) {
            RECT parent_rect{};
            if (GetWindowRect(parent, &parent_rect)) {
                const int x = parent_rect.left +
                    (parent_rect.right - parent_rect.left - static_cast<int>(width_)) / 2;
                const int y = parent_rect.top +
                    (parent_rect.bottom - parent_rect.top - static_cast<int>(height_)) / 2;
                SetWindowPos(hwnd_, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        return true;
    }

    void resize_window() noexcept {
        if (hwnd_ != nullptr)
            SetWindowPos(hwnd_, nullptr, 0, 0, static_cast<int>(width_), static_cast<int>(height_),
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    int hit_row(POINT client_point) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Layout layout(client);
        const POINT point = layout.point(client_point);
        for (int row = 0; row < 4; ++row) {
            const double padding = 3.0;
            const double bottom = row == 3
                ? row_y[row] + 4.0 + track_height - 16.0
                : row_y[row] + track_height + padding;
            if (point.x >= track_x - 24 && point.x <= track_x + track_width + 24 &&
                point.y >= row_y[row] - padding && point.y <= bottom)
                return row;
        }
        return -1;
    }

    bool hit_load_button(POINT client_point) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Layout layout(client);
        const POINT point = layout.point(client_point);
        return point.x >= 32 && point.x <= 280 && point.y >= 14 && point.y <= 66;
    }

    bool hit_latch_button(POINT client_point) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Layout layout(client);
        const POINT point = layout.point(client_point);
        return point.x >= latch_x && point.x <= latch_right &&
            point.y >= latch_y && point.y <= latch_bottom;
    }

    bool hit_velocity_button(POINT client_point) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Layout layout(client);
        const POINT point = layout.point(client_point);
        return point.x >= velocity_x && point.x <= velocity_right &&
            point.y >= velocity_y && point.y <= velocity_bottom;
    }

    int hit_loop_button(POINT client_point) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Layout layout(client);
        const POINT point = layout.point(client_point);
        if (point.y < loop_y || point.y > loop_y + loop_height)
            return -1;
        for (int button = 0; button < 3; ++button) {
            const double x = loop_x + button * (loop_button_width + loop_gap);
            if (point.x >= x && point.x <= x + loop_button_width)
                return button;
        }
        return -1;
    }

    int hit_keyboard(POINT client_point) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Layout layout(client);
        const POINT point = layout.point(client_point);
        if (point.x < keyboard_x || point.x > keyboard_x + keyboard_width ||
            point.y < keyboard_y || point.y > keyboard_y + keyboard_height)
            return -1;
        const double white_width = keyboard_width / keyboard_white_keys;
        const double black_width = white_width * keyboard_black_width_ratio;
        const double black_height = keyboard_height * keyboard_black_height_ratio;
        if (point.y <= keyboard_y + black_height) {
            for (int key = keyboard_first_key; key <= keyboard_last_key; ++key) {
                if (!is_black_key(key))
                    continue;
                const double boundary = keyboard_x + white_key_index(key) * white_width;
                if (point.x >= boundary - black_width * 0.5 &&
                    point.x <= boundary + black_width * 0.5)
                    return key;
            }
        }
        const int white = static_cast<int>(std::floor((point.x - keyboard_x) / white_width));
        if (white < 0 || white >= keyboard_white_keys)
            return -1;
        int index = 0;
        for (int key = keyboard_first_key; key <= keyboard_last_key; ++key) {
            if (is_black_key(key))
                continue;
            if (index == white)
                return key;
            ++index;
        }
        return -1;
    }

    int keyboard_velocity(POINT client_point, int key) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Layout layout(client);
        const POINT point = layout.point(client_point);
        const double height = keyboard_height *
            (is_black_key(key) ? keyboard_black_height_ratio : 1.0);
        const double fraction = std::clamp((point.y - keyboard_y) / height, 0.0, 1.0);
        return std::clamp(1 + static_cast<int>(std::floor(126.0 * fraction)), 1, 127);
    }

    void update_keyboard_drag(POINT client_point) noexcept {
        const int key = hit_keyboard(client_point);
        if (key < 0 || key == keyboard_mouse_key_)
            return;
        if (keyboard_mouse_key_ >= 0)
            delegate_.gui_note_off(keyboard_mouse_key_);
        keyboard_mouse_key_ = key;
        delegate_.gui_note_on(key, keyboard_velocity(client_point, key));
        refresh();
    }

    void set_loop_mode(int mode) noexcept {
        mode = std::clamp(mode, 0, 2);
        delegate_.begin_parameter_gesture(ParamId::loop_mode);
        delegate_.set_parameter_from_gui(ParamId::loop_mode, mode);
        delegate_.end_parameter_gesture(ParamId::loop_mode);
        refresh();
    }

    void set_row_value(int row, double value) noexcept {
        if (row < 0 || row > 3)
            return;
        const ParamId id = row_param(row);
        delegate_.set_parameter_from_gui(id, coerce_param(id, value));
        refresh();
    }

    void open_file_dialog() noexcept {
        try {
            wchar_t file[32768]{};
            OPENFILENAMEW dialog{};
            dialog.lStructSize = sizeof(dialog);
            dialog.hwndOwner = hwnd_;
            dialog.hInstance = module_handle;
            dialog.lpstrFilter = L"SFZ-Dateien (*.sfz)\0*.sfz\0Alle Dateien (*.*)\0*.*\0\0";
            dialog.lpstrFile = file;
            dialog.nMaxFile = static_cast<DWORD>(std::size(file));
            dialog.lpstrTitle = L"SFZ-Instrument laden";
            dialog.lpstrDefExt = L"sfz";
            dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameW(&dialog)) {
                const std::string path = utf8_from_wide(file);
                delegate_.load_sfz_from_gui(path.c_str());
                refresh();
            }
        } catch (...) {
        }
    }

    void draw_panel_frame(HDC dc, const Layout& layout, double top, double bottom) noexcept {
        RECT frame = layout.rect(panel_frame_left, top, panel_frame_right, bottom);
        frame_rect(dc, frame, RGB(70, 70, 78), layout.length(1));
    }

    void draw_latch_button(HDC dc, const Layout& layout) noexcept {
        const bool enabled = delegate_.latch_enabled();
        RECT rect = layout.rect(latch_x, latch_y, latch_right, latch_bottom);
        HBRUSH brush = CreateSolidBrush(enabled ? RGB(184, 115, 36) :
            hover_latch_ ? RGB(72, 48, 25) : RGB(38, 38, 44));
        FillRect(dc, &rect, brush);
        DeleteObject(brush);
        frame_rect(dc, rect, enabled || hover_latch_ ? RGB(255, 183, 77) : RGB(70, 70, 78),
            layout.length(enabled ? 2 : 1));
        draw_text(dc, layout, enabled ? "LATCH: EIN" : "LATCH: AUS", rect, 14,
            enabled ? RGB(255, 220, 170) : RGB(180, 180, 190), true, DT_CENTER);
    }

    void draw_velocity_button(HDC dc, const Layout& layout) noexcept {
        const bool enabled = delegate_.velocity_enabled();
        RECT rect = layout.rect(velocity_x, velocity_y, velocity_right, velocity_bottom);
        HBRUSH brush = CreateSolidBrush(enabled ? RGB(184, 115, 36) :
            hover_velocity_ ? RGB(72, 48, 25) : RGB(38, 38, 44));
        FillRect(dc, &rect, brush);
        DeleteObject(brush);
        frame_rect(dc, rect, enabled || hover_velocity_ ? RGB(255, 183, 77) : RGB(70, 70, 78),
            layout.length(enabled ? 2 : 1));
        draw_text(dc, layout, enabled ? "Velocity: An" : "Velocity: 127", rect, 14,
            enabled ? RGB(255, 220, 170) : RGB(180, 180, 190), true, DT_CENTER);
    }

    void draw_pedal_indicator(HDC dc, const Layout& layout, double left, double right,
                              const char* label, bool active) noexcept {
        RECT lamp = layout.rect(left, pedal_row_top + 3.0, left + 8.0, pedal_row_bottom - 3.0);
        HBRUSH brush = CreateSolidBrush(active ? RGB(255, 183, 77) : RGB(38, 38, 44));
        FillRect(dc, &lamp, brush);
        DeleteObject(brush);
        frame_rect(dc, lamp, active ? RGB(255, 220, 170) : RGB(70, 70, 78), layout.length(1));
        draw_text(dc, layout, label,
            layout.rect(left + 12.0, pedal_row_top, right, pedal_row_bottom), 10,
            active ? RGB(255, 220, 170) : RGB(135, 135, 145), true, DT_LEFT);
    }

    void draw_pedal_indicators(HDC dc, const Layout& layout) noexcept {
        draw_pedal_indicator(dc, layout, sustain_indicator_left, sustain_indicator_right,
            "SUSTAIN", delegate_.sustain_pedal_active());
        draw_pedal_indicator(dc, layout, sostenuto_indicator_left, sostenuto_indicator_right,
            "SOSTENUTO", delegate_.sostenuto_pedal_active());
    }

    void paint() noexcept {
        PAINTSTRUCT paint_struct{};
        HDC window_dc = BeginPaint(hwnd_, &paint_struct);
        RECT client{};
        GetClientRect(hwnd_, &client);
        const int width = client.right - client.left;
        const int height = client.bottom - client.top;
        if (width <= 0 || height <= 0) {
            EndPaint(hwnd_, &paint_struct);
            return;
        }
        HDC dc = CreateCompatibleDC(window_dc);
        HBITMAP bitmap = CreateCompatibleBitmap(window_dc, width, height);
        HGDIOBJ old_bitmap = SelectObject(dc, bitmap);
        const Layout layout(client);
        HBRUSH background = CreateSolidBrush(RGB(12, 12, 14));
        FillRect(dc, &client, background);
        DeleteObject(background);

        draw_panel_frame(dc, layout, header_frame_top, header_frame_bottom);

        draw_text(dc, layout, "ANACHRONAUT", layout.rect(500, 14, 808, 52),
                  30, RGB(255, 183, 77), true, DT_RIGHT);
        draw_text(dc, layout, "SFZ Player", layout.rect(608, 54, 808, 82),
                  16, RGB(170, 170, 178), true, DT_RIGHT);
        draw_latch_button(dc, layout);
        draw_velocity_button(dc, layout);

        RECT load_rect = layout.rect(32, 14, 280, 66);
        HBRUSH load_brush = CreateSolidBrush(hover_load_ ? RGB(184, 115, 36) : RGB(72, 48, 25));
        FillRect(dc, &load_rect, load_brush);
        DeleteObject(load_brush);
        frame_rect(dc, load_rect, RGB(255, 183, 77), layout.length(2));
        draw_text(dc, layout, "SFZ LADEN …", layout.rect(46, 14, 266, 66),
                  20, RGB(255, 220, 170), true, DT_CENTER);

        draw_text(dc, layout, delegate_.loaded_name(), layout.rect(32, 74, 520, 102),
                  20, RGB(230, 230, 234), true, DT_LEFT);
        draw_text(dc, layout, delegate_.status_text(), layout.rect(32, 104, 520, 130),
                  14, RGB(150, 150, 160), false, DT_LEFT);

        draw_panel_frame(dc, layout, settings_frame_top, settings_frame_bottom);

        draw_row(dc, layout, 0, L"Attack +", L"ms");
        draw_row(dc, layout, 1, L"Release +", L"ms");
        draw_loop_control(dc, layout);
        draw_row(dc, layout, 2, L"Panorama", L"%");
        draw_row(dc, layout, 3, L"Volume", L"dB");
        draw_panel_frame(dc, layout, keyboard_frame_top, keyboard_frame_bottom);
        draw_text(dc, layout, "Regler: Ziehen · Doppelklick: Standard · Mausrad: ±10 · Panorama: ±5 · Volume: ±0,5",
                  layout.rect(32, 460, 808, 474), 10, RGB(135, 135, 145), false, DT_LEFT);
        draw_text(dc, layout, "Klaviatur: Klicken oder Glissando · MIDI-Eingang wird angezeigt",
                  layout.rect(32, 476, 560, 490), 10, RGB(135, 135, 145), false, DT_LEFT);
        draw_pedal_indicators(dc, layout);
        draw_keyboard(dc, layout);

        BitBlt(window_dc, 0, 0, width, height, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old_bitmap);
        DeleteObject(bitmap);
        DeleteDC(dc);
        EndPaint(hwnd_, &paint_struct);
    }

    void draw_loop_control(HDC dc, const Layout& layout) noexcept {
        draw_wide_text(dc, layout, L"Loop-Modus", layout.rect(32, loop_y - 4, 170, loop_y + loop_height),
                       20, RGB(225, 225, 230), true, DT_LEFT);
        const wchar_t* labels[3] = {L"Auto", L"Ein", L"Aus"};
        const wchar_t* descriptions[3] = {L"SFZ-Vorgabe", L"Immer loopen", L"Nie loopen"};
        const int selected = static_cast<int>(std::lround(
            delegate_.parameter_value(ParamId::loop_mode)));
        for (int button = 0; button < 3; ++button) {
            const double x = loop_x + button * (loop_button_width + loop_gap);
            RECT rect = layout.rect(x, loop_y, x + loop_button_width, loop_y + loop_height);
            const bool active = selected == button;
            const bool hovered = hover_loop_ == button;
            HBRUSH brush = CreateSolidBrush(active ? RGB(184, 115, 36) :
                hovered ? RGB(72, 48, 25) : RGB(38, 38, 44));
            FillRect(dc, &rect, brush);
            DeleteObject(brush);
            frame_rect(dc, rect, active || hovered ? RGB(255, 183, 77) : RGB(70, 70, 78),
                layout.length(active ? 2 : 1));
            draw_wide_text(dc, layout, labels[button], rect, 14,
                active ? RGB(255, 220, 170) : RGB(180, 180, 190), true, DT_CENTER);
        }
        if (selected >= 0 && selected < 3) {
            draw_wide_text(dc, layout, descriptions[selected],
                layout.rect(630, loop_y - 4, 808, loop_y + loop_height),
                20, RGB(255, 183, 77), true, DT_RIGHT);
        }
    }

    void draw_row(HDC dc, const Layout& layout, int row, const wchar_t* label,
                  const wchar_t* unit) noexcept {
        const ParamId id = row_param(row);
        const double value = delegate_.parameter_value(id);
        const double y = row_y[row];
        const bool with_meter = id == ParamId::volume_db;
        const double fader_height = with_meter ? track_height - 18.0 : standard_fader_height;
        draw_wide_text(dc, layout, label, layout.rect(32, y - 4, 170, y + track_height + 4),
                       20, RGB(225, 225, 230), true, DT_LEFT);
        RECT track = layout.rect(track_x, y + 4, track_x + track_width, y + 4 + fader_height);
        HBRUSH track_brush = CreateSolidBrush(RGB(38, 38, 44));
        FillRect(dc, &track, track_brush);
        DeleteObject(track_brush);
        const double fraction = std::clamp((value - param_min(id)) / (param_max(id) - param_min(id)), 0.0, 1.0);
        RECT fill = track;
        LONG center = track.left;
        if (id == ParamId::panorama) {
            center = track.left + (track.right - track.left) / 2;
            const LONG position = track.left + static_cast<LONG>(
                std::lround((track.right - track.left) * fraction));
            fill.left = std::min(center, position);
            fill.right = std::max(center, position);
        } else {
            fill.right = track.left + static_cast<LONG>(
                std::lround((track.right - track.left) * fraction));
        }
        if (fill.right > fill.left) {
            HBRUSH fill_brush = CreateSolidBrush(RGB(184, 115, 36));
            FillRect(dc, &fill, fill_brush);
            DeleteObject(fill_brush);
        }
        frame_rect(dc, track, hover_row_ == row ? RGB(255, 183, 77) : RGB(70, 70, 78), layout.length(1));
        if (id == ParamId::panorama) {
            RECT marker{center, track.top, center + layout.length(1), track.bottom};
            HBRUSH marker_brush = CreateSolidBrush(RGB(255, 183, 77));
            FillRect(dc, &marker, marker_brush);
            DeleteObject(marker_brush);
        }
        if (with_meter) {
            const double meter_top = y + 4 + track_height - 14.0;
            const double meter_bottom = y + 4 + track_height;
            draw_output_meter(dc, layout, meter_top, meter_bottom, delegate_.output_level());
            draw_wide_text(dc, layout, L"OUT",
                layout.rect(track_x + track_width + 2, meter_top,
                    track_x + track_width + 28.0, meter_bottom),
                8, RGB(255, 183, 77), true, DT_CENTER);
        }
        wchar_t value_text[64]{};
        if (id == ParamId::volume_db) {
            std::swprintf(value_text, 64, L"%.1f dB", value);
        } else if (id == ParamId::panorama) {
            const int displayed = static_cast<int>(std::lround(value));
            if (displayed == 0)
                std::swprintf(value_text, 64, L"Mitte");
            else
                std::swprintf(value_text, 64, L"%d %% %ls", std::abs(displayed),
                    displayed < 0 ? L"links" : L"rechts");
        } else {
            std::swprintf(value_text, 64, L"%.0f %ls", value, unit);
        }
        draw_wide_text(dc, layout, value_text, layout.rect(650, y - 4, 808, y + track_height + 4),
                       20, RGB(255, 183, 77), true, DT_RIGHT);
    }

    void draw_output_meter(HDC dc, const Layout& layout, double top, double bottom,
                           double level) noexcept {
        RECT outer = layout.rect(track_x, top, track_x + track_width, bottom);
        HBRUSH background = CreateSolidBrush(RGB(20, 20, 24));
        FillRect(dc, &outer, background);
        DeleteObject(background);
        const double db = level > 0.0 ? 20.0 * std::log10(level) : -60.0;
        const double fraction = std::clamp((db + 60.0) / 72.0, 0.0, 1.0);
        const int active = std::clamp(static_cast<int>(std::ceil(fraction * meter_segments)),
            0, meter_segments);
        const double gap = 2.0;
        const double segment_width = (track_width - gap * (meter_segments - 1)) / meter_segments;
        for (int segment = 0; segment < meter_segments; ++segment) {
            const double position = static_cast<double>(segment) / (meter_segments - 1);
            const COLORREF active_color = position < 0.70 ? RGB(184, 115, 36) :
                position < 0.83 ? RGB(255, 183, 77) : RGB(224, 80, 60);
            HBRUSH brush = CreateSolidBrush(segment < active ? active_color : RGB(30, 30, 34));
            const double left = track_x + segment * (segment_width + gap);
            RECT rect = layout.rect(left, top, left + segment_width, bottom);
            if (rect.right > rect.left && rect.bottom > rect.top)
                FillRect(dc, &rect, brush);
            DeleteObject(brush);
        }
        frame_rect(dc, outer, RGB(70, 70, 78), layout.length(1));
    }

    void draw_keyboard(HDC dc, const Layout& layout) noexcept {
        RECT outer = layout.rect(keyboard_x - 3, keyboard_y - 3,
            keyboard_x + keyboard_width + 3, keyboard_y + keyboard_height + 3);
        HBRUSH outer_brush = CreateSolidBrush(RGB(12, 12, 14));
        FillRect(dc, &outer, outer_brush);
        DeleteObject(outer_brush);
        frame_rect(dc, outer, RGB(70, 70, 78), layout.length(1));

        const double white_width = keyboard_width / keyboard_white_keys;
        const double black_width = white_width * keyboard_black_width_ratio;
        const double black_height = keyboard_height * keyboard_black_height_ratio;
        int white = 0;
        for (int key = keyboard_first_key; key <= keyboard_last_key; ++key) {
            if (is_black_key(key))
                continue;
            const double level = delegate_.keyboard_level(key);
            const double left = keyboard_x + white * white_width;
            RECT rect = layout.rect(left, keyboard_y, left + white_width,
                keyboard_y + keyboard_height);
            HBRUSH brush = CreateSolidBrush(mix_color(RGB(215, 211, 203), RGB(255, 183, 77), level));
            FillRect(dc, &rect, brush);
            DeleteObject(brush);
            frame_rect(dc, rect, RGB(80, 75, 70), layout.length(1));
            if (hover_key_ == key)
                frame_rect(dc, rect, RGB(255, 183, 77), layout.length(2));
            if (key % 12 == 0) {
                wchar_t label[16]{};
                std::swprintf(label, 16, L"C%d", key / 12 - 1);
                draw_wide_text(dc, layout, label,
                    layout.rect(left + 1, keyboard_y + keyboard_height - 16,
                        left + white_width - 1, keyboard_y + keyboard_height - 2),
                    9, mix_color(RGB(90, 85, 80), RGB(60, 30, 5), level), true, DT_CENTER);
            }
            ++white;
        }
        for (int key = keyboard_first_key; key <= keyboard_last_key; ++key) {
            if (!is_black_key(key))
                continue;
            const double level = delegate_.keyboard_level(key);
            const double boundary = keyboard_x + white_key_index(key) * white_width;
            RECT rect = layout.rect(boundary - black_width * 0.5, keyboard_y,
                boundary + black_width * 0.5, keyboard_y + black_height);
            HBRUSH brush = CreateSolidBrush(mix_color(RGB(18, 18, 20), RGB(224, 80, 60), level));
            FillRect(dc, &rect, brush);
            DeleteObject(brush);
            frame_rect(dc, rect, hover_key_ == key ? RGB(255, 183, 77) : RGB(0, 0, 0),
                layout.length(hover_key_ == key ? 2 : 1));
        }
    }

    void frame_rect(HDC dc, const RECT& rect, COLORREF color, int thickness) noexcept {
        HBRUSH brush = CreateSolidBrush(color);
        RECT outer = rect;
        FrameRect(dc, &outer, brush);
        if (thickness > 1) {
            RECT inner{rect.left + 1, rect.top + 1, rect.right - 1, rect.bottom - 1};
            FrameRect(dc, &inner, brush);
        }
        DeleteObject(brush);
    }

    void draw_text(HDC dc, const Layout& layout, const char* text, const RECT& rect,
                   int size, COLORREF color, bool bold, UINT alignment) noexcept {
        try {
            const std::wstring wide = wide_from_utf8(text);
            draw_wide_text(dc, layout, wide.c_str(), rect, size, color, bold, alignment);
        } catch (...) {
        }
    }

    void draw_wide_text(HDC dc, const Layout& layout, const wchar_t* text, const RECT& rect,
                        int size, COLORREF color, bool bold, UINT alignment) noexcept {
        if (text == nullptr)
            return;
        HFONT font = CreateFontW(-layout.length(size), 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
                                 FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                 L"Segoe UI");
        HGDIOBJ old_font = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, color);
        RECT text_rect = rect;
        DrawTextW(dc, text, -1, &text_rect,
                  alignment | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, old_font);
        DeleteObject(font);
    }

public:
    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        Win32Editor* self = reinterpret_cast<Win32Editor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
            self = static_cast<Win32Editor*>(create->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->hwnd_ = hwnd;
        }
        if (self == nullptr)
            return DefWindowProcW(hwnd, message, wparam, lparam);
        switch (message) {
            case WM_PAINT:
                self->paint();
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_SIZE:
                self->refresh();
                return 0;
            case WM_TIMER:
                if (wparam == refresh_timer_id)
                    self->refresh();
                return 0;
            case WM_MOUSEMOVE: {
                const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                if (self->keyboard_mouse_key_ >= 0 && (wparam & MK_LBUTTON) == 0) {
                    self->release_keyboard_note();
                    ReleaseCapture();
                } else if (self->keyboard_mouse_key_ >= 0) {
                    self->update_keyboard_drag(point);
                } else if (self->drag_row_ >= 0 && (wparam & MK_LBUTTON) == 0) {
                    self->cancel_drag();
                    ReleaseCapture();
                } else if (self->drag_row_ >= 0) {
                    RECT client{};
                    GetClientRect(hwnd, &client);
                    const Layout layout(client);
                    const double delta = (point.x - self->drag_start_x_) / layout.scale;
                    const ParamId id = self->row_param(self->drag_row_);
                    const double range = param_max(id) - param_min(id);
                    self->set_row_value(self->drag_row_, self->drag_start_value_ + delta / track_width * range);
                } else {
                    self->hover_row_ = self->hit_row(point);
                    self->hover_load_ = self->hit_load_button(point);
                    self->hover_latch_ = self->hit_latch_button(point);
                    self->hover_velocity_ = self->hit_velocity_button(point);
                    self->hover_loop_ = self->hit_loop_button(point);
                    self->hover_key_ = self->hit_keyboard(point);
                    self->refresh();
                }
                return 0;
            }
            case WM_LBUTTONDOWN: {
                self->cancel_drag();
                SetFocus(hwnd);
                const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                const int key = self->hit_keyboard(point);
                if (key >= 0) {
                    self->keyboard_mouse_key_ = key;
                    self->delegate_.gui_note_on(key, self->keyboard_velocity(point, key));
                    SetCapture(hwnd);
                    self->refresh();
                    return 0;
                }
                self->hover_key_ = -1;
                if (self->hit_latch_button(point)) {
                    self->delegate_.begin_parameter_gesture(ParamId::latch_enabled);
                    self->delegate_.set_latch_enabled(!self->delegate_.latch_enabled());
                    self->delegate_.end_parameter_gesture(ParamId::latch_enabled);
                    self->refresh();
                    return 0;
                }
                if (self->hit_velocity_button(point)) {
                    self->delegate_.begin_parameter_gesture(ParamId::velocity_enabled);
                    self->delegate_.set_velocity_enabled(!self->delegate_.velocity_enabled());
                    self->delegate_.end_parameter_gesture(ParamId::velocity_enabled);
                    self->refresh();
                    return 0;
                }
                if (self->hit_load_button(point)) {
                    self->open_file_dialog();
                    return 0;
                }
                const int loop_button = self->hit_loop_button(point);
                if (loop_button >= 0) {
                    self->set_loop_mode(loop_button);
                    return 0;
                }
                const int row = self->hit_row(point);
                if (row >= 0) {
                    self->drag_row_ = row;
                    self->drag_start_x_ = point.x;
                    self->drag_start_value_ = self->delegate_.parameter_value(self->row_param(row));
                    self->delegate_.begin_parameter_gesture(self->row_param(row));
                    SetCapture(hwnd);
                }
                return 0;
            }
            case WM_LBUTTONUP:
                if (self->keyboard_mouse_key_ >= 0) {
                    self->release_keyboard_note();
                    ReleaseCapture();
                } else if (self->drag_row_ >= 0) {
                    self->cancel_drag();
                    ReleaseCapture();
                }
                return 0;
            case WM_LBUTTONDBLCLK: {
                const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                const int key = self->hit_keyboard(point);
                if (key >= 0) {
                    self->cancel_drag();
                    self->keyboard_mouse_key_ = key;
                    self->delegate_.gui_note_on(key, self->keyboard_velocity(point, key));
                    SetCapture(hwnd);
                    return 0;
                }
                const int row = self->hit_row(point);
                if (row >= 0) {
                    self->cancel_drag();
                    const ParamId id = self->row_param(row);
                    self->delegate_.begin_parameter_gesture(id);
                    self->set_row_value(row, param_default(id));
                    self->delegate_.end_parameter_gesture(id);
                    ReleaseCapture();
                }
                return 0;
            }
            case WM_MOUSEWHEEL: {
                POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                ScreenToClient(hwnd, &point);
                const double direction = GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? 1.0 : -1.0;
                if (self->hit_loop_button(point) >= 0) {
                    const int current = static_cast<int>(std::lround(
                        self->delegate_.parameter_value(ParamId::loop_mode)));
                    self->set_loop_mode((current + (direction > 0.0 ? 1 : 2)) % 3);
                    return 0;
                }
                const int row = self->hit_row(point);
                if (row >= 0) {
                    const ParamId id = self->row_param(row);
                    const double step = param_wheel_step(id);
                    self->delegate_.begin_parameter_gesture(id);
                    self->set_row_value(row, self->delegate_.parameter_value(id) + direction * step);
                    self->delegate_.end_parameter_gesture(id);
                }
                return 0;
            }
            case WM_CAPTURECHANGED:
                self->cancel_drag();
                return 0;
            case WM_CLOSE:
                self->hide();
                return 0;
            case WM_DESTROY:
                self->cancel_drag();
                KillTimer(hwnd, refresh_timer_id);
                self->hwnd_ = nullptr;
                return 0;
            default:
                break;
        }
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

private:
    GuiDelegate& delegate_;
    HWND hwnd_ = nullptr;
    bool floating_ = false;
    double scale_ = 1.0;
    std::uint32_t width_ = editor_base_width;
    std::uint32_t height_ = editor_base_height;
    int drag_row_ = -1;
    int hover_row_ = -1;
    int hover_loop_ = -1;
    int hover_key_ = -1;
    int keyboard_mouse_key_ = -1;
    bool hover_load_ = false;
    bool hover_latch_ = false;
    bool hover_velocity_ = false;
    int drag_start_x_ = 0;
    double drag_start_value_ = 0.0;
};

bool register_window_class() noexcept {
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    window_class.lpfnWndProc = &Win32Editor::window_proc;
    window_class.hInstance = module_handle;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = window_class_name;
    if (RegisterClassExW(&window_class) != 0)
        return true;
    return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

bool initialize_editor() noexcept {
    std::lock_guard<std::mutex> lock(module_mutex);
    if (module_users++ == 0) {
        module_handle = get_module_handle();
        if (module_handle == nullptr || !register_window_class()) {
            --module_users;
            module_handle = nullptr;
            return false;
        }
    }
    return true;
}

void shutdown_editor() noexcept {
    std::lock_guard<std::mutex> lock(module_mutex);
    if (module_users == 0)
        return;
    if (--module_users == 0) {
        UnregisterClassW(window_class_name, module_handle);
        module_handle = nullptr;
    }
}

}

Editor* create_editor(GuiDelegate& delegate) noexcept {
    if (!initialize_editor())
        return nullptr;
    Win32Editor* editor = new (std::nothrow) Win32Editor(delegate);
    if (editor == nullptr) {
        shutdown_editor();
        return nullptr;
    }
    return editor;
}

}
