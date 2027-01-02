#include "plugin.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <utility>

namespace anachronaut {
namespace {

constexpr std::uint32_t state_version = 4;
constexpr std::size_t state_header_v1_size = 28;
constexpr std::size_t state_header_v2_size = 44;
constexpr std::size_t state_header_v3_size = 52;
constexpr std::size_t state_header_size = 68;
constexpr std::uint32_t max_state_path = 4096;

bool valid_param(ParamId id) noexcept {
    return param_index(id) >= 0;
}

void copy_text(char* destination, std::size_t capacity, const char* source) noexcept {
    if (destination == nullptr || capacity == 0)
        return;
    if (source == nullptr)
        source = "";
    std::snprintf(destination, capacity, "%s", source);
}

bool text_equals(const char* text, const char* expected) noexcept {
    if (text == nullptr || expected == nullptr)
        return false;
    while (*text == ' ' || *text == '\t')
        ++text;
    while (*text != '\0' && *expected != '\0') {
        const auto left = static_cast<unsigned char>(*text);
        const auto right = static_cast<unsigned char>(*expected);
        if (std::tolower(left) != std::tolower(right))
            return false;
        ++text;
        ++expected;
    }
    if (*expected != '\0')
        return false;
    while (*text == ' ' || *text == '\t')
        ++text;
    return *text == '\0';
}

void append_u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8)
        data.push_back(static_cast<std::uint8_t>(value >> shift));
}

void append_u64(std::vector<std::uint8_t>& data, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8)
        data.push_back(static_cast<std::uint8_t>(value >> shift));
}

void append_double(std::vector<std::uint8_t>& data, double value) {
    std::uint64_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value), "unexpected double size");
    std::memcpy(&bits, &value, sizeof(bits));
    append_u64(data, bits);
}

std::uint32_t read_u32(const std::uint8_t* data) noexcept {
    std::uint32_t value = 0;
    for (int shift = 0; shift < 32; shift += 8)
        value |= static_cast<std::uint32_t>(data[shift / 8]) << shift;
    return value;
}

std::uint64_t read_u64(const std::uint8_t* data) noexcept {
    std::uint64_t value = 0;
    for (int shift = 0; shift < 64; shift += 8)
        value |= static_cast<std::uint64_t>(data[shift / 8]) << shift;
    return value;
}

bool write_all(const clap_ostream* stream, const void* data, std::uint64_t size) noexcept {
    if (stream == nullptr || stream->write == nullptr)
        return false;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint64_t offset = 0;
    while (offset < size) {
        const std::int64_t written = stream->write(stream, bytes + offset, size - offset);
        if (written <= 0 || static_cast<std::uint64_t>(written) > size - offset)
            return false;
        offset += static_cast<std::uint64_t>(written);
    }
    return true;
}

bool read_all(const clap_istream* stream, void* data, std::uint64_t size) noexcept {
    if (stream == nullptr || stream->read == nullptr)
        return false;
    auto* bytes = static_cast<std::uint8_t*>(data);
    std::uint64_t offset = 0;
    while (offset < size) {
        const std::int64_t read = stream->read(stream, bytes + offset, size - offset);
        if (read <= 0 || static_cast<std::uint64_t>(read) > size - offset)
            return false;
        offset += static_cast<std::uint64_t>(read);
    }
    return true;
}

template <typename T>
void scale_frames(T* left, T* right, std::size_t frames, double gain) noexcept {
    if (gain == 1.0)
        return;
    for (std::size_t index = 0; index < frames; ++index) {
        if (left != nullptr)
            left[index] = static_cast<T>(left[index] * gain);
        if (right != nullptr)
            right[index] = static_cast<T>(right[index] * gain);
    }
}

template <typename T>
double peak_frames(const T* left, const T* right, std::size_t frames) noexcept {
    double peak = 0.0;
    for (std::size_t index = 0; index < frames; ++index) {
        if (left != nullptr && std::isfinite(left[index]))
            peak = std::max(peak, static_cast<double>(std::abs(left[index])));
        if (right != nullptr && std::isfinite(right[index]))
            peak = std::max(peak, static_cast<double>(std::abs(right[index])));
    }
    return peak;
}

const char* descriptor_features[] = {
    CLAP_PLUGIN_FEATURE_INSTRUMENT,
    CLAP_PLUGIN_FEATURE_SYNTHESIZER,
    nullptr
};

const clap_plugin_descriptor plugin_descriptor = {
    CLAP_VERSION_INIT,
    "com.anachronaut.player",
    "Anachronaut SFZ Player",
    "Andreas Kleinwächter",
    "https://github.com/acealive75/anachronaut-player",
    "",
    "",
    "0.1.0",
    "SFZ-Sampler mit Round Robin, Loop-Modus, Panorama und Volume",
    descriptor_features
};

}

Plugin::Plugin(const clap_host* host) noexcept : host_(host) {
    plugin_.desc = &plugin_descriptor;
    plugin_.plugin_data = this;
    plugin_.init = &Plugin::init_entry;
    plugin_.destroy = &Plugin::destroy_entry;
    plugin_.activate = &Plugin::activate_entry;
    plugin_.deactivate = &Plugin::deactivate_entry;
    plugin_.start_processing = &Plugin::start_processing_entry;
    plugin_.stop_processing = &Plugin::stop_processing_entry;
    plugin_.reset = &Plugin::reset_entry;
    plugin_.process = &Plugin::process_entry;
    plugin_.get_extension = &Plugin::get_extension_entry;
    plugin_.on_main_thread = &Plugin::on_main_thread_entry;

    params_extension_.count = &Plugin::params_count_entry;
    params_extension_.get_info = &Plugin::params_get_info_entry;
    params_extension_.get_value = &Plugin::params_get_value_entry;
    params_extension_.value_to_text = &Plugin::params_value_to_text_entry;
    params_extension_.text_to_value = &Plugin::params_text_to_value_entry;
    params_extension_.flush = &Plugin::params_flush_entry;

    audio_ports_extension_.count = &Plugin::audio_ports_count_entry;
    audio_ports_extension_.get = &Plugin::audio_ports_get_entry;
    note_ports_extension_.count = &Plugin::note_ports_count_entry;
    note_ports_extension_.get = &Plugin::note_ports_get_entry;
    state_extension_.save = &Plugin::state_save_entry;
    state_extension_.load = &Plugin::state_load_entry;

    gui_extension_.is_api_supported = &Plugin::gui_is_api_supported_entry;
    gui_extension_.get_preferred_api = &Plugin::gui_get_preferred_api_entry;
    gui_extension_.create = &Plugin::gui_create_entry;
    gui_extension_.destroy = &Plugin::gui_destroy_entry;
    gui_extension_.set_scale = &Plugin::gui_set_scale_entry;
    gui_extension_.get_size = &Plugin::gui_get_size_entry;
    gui_extension_.can_resize = &Plugin::gui_can_resize_entry;
    gui_extension_.get_resize_hints = &Plugin::gui_get_resize_hints_entry;
    gui_extension_.adjust_size = &Plugin::gui_adjust_size_entry;
    gui_extension_.set_size = &Plugin::gui_set_size_entry;
    gui_extension_.set_parent = &Plugin::gui_set_parent_entry;
    gui_extension_.set_transient = &Plugin::gui_set_transient_entry;
    gui_extension_.suggest_title = &Plugin::gui_suggest_title_entry;
    gui_extension_.show = &Plugin::gui_show_entry;
    gui_extension_.hide = &Plugin::gui_hide_entry;

    loaded_name_ = "Kein SFZ geladen";
    status_text_ = "Über „SFZ laden“ eine Datei auswählen.";
}

