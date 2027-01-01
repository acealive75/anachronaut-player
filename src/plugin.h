#pragma once

#include "gui.h"
#include "parameters.h"
#include "sampler_engine.h"
#include "sfz.h"

#include <clap/clap.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace anachronaut {

class Plugin final : public GuiDelegate {
public:
    explicit Plugin(const clap_host* host) noexcept;
    ~Plugin() override;

    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    const clap_plugin* plugin_interface() const noexcept { return &plugin_; }
    static const clap_plugin_descriptor* descriptor() noexcept;

    bool init() noexcept;
    bool activate(double sample_rate, std::uint32_t min_frames, std::uint32_t max_frames) noexcept;
    void deactivate() noexcept;
    bool start_processing() noexcept;
    void stop_processing() noexcept;
    void reset() noexcept;
    clap_process_status process(const clap_process* process_data) noexcept;
    void on_main_thread() noexcept;
    const void* get_extension(const char* id) const noexcept;

    bool load_sfz_file(const std::string& utf8_path) noexcept;

    double parameter_value(ParamId id) const noexcept override;
    void begin_parameter_gesture(ParamId id) noexcept override;
    void set_parameter_from_gui(ParamId id, double value) noexcept override;
    void end_parameter_gesture(ParamId id) noexcept override;
    void load_sfz_from_gui(const char* utf8_path) noexcept override;
    const char* loaded_name() const noexcept override;
    const char* status_text() const noexcept override;
    std::uint32_t loaded_region_count() const noexcept override;
    double output_level() const noexcept override;
    double keyboard_level(int key) const noexcept override;
    void gui_note_on(int key, int velocity) noexcept override;
    void gui_note_off(int key) noexcept override;
    bool latch_enabled() const noexcept override;
    void set_latch_enabled(bool enabled) noexcept override;
    bool velocity_enabled() const noexcept override;
    void set_velocity_enabled(bool enabled) noexcept override;
    bool sustain_pedal_active() const noexcept override;
    bool sostenuto_pedal_active() const noexcept override;

private:
    enum class ParameterEventType : std::uint8_t { begin, value, end };

    struct ParameterEvent {
        ParameterEventType type = ParameterEventType::value;
        ParamId id = ParamId::attack_offset;
        double value = 0.0;
        std::uint64_t epoch = 0;
    };

    struct ParameterQueue {
        static constexpr std::size_t capacity = 128;
        std::array<ParameterEvent, capacity> events{};
        std::atomic<std::uint64_t> head{0};
        std::atomic<std::uint64_t> tail{0};
    };

    struct GuiNoteEvent {
        std::uint8_t key = 0;
        std::uint8_t velocity = 0;
        bool on = false;
    };

    struct GuiNoteQueue {
        static constexpr std::size_t capacity = 256;
        std::array<GuiNoteEvent, capacity> events{};
        std::atomic<std::uint64_t> head{0};
        std::atomic<std::uint64_t> tail{0};
    };

    const clap_host* host_ = nullptr;
    const clap_host_params* host_params_ = nullptr;
    const clap_host_state* host_state_ = nullptr;

    clap_plugin plugin_{};
    SamplerEngine engine_;
    const Instrument* engine_instrument_ = nullptr;
    std::shared_ptr<const Instrument> instrument_;
    std::shared_ptr<const Instrument> pending_instrument_;
    bool pending_load_ = false;

    std::atomic<bool> active_{false};
    std::atomic<bool> processing_{false};
    double sample_rate_ = 48000.0;
    double engine_sample_rate_ = 0.0;

