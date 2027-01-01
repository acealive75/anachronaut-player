#pragma once

#include "parameters.h"

#include <clap/clap.h>

#include <cstdint>

namespace anachronaut {

class GuiDelegate {
public:
    virtual ~GuiDelegate() = default;

    virtual double parameter_value(ParamId id) const noexcept = 0;
    virtual void begin_parameter_gesture(ParamId id) noexcept = 0;
    virtual void set_parameter_from_gui(ParamId id, double value) noexcept = 0;
    virtual void end_parameter_gesture(ParamId id) noexcept = 0;
    virtual void load_sfz_from_gui(const char* utf8_path) noexcept = 0;

    virtual const char* loaded_name() const noexcept = 0;
    virtual const char* status_text() const noexcept = 0;
    virtual std::uint32_t loaded_region_count() const noexcept = 0;
    virtual double output_level() const noexcept = 0;
    virtual double keyboard_level(int key) const noexcept = 0;
    virtual void gui_note_on(int key, int velocity) noexcept = 0;
    virtual void gui_note_off(int key) noexcept = 0;
    virtual bool latch_enabled() const noexcept = 0;
    virtual void set_latch_enabled(bool enabled) noexcept = 0;
    virtual bool velocity_enabled() const noexcept = 0;
    virtual void set_velocity_enabled(bool enabled) noexcept = 0;
    virtual bool sustain_pedal_active() const noexcept = 0;
    virtual bool sostenuto_pedal_active() const noexcept = 0;
};

class Editor {
public:
    virtual ~Editor() = default;
    virtual void refresh() noexcept = 0;
    virtual bool set_parent(const clap_window& window) noexcept = 0;
    virtual void set_transient(const clap_window& window) noexcept = 0;
    virtual void suggest_title(const char* title) noexcept = 0;
    virtual bool show() noexcept = 0;
    virtual bool hide() noexcept = 0;
    virtual bool set_scale(double scale) noexcept = 0;
    virtual bool get_size(std::uint32_t* width, std::uint32_t* height) const noexcept = 0;
    virtual bool can_resize() const noexcept = 0;
    virtual bool get_resize_hints(clap_gui_resize_hints* hints) const noexcept = 0;
    virtual bool adjust_size(std::uint32_t* width, std::uint32_t* height) noexcept = 0;
    virtual bool set_size(std::uint32_t width, std::uint32_t height) noexcept = 0;
};

constexpr std::uint32_t editor_base_width = 840;
constexpr std::uint32_t editor_base_height = 620;
constexpr double editor_min_scale = 0.65;
constexpr double editor_max_scale = 3.0;

Editor* create_editor(GuiDelegate& delegate) noexcept;

}