Plugin::~Plugin() {
    std::lock_guard<std::mutex> lock(editor_mutex_);
    delete editor_;
    editor_ = nullptr;
}

const clap_plugin_descriptor* Plugin::descriptor() noexcept {
    return &plugin_descriptor;
}

Plugin* Plugin::from(const clap_plugin* plugin) noexcept {
    return plugin != nullptr ? static_cast<Plugin*>(plugin->plugin_data) : nullptr;
}

bool Plugin::init() noexcept {
    if (host_ == nullptr)
        return false;
    if (host_->get_extension != nullptr) {
        host_params_ = static_cast<const clap_host_params*>(host_->get_extension(host_, CLAP_EXT_PARAMS));
        host_state_ = static_cast<const clap_host_state*>(host_->get_extension(host_, CLAP_EXT_STATE));
    }
    engine_.set_sample_rate(sample_rate_);
    engine_.set_envelope_offsets(0.0, 0.0);
    return true;
}

bool Plugin::init_entry(const clap_plugin* plugin) noexcept {
    Plugin* self = from(plugin);
    return self != nullptr && self->init();
}

void Plugin::destroy_entry(const clap_plugin* plugin) noexcept {
    delete from(plugin);
}

bool Plugin::activate(double sample_rate, std::uint32_t, std::uint32_t) noexcept {
    if (!std::isfinite(sample_rate) || sample_rate <= 0.0)
        return false;
    sample_rate_ = std::clamp(sample_rate, 1.0, 384000.0);
    processing_.store(false, std::memory_order_release);
    active_.store(true, std::memory_order_release);
    if (pending_load_) {
        instrument_ = pending_instrument_;
        pending_instrument_.reset();
        pending_load_ = false;
        set_display_instrument(instrument_, display_path_, false);
    }
    engine_instrument_ = nullptr;
    update_engine_instrument();
    engine_.reset();
    last_steady_time_ = -1;
    last_transport_frames_ = 0;
    frame_position_.store(0, std::memory_order_release);
    key_flash_frames_.store(static_cast<std::uint64_t>(
        std::max(1L, std::lround(sample_rate_ * 0.18))), std::memory_order_release);
    output_meter_.store(0.0f, std::memory_order_release);
    clear_key_states();
    parameters_dirty_.store(true, std::memory_order_release);
    return true;
}

bool Plugin::activate_entry(const clap_plugin* plugin, double sample_rate,
                            std::uint32_t min_frames, std::uint32_t max_frames) noexcept {
    Plugin* self = from(plugin);
    return self != nullptr && self->activate(sample_rate, min_frames, max_frames);
}

void Plugin::deactivate() noexcept {
    processing_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_release);
    engine_.reset();
    last_steady_time_ = -1;
    frame_position_.store(0, std::memory_order_release);
    output_meter_.store(0.0f, std::memory_order_release);
    clear_key_states();
}

void Plugin::deactivate_entry(const clap_plugin* plugin) noexcept {
    if (Plugin* self = from(plugin))
        self->deactivate();
}

bool Plugin::start_processing() noexcept {
    if (!active_.load(std::memory_order_acquire))
        return false;
    update_engine_instrument();
    processing_.store(true, std::memory_order_release);
    return true;
}

bool Plugin::start_processing_entry(const clap_plugin* plugin) noexcept {
    Plugin* self = from(plugin);
    return self != nullptr && self->start_processing();
}

void Plugin::stop_processing() noexcept {
    processing_.store(false, std::memory_order_release);
    engine_.reset();
    frame_position_.store(0, std::memory_order_release);
    output_meter_.store(0.0f, std::memory_order_release);
    clear_key_states();
}

void Plugin::stop_processing_entry(const clap_plugin* plugin) noexcept {
    if (Plugin* self = from(plugin))
        self->stop_processing();
}

void Plugin::reset() noexcept {
    engine_.reset();
    last_steady_time_ = -1;
    last_transport_frames_ = 0;
    frame_position_.store(0, std::memory_order_release);
    output_meter_.store(0.0f, std::memory_order_release);
    clear_key_states();
}

void Plugin::reset_entry(const clap_plugin* plugin) noexcept {
    if (Plugin* self = from(plugin))
        self->reset();
}

void Plugin::clear_audio(const clap_process& process_data) noexcept {
    if (process_data.audio_outputs == nullptr)
        return;
    for (std::uint32_t port = 0; port < process_data.audio_outputs_count; ++port) {
        clap_audio_buffer& buffer = process_data.audio_outputs[port];
        buffer.constant_mask = 0;
        for (std::uint32_t channel = 0; channel < buffer.channel_count; ++channel) {
            if (buffer.data32 != nullptr && buffer.data32[channel] != nullptr)
                std::fill_n(buffer.data32[channel], process_data.frames_count, 0.0f);
            if (buffer.data64 != nullptr && buffer.data64[channel] != nullptr)
                std::fill_n(buffer.data64[channel], process_data.frames_count, 0.0);
        }
    }
}

void Plugin::render_segment(const clap_process& process_data, std::uint32_t start,
                            std::uint32_t frames) noexcept {
    if (frames == 0)
        return;
    if (process_data.audio_outputs_count == 0 || process_data.audio_outputs == nullptr) {
        engine_.render_add_float(nullptr, nullptr, frames);
        update_output_meter(0.0, frames);
        return;
    }
    clap_audio_buffer& buffer = process_data.audio_outputs[0];
    if (buffer.channel_count == 0) {
        engine_.render_add_float(nullptr, nullptr, frames);
        update_output_meter(0.0, frames);
        return;
    }
    const double output_gain = std::pow(10.0,
        volume_db_.load(std::memory_order_acquire) / 20.0);
    if (buffer.data32 != nullptr && buffer.data32[0] != nullptr) {
        float* left = buffer.data32[0] + start;
        float* right = buffer.channel_count > 1 && buffer.data32[1] != nullptr
            ? buffer.data32[1] + start : nullptr;
        engine_.render_add_float(left, right, frames);
        scale_frames(left, right, frames, output_gain);
        update_output_meter(peak_frames(left, right, frames), frames);
    } else if (buffer.data64 != nullptr && buffer.data64[0] != nullptr) {
        double* left = buffer.data64[0] + start;
        double* right = buffer.channel_count > 1 && buffer.data64[1] != nullptr
            ? buffer.data64[1] + start : nullptr;
        engine_.render_add_double(left, right, frames);
        scale_frames(left, right, frames, output_gain);
        update_output_meter(peak_frames(left, right, frames), frames);
    } else {
        engine_.render_add_float(nullptr, nullptr, frames);
        update_output_meter(0.0, frames);
    }
}

void Plugin::update_output_meter(double peak, std::uint32_t frames) noexcept {
    const double decay = std::exp(-static_cast<double>(frames) / (sample_rate_ * 0.18));
    const double previous = output_meter_.load(std::memory_order_acquire) * decay;
    const double current = std::isfinite(peak) ? std::max(0.0, peak) : 0.0;
    output_meter_.store(static_cast<float>(std::max(previous, current)),
        std::memory_order_release);
}