    std::atomic<double> attack_ms_{param_default(ParamId::attack_offset)};
    std::atomic<double> release_ms_{param_default(ParamId::release_offset)};
    std::atomic<double> loop_mode_{param_default(ParamId::loop_mode)};
    std::atomic<double> panorama_{param_default(ParamId::panorama)};
    std::atomic<double> volume_db_{param_default(ParamId::volume_db)};
    std::atomic<bool> parameters_dirty_{true};
    std::atomic<float> output_meter_{0.0f};
    std::atomic<std::uint64_t> frame_position_{0};
    std::atomic<std::uint64_t> key_flash_frames_{8640};
    std::array<std::atomic<bool>, 128> key_active_{};
    std::array<std::atomic<std::uint64_t>, 128> key_flash_until_{};
    std::array<std::atomic<bool>, 128> key_latched_{};
    std::atomic<bool> latch_enabled_{false};
    std::atomic<bool> latch_release_requested_{false};
    std::atomic<bool> velocity_enabled_{true};
    std::array<std::atomic<bool>, 16> sustain_pedal_down_{};
    std::array<std::atomic<bool>, 16> sostenuto_pedal_down_{};
    std::atomic<bool> sustain_pedal_active_{false};
    std::atomic<bool> sostenuto_pedal_active_{false};
    GuiNoteQueue gui_note_queue_;
    std::atomic<bool> gui_all_notes_off_{false};

    ParameterQueue parameter_queue_;
    std::atomic_flag parameter_queue_lock_ = ATOMIC_FLAG_INIT;
    std::array<std::atomic<std::uint64_t>, param_count> parameter_epochs_{};
    std::array<std::atomic<std::uint64_t>, param_count> overflow_epochs_{};
    std::array<std::atomic<double>, param_count> overflow_values_{};
    std::array<std::atomic<bool>, param_count> gui_gesture_active_{};
    std::uint64_t sent_value_epochs_[param_count] = {};
    bool host_gesture_active_[param_count] = {};

    std::string display_path_;
    std::string loaded_name_;
    std::string status_text_;
    std::atomic<std::uint32_t> loaded_regions_{0};

    std::mutex editor_mutex_;
    Editor* editor_ = nullptr;
    std::atomic<bool> editor_refresh_pending_{false};

    std::int64_t last_steady_time_ = -1;
    std::uint32_t last_transport_frames_ = 0;

    static Plugin* from(const clap_plugin* plugin) noexcept;
    static bool init_entry(const clap_plugin* plugin) noexcept;
    static void destroy_entry(const clap_plugin* plugin) noexcept;
    static bool activate_entry(const clap_plugin* plugin, double sample_rate, std::uint32_t min_frames, std::uint32_t max_frames) noexcept;
    static void deactivate_entry(const clap_plugin* plugin) noexcept;
    static bool start_processing_entry(const clap_plugin* plugin) noexcept;
    static void stop_processing_entry(const clap_plugin* plugin) noexcept;
    static void reset_entry(const clap_plugin* plugin) noexcept;
    static clap_process_status process_entry(const clap_plugin* plugin, const clap_process* process_data) noexcept;
    static const void* get_extension_entry(const clap_plugin* plugin, const char* id) noexcept;
    static void on_main_thread_entry(const clap_plugin* plugin) noexcept;

    void clear_audio(const clap_process& process_data) noexcept;
    void render_segment(const clap_process& process_data, std::uint32_t start, std::uint32_t frames) noexcept;
    void handle_event(const clap_event_header* header) noexcept;
    void handle_transport(std::int64_t steady_time, std::uint32_t frames) noexcept;
    void handle_note(const clap_event_note* note, bool on) noexcept;
    void handle_midi(const clap_event_midi* midi) noexcept;
    void handle_pedal(int controller, bool down, int channel) noexcept;
    void handle_engine_note_on(int key, int velocity, int channel, int note_id) noexcept;
    void handle_engine_note_off(int key, int channel, int note_id) noexcept;
    void release_latched_key(int key) noexcept;
    void release_latched_notes() noexcept;
    void process_latch_release() noexcept;
    void handle_all_notes_off() noexcept;
    void update_output_meter(double peak, std::uint32_t frames) noexcept;
    void set_key_state(int key, bool on) noexcept;
    void update_key_states_from_engine() noexcept;
    void clear_key_states() noexcept;
    void clear_pedal_states() noexcept;
    void enqueue_gui_note(int key, bool on, int velocity) noexcept;
    void drain_gui_notes() noexcept;

    void apply_parameter(ParamId id, double value) noexcept;
    void apply_pending_parameters() noexcept;
    void update_engine_instrument() noexcept;
    void set_display_instrument(const std::shared_ptr<const Instrument>& instrument, const std::string& path, bool pending) noexcept;
    void notify_editor() noexcept;
    void refresh_editor() noexcept;

    void enqueue_parameter_event(ParameterEventType type, ParamId id, double value, std::uint64_t epoch) noexcept;
    void drain_parameter_queue(const clap_output_events* out) noexcept;
    bool emit_parameter_value(ParamId id, double value, std::uint64_t epoch, const clap_output_events* out) noexcept;
    bool emit_parameter_gesture(ParamId id, bool begin, const clap_output_events* out) noexcept;
    bool reconcile_parameter_gestures(const clap_output_events* out) noexcept;
    void request_flush() noexcept;

    static std::uint32_t params_count_entry(const clap_plugin* plugin) noexcept;
    static bool params_get_info_entry(const clap_plugin* plugin, std::uint32_t index, clap_param_info* info) noexcept;
    static bool params_get_value_entry(const clap_plugin* plugin, clap_id id, double* value) noexcept;
    static bool params_value_to_text_entry(const clap_plugin* plugin, clap_id id, double value, char* out, std::uint32_t capacity) noexcept;
    static bool params_text_to_value_entry(const clap_plugin* plugin, clap_id id, const char* text, double* value) noexcept;
    static void params_flush_entry(const clap_plugin* plugin, const clap_input_events* in, const clap_output_events* out) noexcept;

    static std::uint32_t audio_ports_count_entry(const clap_plugin* plugin, bool is_input) noexcept;
    static bool audio_ports_get_entry(const clap_plugin* plugin, std::uint32_t index, bool is_input, clap_audio_port_info* info) noexcept;
    static std::uint32_t note_ports_count_entry(const clap_plugin* plugin, bool is_input) noexcept;
    static bool note_ports_get_entry(const clap_plugin* plugin, std::uint32_t index, bool is_input, clap_note_port_info* info) noexcept;

    static bool state_save_entry(const clap_plugin* plugin, const clap_ostream* stream) noexcept;
    static bool state_load_entry(const clap_plugin* plugin, const clap_istream* stream) noexcept;

    static bool gui_is_api_supported_entry(const clap_plugin* plugin, const char* api, bool is_floating) noexcept;
    static bool gui_get_preferred_api_entry(const clap_plugin* plugin, const char** api, bool* is_floating) noexcept;
    static bool gui_create_entry(const clap_plugin* plugin, const char* api, bool is_floating) noexcept;
    static void gui_destroy_entry(const clap_plugin* plugin) noexcept;
    static bool gui_set_scale_entry(const clap_plugin* plugin, double scale) noexcept;
    static bool gui_get_size_entry(const clap_plugin* plugin, std::uint32_t* width, std::uint32_t* height) noexcept;
    static bool gui_can_resize_entry(const clap_plugin* plugin) noexcept;
    static bool gui_get_resize_hints_entry(const clap_plugin* plugin, clap_gui_resize_hints* hints) noexcept;
    static bool gui_adjust_size_entry(const clap_plugin* plugin, std::uint32_t* width, std::uint32_t* height) noexcept;
    static bool gui_set_size_entry(const clap_plugin* plugin, std::uint32_t width, std::uint32_t height) noexcept;
    static bool gui_set_parent_entry(const clap_plugin* plugin, const clap_window* window) noexcept;
    static bool gui_set_transient_entry(const clap_plugin* plugin, const clap_window* window) noexcept;
    static void gui_suggest_title_entry(const clap_plugin* plugin, const char* title) noexcept;
    static bool gui_show_entry(const clap_plugin* plugin) noexcept;
    static bool gui_hide_entry(const clap_plugin* plugin) noexcept;

    clap_plugin_params params_extension_{};
    clap_plugin_audio_ports audio_ports_extension_{};
    clap_plugin_note_ports note_ports_extension_{};
    clap_plugin_state state_extension_{};
    clap_plugin_gui gui_extension_{};
};

}