void Plugin::handle_note(const clap_event_note* note, bool on) noexcept {
    if (note == nullptr || note->port_index > 0)
        return;
    if (on) {
        if (note->channel < 0 || note->channel > 15 || note->key < 0 || note->key > 127)
            return;
        const int velocity = static_cast<int>(std::lround(std::clamp(note->velocity, 0.0, 1.0) * 127.0));
        if (velocity > 0)
            handle_engine_note_on(note->key, velocity, note->channel, note->note_id);
        return;
    }
    if (note->key < 0) {
        handle_all_notes_off();
        return;
    }
    if (note->key > 127 || note->channel > 15)
        return;
    handle_engine_note_off(note->key, note->channel, note->note_id);
}

void Plugin::handle_midi(const clap_event_midi* midi) noexcept {
    if (midi == nullptr || midi->port_index > 0)
        return;
    const std::uint8_t status = midi->data[0] & 0xf0;
    const std::uint8_t channel = midi->data[0] & 0x0f;
    const int key = midi->data[1] & 0x7f;
    const int velocity = midi->data[2] & 0x7f;
    if (status == 0x90 && velocity > 0) {
        handle_engine_note_on(key, velocity, channel, -1);
    } else if (status == 0x80 || (status == 0x90 && velocity == 0)) {
        handle_engine_note_off(key, channel, -1);
    } else if (status == 0xb0 && (key == 64 || key == 66)) {
        handle_pedal(key, velocity >= 64, channel);
    } else if (status == 0xb0 && (key == 120 || key == 123)) {
        handle_all_notes_off();
    }
}

void Plugin::handle_pedal(int controller, bool down, int channel) noexcept {
    if (channel < 0 || channel > 15)
        return;
    if (controller == 64) {
        sustain_pedal_down_[channel].store(down, std::memory_order_release);
        engine_.set_sustain_pedal(channel, down);
        bool any = false;
        for (const auto& pedal : sustain_pedal_down_)
            any = any || pedal.load(std::memory_order_acquire);
        sustain_pedal_active_.store(any, std::memory_order_release);
    } else if (controller == 66) {
        sostenuto_pedal_down_[channel].store(down, std::memory_order_release);
        engine_.set_sostenuto_pedal(channel, down);
        bool any = false;
        for (const auto& pedal : sostenuto_pedal_down_)
            any = any || pedal.load(std::memory_order_acquire);
        sostenuto_pedal_active_.store(any, std::memory_order_release);
    } else {
        return;
    }
    update_key_states_from_engine();
}

void Plugin::handle_engine_note_on(int key, int velocity, int channel, int note_id) noexcept {
    if (key < 0 || key > 127)
        return;
    const bool latch = latch_enabled_.load(std::memory_order_acquire);
    if (latch && key_latched_[key].load(std::memory_order_acquire)) {
        release_latched_key(key);
        return;
    }
    if (!velocity_enabled_.load(std::memory_order_acquire))
        velocity = 127;
    engine_.note_on(key, velocity, channel, note_id);
    if (latch)
        key_latched_[key].store(true, std::memory_order_release);
    set_key_state(key, true);
}

void Plugin::handle_engine_note_off(int key, int channel, int note_id) noexcept {
    if (key < 0 || key > 127)
        return;
    if (latch_enabled_.load(std::memory_order_acquire) &&
        key_latched_[key].load(std::memory_order_acquire))
        return;
    engine_.note_off(key, channel, note_id);
    set_key_state(key, engine_.key_held(key));
}

void Plugin::release_latched_key(int key) noexcept {
    if (key < 0 || key > 127 ||
        !key_latched_[key].exchange(false, std::memory_order_acq_rel))
        return;
    engine_.note_off(key, -1, -1);
    set_key_state(key, engine_.key_held(key));
}

void Plugin::release_latched_notes() noexcept {
    for (int key = 0; key < 128; ++key)
        release_latched_key(key);
}

void Plugin::process_latch_release() noexcept {
    if (latch_release_requested_.exchange(false, std::memory_order_acq_rel))
        release_latched_notes();
}

void Plugin::set_key_state(int key, bool on) noexcept {
    if (key < 0 || key > 127)
        return;
    const bool was_active = key_active_[key].exchange(on, std::memory_order_acq_rel);
    if (!on && !was_active)
        return;
    const std::uint64_t now = frame_position_.load(std::memory_order_acquire);
    const std::uint64_t flash = key_flash_frames_.load(std::memory_order_acquire);
    key_flash_until_[key].store(now + flash, std::memory_order_release);
}

void Plugin::update_key_states_from_engine() noexcept {
    for (int key = 0; key < 128; ++key) {
        const bool latched = key_latched_[key].load(std::memory_order_acquire);
        set_key_state(key, latched || engine_.key_held(key));
    }
}

void Plugin::clear_key_states() noexcept {
    for (int key = 0; key < 128; ++key) {
        key_active_[key].store(false, std::memory_order_release);
        key_flash_until_[key].store(0, std::memory_order_release);
        key_latched_[key].store(false, std::memory_order_release);
    }
    gui_note_queue_.tail.store(gui_note_queue_.head.load(std::memory_order_acquire),
        std::memory_order_release);
    gui_all_notes_off_.store(false, std::memory_order_release);
    latch_release_requested_.store(false, std::memory_order_release);
    clear_pedal_states();
}

void Plugin::clear_pedal_states() noexcept {
    for (std::size_t channel = 0; channel < sustain_pedal_down_.size(); ++channel) {
        sustain_pedal_down_[channel].store(false, std::memory_order_release);
        sostenuto_pedal_down_[channel].store(false, std::memory_order_release);
    }
    sustain_pedal_active_.store(false, std::memory_order_release);
    sostenuto_pedal_active_.store(false, std::memory_order_release);
}

void Plugin::handle_all_notes_off() noexcept {
    engine_.all_notes_off();
    const std::uint64_t now = frame_position_.load(std::memory_order_acquire);
    const std::uint64_t flash = key_flash_frames_.load(std::memory_order_acquire);
    for (int key = 0; key < 128; ++key) {
        key_latched_[key].store(false, std::memory_order_release);
        if (key_active_[key].exchange(false, std::memory_order_acq_rel))
            key_flash_until_[key].store(now + flash, std::memory_order_release);
    }
    latch_release_requested_.store(false, std::memory_order_release);
}

void Plugin::enqueue_gui_note(int key, bool on, int velocity) noexcept {
    if (key < 0 || key > 127)
        return;
    const std::uint64_t head = gui_note_queue_.head.load(std::memory_order_relaxed);
    const std::uint64_t tail = gui_note_queue_.tail.load(std::memory_order_acquire);
    if (head - tail >= GuiNoteQueue::capacity) {
        if (!on)
            gui_all_notes_off_.store(true, std::memory_order_release);
        return;
    }
    gui_note_queue_.events[head % GuiNoteQueue::capacity] = GuiNoteEvent{
        static_cast<std::uint8_t>(key),
        static_cast<std::uint8_t>(std::clamp(velocity, 0, 127)),
        on
    };
    gui_note_queue_.head.store(head + 1, std::memory_order_release);
}

void Plugin::drain_gui_notes() noexcept {
    if (gui_all_notes_off_.exchange(false, std::memory_order_acq_rel))
        handle_all_notes_off();
    while (true) {
        const std::uint64_t tail = gui_note_queue_.tail.load(std::memory_order_relaxed);
        if (tail == gui_note_queue_.head.load(std::memory_order_acquire))
            break;
        const GuiNoteEvent event = gui_note_queue_.events[tail % GuiNoteQueue::capacity];
        if (event.on) {
            handle_engine_note_on(event.key, event.velocity, 0, -1);
        } else {
            handle_engine_note_off(event.key, 0, -1);
        }
        gui_note_queue_.tail.store(tail + 1, std::memory_order_release);
    }
}

void Plugin::handle_event(const clap_event_header* header) noexcept {
    if (header == nullptr || header->space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;
    if (header->type == CLAP_EVENT_NOTE_ON && header->size >= sizeof(clap_event_note)) {
        handle_note(reinterpret_cast<const clap_event_note*>(header), true);
    } else if (header->type == CLAP_EVENT_NOTE_OFF && header->size >= sizeof(clap_event_note)) {
        handle_note(reinterpret_cast<const clap_event_note*>(header), false);
    } else if (header->type == CLAP_EVENT_MIDI && header->size >= sizeof(clap_event_midi)) {
        handle_midi(reinterpret_cast<const clap_event_midi*>(header));
    } else if (header->type == CLAP_EVENT_PARAM_VALUE && header->size >= sizeof(clap_event_param_value)) {
        const auto& event = *reinterpret_cast<const clap_event_param_value*>(header);
        const ParamId id = static_cast<ParamId>(event.param_id);
        if (valid_param(id)) {
            apply_parameter(id, event.value);
            apply_pending_parameters();
        }
    }
}

void Plugin::handle_transport(std::int64_t steady_time, std::uint32_t frames) noexcept {
    if (steady_time < 0) {
        last_steady_time_ = -1;
        last_transport_frames_ = 0;
        return;
    }
    if (last_steady_time_ >= 0 &&
        (steady_time < last_steady_time_ ||
         steady_time > last_steady_time_ + static_cast<std::int64_t>(last_transport_frames_)))
        handle_all_notes_off();
    last_steady_time_ = steady_time;
    last_transport_frames_ = frames;
}

clap_process_status Plugin::process(const clap_process* process_data) noexcept {
    if (process_data == nullptr || !active_.load(std::memory_order_acquire) ||
        !processing_.load(std::memory_order_acquire))
        return CLAP_PROCESS_ERROR;
    const std::uint64_t block_start = frame_position_.load(std::memory_order_acquire);
    update_engine_instrument();
    apply_pending_parameters();
    drain_parameter_queue(process_data->out_events);
    handle_transport(process_data->steady_time, process_data->frames_count);
    process_latch_release();
    drain_gui_notes();
    clear_audio(*process_data);

    std::uint32_t frame = 0;
    if (process_data->in_events != nullptr && process_data->in_events->size != nullptr &&
        process_data->in_events->get != nullptr) {
        const std::uint32_t count = process_data->in_events->size(process_data->in_events);
        for (std::uint32_t index = 0; index < count; ++index) {
            const clap_event_header* header = process_data->in_events->get(process_data->in_events, index);
            if (header == nullptr)
                continue;
            const std::uint32_t event_frame = std::min(header->time, process_data->frames_count);
            if (event_frame > frame) {
                render_segment(*process_data, frame, event_frame - frame);
                frame = event_frame;
            }
            handle_event(header);
        }
    }
    if (frame < process_data->frames_count)
        render_segment(*process_data, frame, process_data->frames_count - frame);
    frame_position_.store(block_start + process_data->frames_count, std::memory_order_release);
    return CLAP_PROCESS_CONTINUE;
}

clap_process_status Plugin::process_entry(const clap_plugin* plugin,
                                           const clap_process* process_data) noexcept {
    Plugin* self = from(plugin);
    return self != nullptr ? self->process(process_data) : CLAP_PROCESS_ERROR;
}

void Plugin::on_main_thread() noexcept {
    refresh_editor();
}

void Plugin::on_main_thread_entry(const clap_plugin* plugin) noexcept {
    if (Plugin* self = from(plugin))
        self->on_main_thread();
}

const void* Plugin::get_extension(const char* id) const noexcept {
    if (id == nullptr)
        return nullptr;
    if (std::strcmp(id, CLAP_EXT_PARAMS) == 0)
        return &params_extension_;
    if (std::strcmp(id, CLAP_EXT_AUDIO_PORTS) == 0)
        return &audio_ports_extension_;
    if (std::strcmp(id, CLAP_EXT_NOTE_PORTS) == 0)
        return &note_ports_extension_;
    if (std::strcmp(id, CLAP_EXT_STATE) == 0)
        return &state_extension_;
    if (std::strcmp(id, CLAP_EXT_GUI) == 0)
        return &gui_extension_;
    return nullptr;
}

const void* Plugin::get_extension_entry(const clap_plugin* plugin, const char* id) noexcept {
    Plugin* self = from(plugin);
    return self != nullptr ? self->get_extension(id) : nullptr;
}


double Plugin::parameter_value(ParamId id) const noexcept {
    switch (id) {
        case ParamId::attack_offset:
            return attack_ms_.load(std::memory_order_acquire);
        case ParamId::release_offset:
            return release_ms_.load(std::memory_order_acquire);
        case ParamId::loop_mode:
            return loop_mode_.load(std::memory_order_acquire);
        case ParamId::panorama:
            return panorama_.load(std::memory_order_acquire);
        case ParamId::volume_db:
            return volume_db_.load(std::memory_order_acquire);
        case ParamId::latch_enabled:
            return latch_enabled_.load(std::memory_order_acquire) ? 1.0 : 0.0;
        case ParamId::velocity_enabled:
            return velocity_enabled_.load(std::memory_order_acquire) ? 1.0 : 0.0;
    }
    return 0.0;
}

void Plugin::apply_parameter(ParamId id, double value) noexcept {
    if (!valid_param(id))
        return;
    value = coerce_param(id, value);
    switch (id) {
        case ParamId::attack_offset:
            attack_ms_.store(value, std::memory_order_release);
            break;
        case ParamId::release_offset:
            release_ms_.store(value, std::memory_order_release);
            break;
        case ParamId::loop_mode:
            loop_mode_.store(value, std::memory_order_release);
            break;
        case ParamId::panorama:
            panorama_.store(value, std::memory_order_release);
            break;
        case ParamId::volume_db:
            volume_db_.store(value, std::memory_order_release);
            break;
        case ParamId::latch_enabled:
            latch_enabled_.store(value >= 0.5, std::memory_order_release);
            if (value < 0.5)
                latch_release_requested_.store(true, std::memory_order_release);
            break;
        case ParamId::velocity_enabled:
            velocity_enabled_.store(value >= 0.5, std::memory_order_release);
            break;
    }
    parameters_dirty_.store(true, std::memory_order_release);
    const int index = param_index(id);
    parameter_epochs_[index].fetch_add(1, std::memory_order_acq_rel);
    notify_editor();
}

void Plugin::apply_pending_parameters() noexcept {
    if (!parameters_dirty_.exchange(false, std::memory_order_acq_rel))
        return;
    engine_.set_envelope_offsets(attack_ms_.load(std::memory_order_acquire) / 1000.0,
                                 release_ms_.load(std::memory_order_acquire) / 1000.0);
    const auto loop = static_cast<LoopOverride>(static_cast<int>(
        loop_mode_.load(std::memory_order_acquire)));
    engine_.set_loop_override(loop);
    engine_.set_panorama(panorama_.load(std::memory_order_acquire) / 100.0);
}

void Plugin::begin_parameter_gesture(ParamId id) noexcept {
    if (!valid_param(id))
        return;
    const int index = param_index(id);
    gui_gesture_active_[index].store(true, std::memory_order_release);
    enqueue_parameter_event(ParameterEventType::begin, id, parameter_value(id), 0);
}

void Plugin::set_parameter_from_gui(ParamId id, double value) noexcept {
    if (!valid_param(id))
        return;
    value = coerce_param(id, value);
    switch (id) {
        case ParamId::attack_offset:
            attack_ms_.store(value, std::memory_order_release);
            break;
        case ParamId::release_offset:
            release_ms_.store(value, std::memory_order_release);
            break;
        case ParamId::loop_mode:
            loop_mode_.store(value, std::memory_order_release);
            break;
        case ParamId::panorama:
            panorama_.store(value, std::memory_order_release);
            break;
        case ParamId::volume_db:
            volume_db_.store(value, std::memory_order_release);
            break;
        case ParamId::latch_enabled:
            latch_enabled_.store(value >= 0.5, std::memory_order_release);
            if (value < 0.5)
                latch_release_requested_.store(true, std::memory_order_release);
            break;
        case ParamId::velocity_enabled:
            velocity_enabled_.store(value >= 0.5, std::memory_order_release);
            break;
    }
    parameters_dirty_.store(true, std::memory_order_release);
    const int index = param_index(id);
    const std::uint64_t epoch = parameter_epochs_[index].fetch_add(1, std::memory_order_acq_rel) + 1;
    enqueue_parameter_event(ParameterEventType::value, id, value, epoch);
    if (host_state_ != nullptr && host_state_->mark_dirty != nullptr)
        host_state_->mark_dirty(host_);
    request_flush();
    notify_editor();
}

void Plugin::end_parameter_gesture(ParamId id) noexcept {
    if (!valid_param(id))
        return;
    const int index = param_index(id);
    gui_gesture_active_[index].store(false, std::memory_order_release);
    enqueue_parameter_event(ParameterEventType::end, id, parameter_value(id), 0);
}

void Plugin::request_flush() noexcept {
    if (host_params_ != nullptr && host_params_->request_flush != nullptr)
        host_params_->request_flush(host_);
    if (host_ != nullptr && host_->request_callback != nullptr)
        host_->request_callback(host_);
}

void Plugin::enqueue_parameter_event(ParameterEventType type, ParamId id, double value,
                                     std::uint64_t epoch) noexcept {
    const std::uint64_t head = parameter_queue_.head.load(std::memory_order_relaxed);
    const std::uint64_t tail = parameter_queue_.tail.load(std::memory_order_acquire);
    if (head - tail >= ParameterQueue::capacity) {
        if (type == ParameterEventType::value) {
            const int index = param_index(id);
            overflow_values_[index].store(value, std::memory_order_release);
            overflow_epochs_[index].store(epoch, std::memory_order_release);
        }
        request_flush();
        return;
    }
    parameter_queue_.events[head % ParameterQueue::capacity] = ParameterEvent{type, id, value, epoch};
    parameter_queue_.head.store(head + 1, std::memory_order_release);
    request_flush();
}

bool Plugin::emit_parameter_value(ParamId id, double value, std::uint64_t epoch,
                                  const clap_output_events* out) noexcept {
    const int index = param_index(id);
    if (index < 0 || epoch == 0 || epoch <= sent_value_epochs_[index] ||
        epoch != parameter_epochs_[index].load(std::memory_order_acquire))
        return true;
    if (out == nullptr || out->try_push == nullptr)
        return false;
    clap_event_param_value event{};
    event.header.size = sizeof(event);
    event.header.time = 0;
    event.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    event.header.type = CLAP_EVENT_PARAM_VALUE;
    event.header.flags = CLAP_EVENT_IS_LIVE;
    event.param_id = static_cast<clap_id>(id);
    event.cookie = nullptr;
    event.note_id = -1;
    event.port_index = -1;
    event.channel = -1;
    event.key = -1;
    event.value = value;
    if (!out->try_push(out, &event.header))
        return false;
    sent_value_epochs_[index] = epoch;
    return true;
}

bool Plugin::emit_parameter_gesture(ParamId id, bool begin,
                                    const clap_output_events* out) noexcept {
    const int index = param_index(id);
    if (index < 0 || host_gesture_active_[index] == begin)
        return true;
    if (out == nullptr || out->try_push == nullptr)
        return false;
    clap_event_param_gesture event{};
    event.header.size = sizeof(event);
    event.header.time = 0;
    event.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    event.header.type = static_cast<std::uint16_t>(begin ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END);
    event.header.flags = CLAP_EVENT_IS_LIVE;
    event.param_id = static_cast<clap_id>(id);
    if (!out->try_push(out, &event.header))
        return false;
    host_gesture_active_[index] = begin;
    return true;
}

bool Plugin::reconcile_parameter_gestures(const clap_output_events* out) noexcept {
    for (std::uint32_t index = 0; index < param_count; ++index) {
        const bool desired = gui_gesture_active_[index].load(std::memory_order_acquire);
        if (desired == host_gesture_active_[index])
            continue;
        if (!emit_parameter_gesture(param_id_from_index(index), desired, out))
            return false;
    }
    return true;
}

void Plugin::drain_parameter_queue(const clap_output_events* out) noexcept {
    if (parameter_queue_lock_.test_and_set(std::memory_order_acquire))
        return;
    struct Unlock {
        std::atomic_flag& flag;
        ~Unlock() { flag.clear(std::memory_order_release); }
    } unlock{parameter_queue_lock_};

    while (true) {
        const std::uint64_t tail = parameter_queue_.tail.load(std::memory_order_relaxed);
        if (tail == parameter_queue_.head.load(std::memory_order_acquire))
            break;
        const ParameterEvent& event = parameter_queue_.events[tail % ParameterQueue::capacity];
        bool pushed = false;
        switch (event.type) {
            case ParameterEventType::begin:
                pushed = emit_parameter_gesture(event.id, true, out);
                break;
            case ParameterEventType::value:
                pushed = emit_parameter_value(event.id, event.value, event.epoch, out);
                break;
            case ParameterEventType::end:
                pushed = emit_parameter_gesture(event.id, false, out);
                break;
        }
        if (!pushed)
            return;
        parameter_queue_.tail.store(tail + 1, std::memory_order_release);
    }

    for (std::uint32_t index = 0; index < param_count; ++index) {
        const std::uint64_t epoch = overflow_epochs_[index].load(std::memory_order_acquire);
        if (epoch == 0 || epoch <= sent_value_epochs_[index])
            continue;
        const ParamId id = param_id_from_index(index);
        if (!emit_parameter_value(id, overflow_values_[index].load(std::memory_order_acquire), epoch, out))
            return;
    }
    (void)reconcile_parameter_gestures(out);
}

void Plugin::update_engine_instrument() noexcept {
    const Instrument* current = instrument_.get();
    if (engine_instrument_ != current) {
        engine_.set_instrument(current);
        engine_instrument_ = current;
        clear_pedal_states();
    }
    if (engine_sample_rate_ != sample_rate_) {
        engine_.set_sample_rate(sample_rate_);
        engine_sample_rate_ = sample_rate_;
    }
    apply_pending_parameters();
}

void Plugin::set_display_instrument(const std::shared_ptr<const Instrument>& instrument,
                                    const std::string& path, bool pending) noexcept {
    display_path_ = path;
    if (instrument == nullptr) {
        loaded_name_ = "Kein SFZ geladen";
        status_text_ = "Über „SFZ laden“ eine Datei auswählen.";
        loaded_regions_.store(0, std::memory_order_release);
        return;
    }
    loaded_name_ = instrument->name.empty() ? "SFZ-Instrument" : instrument->name;
    loaded_regions_.store(static_cast<std::uint32_t>(instrument->regions.size()), std::memory_order_release);
    status_text_ = std::to_string(instrument->regions.size()) + " Regionen";
    if (!instrument->warnings.empty())
        status_text_ += " · " + std::to_string(instrument->warnings.size()) + " Hinweise";
    if (pending)
        status_text_ += " · Audio-Neustart erforderlich";
}

bool Plugin::load_sfz_file(const std::string& utf8_path) noexcept {
    try {
        if (utf8_path.empty()) {
            status_text_ = "Bitte eine SFZ-Datei auswählen.";
            notify_editor();
            return false;
        }
        LoadResult result = load_sfz(std::filesystem::u8path(utf8_path));
        if (!result.ok()) {
            status_text_ = result.error.empty() ? "SFZ-Datei konnte nicht geladen werden." : result.error;
            notify_editor();
            return false;
        }
        if (processing_.load(std::memory_order_acquire)) {
            pending_instrument_ = result.instrument;
            pending_load_ = true;
            set_display_instrument(pending_instrument_, utf8_path, true);
            if (host_ != nullptr && host_->request_restart != nullptr)
                host_->request_restart(host_);
        } else {
            instrument_ = result.instrument;
            pending_instrument_.reset();
            pending_load_ = false;
            set_display_instrument(instrument_, utf8_path, false);
            engine_instrument_ = nullptr;
            update_engine_instrument();
        }
        if (host_state_ != nullptr && host_state_->mark_dirty != nullptr)
            host_state_->mark_dirty(host_);
        notify_editor();
        return true;
    } catch (const std::exception& error) {
        status_text_ = std::string("SFZ-Fehler: ") + error.what();
    } catch (...) {
        status_text_ = "SFZ-Datei konnte nicht geladen werden.";
    }
    notify_editor();
    return false;
}

void Plugin::load_sfz_from_gui(const char* utf8_path) noexcept {
    (void)load_sfz_file(utf8_path != nullptr ? utf8_path : "");
}

const char* Plugin::loaded_name() const noexcept {
    return loaded_name_.c_str();
}

const char* Plugin::status_text() const noexcept {
    return status_text_.c_str();
}

std::uint32_t Plugin::loaded_region_count() const noexcept {
    return loaded_regions_.load(std::memory_order_acquire);
}

double Plugin::output_level() const noexcept {
    return output_meter_.load(std::memory_order_acquire);
}

double Plugin::keyboard_level(int key) const noexcept {
    if (key < 0 || key > 127)
        return 0.0;
    if (key_active_[key].load(std::memory_order_acquire))
        return 1.0;
    const std::uint64_t now = frame_position_.load(std::memory_order_acquire);
    const std::uint64_t until = key_flash_until_[key].load(std::memory_order_acquire);
    const std::uint64_t flash = key_flash_frames_.load(std::memory_order_acquire);
    if (flash == 0 || now >= until)
        return 0.0;
    return std::clamp(static_cast<double>(until - now) / static_cast<double>(flash), 0.0, 1.0);
}

bool Plugin::latch_enabled() const noexcept {
    return latch_enabled_.load(std::memory_order_acquire);
}

void Plugin::set_latch_enabled(bool enabled) noexcept {
    set_parameter_from_gui(ParamId::latch_enabled, enabled ? 1.0 : 0.0);
}

bool Plugin::velocity_enabled() const noexcept {
    return velocity_enabled_.load(std::memory_order_acquire);
}

void Plugin::set_velocity_enabled(bool enabled) noexcept {
    set_parameter_from_gui(ParamId::velocity_enabled, enabled ? 1.0 : 0.0);
}

bool Plugin::sustain_pedal_active() const noexcept {
    return sustain_pedal_active_.load(std::memory_order_acquire);
}

bool Plugin::sostenuto_pedal_active() const noexcept {
    return sostenuto_pedal_active_.load(std::memory_order_acquire);
}

void Plugin::gui_note_on(int key, int velocity) noexcept {
    if (!processing_.load(std::memory_order_acquire))
        return;
    enqueue_gui_note(key, true, velocity);
    if (!processing_.load(std::memory_order_acquire))
        enqueue_gui_note(key, false, 0);
}

void Plugin::gui_note_off(int key) noexcept {
    if (!processing_.load(std::memory_order_acquire))
        return;
    enqueue_gui_note(key, false, 0);
}

void Plugin::notify_editor() noexcept {
    editor_refresh_pending_.store(true, std::memory_order_release);
    if (host_ != nullptr && host_->request_callback != nullptr)
        host_->request_callback(host_);
}

void Plugin::refresh_editor() noexcept {
    std::lock_guard<std::mutex> lock(editor_mutex_);
    if (editor_ != nullptr && editor_refresh_pending_.exchange(false, std::memory_order_acq_rel))
        editor_->refresh();
}


std::uint32_t Plugin::params_count_entry(const clap_plugin*) noexcept {
    return param_count;
}

bool Plugin::params_get_info_entry(const clap_plugin* plugin, std::uint32_t index,
                                   clap_param_info* info) noexcept {
    if (from(plugin) == nullptr || info == nullptr || index >= param_count)
        return false;
    const ParamId id = param_id_from_index(index);
    *info = clap_param_info{};
    info->id = static_cast<clap_id>(id);
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_REQUIRES_PROCESS;
    if (id == ParamId::loop_mode || is_toggle_param(id))
        info->flags |= CLAP_PARAM_IS_STEPPED;
    info->cookie = nullptr;
    copy_text(info->name, sizeof(info->name), param_name(id));
    copy_text(info->module, sizeof(info->module), param_module(id));
    info->min_value = param_min(id);
    info->max_value = param_max(id);
    info->default_value = param_default(id);
    return true;
}

bool Plugin::params_get_value_entry(const clap_plugin* plugin, clap_id id, double* value) noexcept {
    Plugin* self = from(plugin);
    const ParamId param = static_cast<ParamId>(id);
    if (self == nullptr || value == nullptr || !valid_param(param))
        return false;
    *value = self->parameter_value(param);
    return true;
}

bool Plugin::params_value_to_text_entry(const clap_plugin* plugin, clap_id id, double value,
                                        char* out, std::uint32_t capacity) noexcept {
    const ParamId param = static_cast<ParamId>(id);
    if (from(plugin) == nullptr || out == nullptr || capacity == 0 || !valid_param(param))
        return false;
    value = coerce_param(param, value);
    if (param == ParamId::latch_enabled) {
        copy_text(out, capacity, value >= 0.5 ? "Ein" : "Aus");
        return true;
    }
    if (param == ParamId::velocity_enabled) {
        copy_text(out, capacity, value >= 0.5 ? "An" : "127");
        return true;
    }
    if (param == ParamId::loop_mode) {
        switch (static_cast<int>(value)) {
            case 1: copy_text(out, capacity, "Ein"); break;
            case 2: copy_text(out, capacity, "Aus"); break;
            default: copy_text(out, capacity, "Auto"); break;
        }
        return true;
    }
    if (param == ParamId::volume_db) {
        std::snprintf(out, capacity, "%.1f dB", value);
        return true;
    }
    if (param == ParamId::panorama) {
        const int displayed = static_cast<int>(std::lround(value));
        if (displayed == 0)
            copy_text(out, capacity, "Mitte");
        else
            std::snprintf(out, capacity, "%d %% %s", std::abs(displayed),
                displayed < 0 ? "links" : "rechts");
        return true;
    }
    std::snprintf(out, capacity, "%.0f ms", value);
    return true;
}

bool Plugin::params_text_to_value_entry(const clap_plugin* plugin, clap_id id,
                                        const char* text, double* value) noexcept {
    const ParamId param = static_cast<ParamId>(id);
    if (from(plugin) == nullptr || text == nullptr || value == nullptr || !valid_param(param))
        return false;
    while (*text == ' ' || *text == '\t')
        ++text;
    if (*text == '\0')
        return false;
    if (param == ParamId::latch_enabled) {
        if (text_equals(text, "ein") || text_equals(text, "an") || text_equals(text, "on")) {
            *value = 1.0;
            return true;
        }
        if (text_equals(text, "aus") || text_equals(text, "off")) {
            *value = 0.0;
            return true;
        }
    }
    if (param == ParamId::velocity_enabled) {
        if (text_equals(text, "an") || text_equals(text, "ein") || text_equals(text, "on")) {
            *value = 1.0;
            return true;
        }
        if (text_equals(text, "127") || text_equals(text, "aus") || text_equals(text, "off")) {
            *value = 0.0;
            return true;
        }
    }
    if (param == ParamId::loop_mode) {
        if (text_equals(text, "auto")) {
            *value = 0.0;
            return true;
        }
        if (text_equals(text, "ein")) {
            *value = 1.0;
            return true;
        }
        if (text_equals(text, "aus")) {
            *value = 2.0;
            return true;
        }
    }
    if (param == ParamId::panorama) {
        if (text_equals(text, "mitte")) {
            *value = 0.0;
            return true;
        }
        if (text_equals(text, "links")) {
            *value = -100.0;
            return true;
        }
        if (text_equals(text, "rechts")) {
            *value = 100.0;
            return true;
        }
    }
    char* end = nullptr;
    errno = 0;
    double parsed = std::strtod(text, &end);
    if (end == text || errno == ERANGE || !std::isfinite(parsed))
        return false;
    while (*end == ' ' || *end == '\t')
        ++end;
    if ((param == ParamId::attack_offset || param == ParamId::release_offset) &&
        std::strncmp(end, "ms", 2) == 0)
        end += 2;
    if (param == ParamId::volume_db &&
        (std::strncmp(end, "dB", 2) == 0 || std::strncmp(end, "db", 2) == 0 ||
         std::strncmp(end, "DB", 2) == 0 || std::strncmp(end, "Db", 2) == 0))
        end += 2;
    while (*end == ' ' || *end == '\t')
        ++end;
    if (param == ParamId::panorama && *end == '%') {
        ++end;
        while (*end == ' ' || *end == '\t')
            ++end;
    }
    if (param == ParamId::panorama && *end != '\0') {
        if (text_equals(end, "links"))
            parsed = -std::abs(parsed);
        else if (text_equals(end, "rechts"))
            parsed = std::abs(parsed);
        else
            return false;
        end += std::strlen(end);
    }
    if (*end != '\0')
        return false;
    *value = coerce_param(param, parsed);
    return true;
}

void Plugin::params_flush_entry(const clap_plugin* plugin, const clap_input_events* in,
                                const clap_output_events* out) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return;
    self->drain_parameter_queue(out);
    if (in == nullptr || in->size == nullptr || in->get == nullptr)
        return;
    const std::uint32_t count = in->size(in);
    for (std::uint32_t index = 0; index < count; ++index) {
        const clap_event_header* header = in->get(in, index);
        if (header != nullptr && header->space_id == CLAP_CORE_EVENT_SPACE_ID &&
            header->type == CLAP_EVENT_PARAM_VALUE && header->size >= sizeof(clap_event_param_value)) {
            const auto& event = *reinterpret_cast<const clap_event_param_value*>(header);
            const ParamId id = static_cast<ParamId>(event.param_id);
            if (valid_param(id))
                self->apply_parameter(id, event.value);
        }
    }
}

std::uint32_t Plugin::audio_ports_count_entry(const clap_plugin* plugin, bool is_input) noexcept {
    return from(plugin) != nullptr && !is_input ? 1 : 0;
}

bool Plugin::audio_ports_get_entry(const clap_plugin* plugin, std::uint32_t index, bool is_input,
                                   clap_audio_port_info* info) noexcept {
    if (from(plugin) == nullptr || info == nullptr || is_input || index != 0)
        return false;
    *info = clap_audio_port_info{};
    info->id = 0;
    copy_text(info->name, sizeof(info->name), "Audio Output");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}

std::uint32_t Plugin::note_ports_count_entry(const clap_plugin* plugin, bool is_input) noexcept {
    return from(plugin) != nullptr && is_input ? 1 : 0;
}

bool Plugin::note_ports_get_entry(const clap_plugin* plugin, std::uint32_t index, bool is_input,
                                  clap_note_port_info* info) noexcept {
    if (from(plugin) == nullptr || info == nullptr || !is_input || index != 0)
        return false;
    *info = clap_note_port_info{};
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_MIDI;
    copy_text(info->name, sizeof(info->name), "Note Input");
    return true;
}

bool Plugin::state_save_entry(const clap_plugin* plugin, const clap_ostream* stream) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr || stream == nullptr || stream->write == nullptr)
        return false;
    try {
        const std::string& path = self->display_path_;
        if (path.size() > max_state_path)
            return false;
        std::vector<std::uint8_t> data;
        data.reserve(state_header_size + path.size());
        data.push_back('A');
        data.push_back('P');
        data.push_back('N');
        data.push_back('1');
        append_u32(data, state_version);
        for (std::uint32_t index = 0; index < param_count; ++index)
            append_double(data, self->parameter_value(param_id_from_index(index)));
        append_u32(data, static_cast<std::uint32_t>(path.size()));
        data.insert(data.end(), path.begin(), path.end());
        return write_all(stream, data.data(), data.size());
    } catch (...) {
        return false;
    }
}

bool Plugin::state_load_entry(const clap_plugin* plugin, const clap_istream* stream) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr || stream == nullptr || stream->read == nullptr)
        return false;
    try {
        std::array<std::uint8_t, state_header_size> header{};
        if (!read_all(stream, header.data(), 8) ||
            header[0] != 'A' || header[1] != 'P' || header[2] != 'N' || header[3] != '1')
            return false;
        const std::uint32_t version = read_u32(header.data() + 4);
        std::size_t header_size = 0;
        if (version == 1)
            header_size = state_header_v1_size;
        else if (version == 2)
            header_size = state_header_v2_size;
        else if (version == 3)
            header_size = state_header_v3_size;
        else if (version == state_version)
            header_size = state_header_size;
        else
            return false;
        if (!read_all(stream, header.data() + 8, header_size - 8))
            return false;
        std::uint64_t bits = read_u64(header.data() + 8);
        double attack = 0.0;
        double release = 0.0;
        double loop = param_default(ParamId::loop_mode);
        double panorama = param_default(ParamId::panorama);
        double volume = param_default(ParamId::volume_db);
        double latch = param_default(ParamId::latch_enabled);
        double velocity = param_default(ParamId::velocity_enabled);
        std::memcpy(&attack, &bits, sizeof(attack));
        bits = read_u64(header.data() + 16);
        std::memcpy(&release, &bits, sizeof(release));
        std::uint32_t path_size = 0;
        if (version == 1) {
            path_size = read_u32(header.data() + 24);
        } else {
            bits = read_u64(header.data() + 24);
            std::memcpy(&loop, &bits, sizeof(loop));
            bits = read_u64(header.data() + 32);
            std::memcpy(&panorama, &bits, sizeof(panorama));
            if (version == 2) {
                path_size = read_u32(header.data() + 40);
            } else {
                bits = read_u64(header.data() + 40);
                std::memcpy(&volume, &bits, sizeof(volume));
                if (version == 3) {
                    path_size = read_u32(header.data() + 48);
                } else {
                    bits = read_u64(header.data() + 48);
                    std::memcpy(&latch, &bits, sizeof(latch));
                    bits = read_u64(header.data() + 56);
                    std::memcpy(&velocity, &bits, sizeof(velocity));
                    path_size = read_u32(header.data() + 64);
                }
            }
        }
        if (path_size > max_state_path)
            return false;
        std::string path(path_size, '\0');
        if (path_size > 0 && !read_all(stream, path.data(), path_size))
            return false;
        if (path.find('\0') != std::string::npos)
            return false;
        self->attack_ms_.store(coerce_param(ParamId::attack_offset, attack), std::memory_order_release);
        self->release_ms_.store(coerce_param(ParamId::release_offset, release), std::memory_order_release);
        self->loop_mode_.store(coerce_param(ParamId::loop_mode, loop), std::memory_order_release);
        self->panorama_.store(coerce_param(ParamId::panorama, panorama), std::memory_order_release);
        self->volume_db_.store(coerce_param(ParamId::volume_db, volume), std::memory_order_release);
        self->apply_parameter(ParamId::latch_enabled, latch);
        self->apply_parameter(ParamId::velocity_enabled, velocity);
        self->parameters_dirty_.store(true, std::memory_order_release);
        if (!path.empty() && !self->load_sfz_file(path))
            return false;
        if (path.empty()) {
            if (self->processing_.load(std::memory_order_acquire)) {
                self->pending_instrument_.reset();
                self->pending_load_ = true;
                self->set_display_instrument(nullptr, "", true);
                if (self->host_ != nullptr && self->host_->request_restart != nullptr)
                    self->host_->request_restart(self->host_);
            } else {
                self->instrument_.reset();
                self->pending_instrument_.reset();
                self->pending_load_ = false;
                self->engine_instrument_ = nullptr;
                self->update_engine_instrument();
                self->set_display_instrument(nullptr, "", false);
            }
        }
        if (self->host_params_ != nullptr && self->host_params_->rescan != nullptr)
            self->host_params_->rescan(self->host_, CLAP_PARAM_RESCAN_VALUES);
        self->notify_editor();
        self->request_flush();
        return true;
    } catch (...) {
        return false;
    }
}

bool Plugin::gui_is_api_supported_entry(const clap_plugin* plugin, const char* api,
                                         bool is_floating) noexcept {
    if (from(plugin) == nullptr || api == nullptr)
        return false;
#if defined(_WIN32)
    const bool supported = std::strcmp(api, CLAP_WINDOW_API_WIN32) == 0;
#else
    const bool supported = false;
#endif
    return supported && !is_floating;
}

bool Plugin::gui_get_preferred_api_entry(const clap_plugin* plugin, const char** api,
                                         bool* is_floating) noexcept {
    if (from(plugin) == nullptr || api == nullptr || is_floating == nullptr)
        return false;
#if defined(_WIN32)
    *api = CLAP_WINDOW_API_WIN32;
    *is_floating = false;
    return true;
#else
    (void)api;
    (void)is_floating;
    return false;
#endif
}

bool Plugin::gui_create_entry(const clap_plugin* plugin, const char* api, bool is_floating) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr || api == nullptr || is_floating ||
        self->gui_is_api_supported_entry(plugin, api, is_floating) == 0)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    if (self->editor_ != nullptr)
        return false;
    self->editor_ = create_editor(*self);
    self->editor_refresh_pending_ = true;
    return self->editor_ != nullptr;
}

void Plugin::gui_destroy_entry(const clap_plugin* plugin) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    delete self->editor_;
    self->editor_ = nullptr;
}

bool Plugin::gui_set_scale_entry(const clap_plugin* plugin, double scale) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->set_scale(scale);
}

bool Plugin::gui_get_size_entry(const clap_plugin* plugin, std::uint32_t* width,
                                std::uint32_t* height) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->get_size(width, height);
}

bool Plugin::gui_can_resize_entry(const clap_plugin* plugin) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->can_resize();
}

bool Plugin::gui_get_resize_hints_entry(const clap_plugin* plugin,
                                        clap_gui_resize_hints* hints) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->get_resize_hints(hints);
}

bool Plugin::gui_adjust_size_entry(const clap_plugin* plugin, std::uint32_t* width,
                                   std::uint32_t* height) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->adjust_size(width, height);
}

bool Plugin::gui_set_size_entry(const clap_plugin* plugin, std::uint32_t width,
                                std::uint32_t height) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->set_size(width, height);
}

bool Plugin::gui_set_parent_entry(const clap_plugin* plugin, const clap_window* window) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr || window == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    if (self->editor_ == nullptr)
        return false;
    return self->editor_->set_parent(*window);
}

bool Plugin::gui_set_transient_entry(const clap_plugin* plugin, const clap_window* window) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr || window == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    if (self->editor_ == nullptr)
        return false;
    self->editor_->set_transient(*window);
    return true;
}

void Plugin::gui_suggest_title_entry(const clap_plugin* plugin, const char* title) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    if (self->editor_ != nullptr)
        self->editor_->suggest_title(title);
}

bool Plugin::gui_show_entry(const clap_plugin* plugin) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->show();
}

bool Plugin::gui_hide_entry(const clap_plugin* plugin) noexcept {
    Plugin* self = from(plugin);
    if (self == nullptr)
        return false;
    std::lock_guard<std::mutex> lock(self->editor_mutex_);
    return self->editor_ != nullptr && self->editor_->hide();
}

}
