#include "plugin.h"

#include <clap/clap.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

extern "C" const clap_plugin_entry clap_entry;

namespace {

using namespace anachronaut;

void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

struct HostContext {
    int restart_requests = 0;
    int callbacks = 0;
    int flushes = 0;
};

const void* CLAP_ABI host_get_extension(const clap_host*, const char*) {
    return nullptr;
}

void CLAP_ABI host_request_restart(const clap_host* host) {
    static_cast<HostContext*>(host->host_data)->restart_requests++;
}

void CLAP_ABI host_request_callback(const clap_host* host) {
    static_cast<HostContext*>(host->host_data)->callbacks++;
}

clap_host make_host(HostContext& context) {
    clap_host host{};
    host.clap_version = CLAP_VERSION_INIT;
    host.host_data = &context;
    host.name = "Anachronaut tests";
    host.vendor = "Anachronaut";
    host.url = "https://github.com/acealive75/anachronaut-player";
    host.version = "1";
    host.get_extension = &host_get_extension;
    host.request_restart = &host_request_restart;
    host.request_callback = &host_request_callback;
    return host;
}

void write_u16(std::ostream& stream, std::uint16_t value) {
    const char bytes[] = {static_cast<char>(value), static_cast<char>(value >> 8)};
    stream.write(bytes, 2);
}

void write_u32(std::ostream& stream, std::uint32_t value) {
    const char bytes[] = {
        static_cast<char>(value), static_cast<char>(value >> 8),
        static_cast<char>(value >> 16), static_cast<char>(value >> 24)
    };
    stream.write(bytes, 4);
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
    std::memcpy(&bits, &value, sizeof(bits));
    append_u64(data, bits);
}

void write_test_wav(const std::filesystem::path& path, const std::vector<float>& samples) {
    std::ofstream stream(path, std::ios::binary);
    stream.write("RIFF", 4);
    write_u32(stream, static_cast<std::uint32_t>(36 + samples.size() * 2));
    stream.write("WAVEfmt ", 8);
    write_u32(stream, 16);
    write_u16(stream, 1);
    write_u16(stream, 1);
    write_u32(stream, 1000);
    write_u32(stream, 2000);
    write_u16(stream, 2);
    write_u16(stream, 16);
    stream.write("data", 4);
    write_u32(stream, static_cast<std::uint32_t>(samples.size() * 2));
    for (float sample : samples) {
        const auto value = static_cast<std::int16_t>(std::lround(sample * 32767.0f));
        write_u16(stream, static_cast<std::uint16_t>(value));
    }
}

std::filesystem::path make_instrument(const std::filesystem::path& directory,
                                      const std::string& name, float value) {
    std::filesystem::create_directories(directory);
    const auto wav = directory / (name + ".wav");
    const auto sfz = directory / (name + ".sfz");
    write_test_wav(wav, std::vector<float>(64, value));
    std::ofstream stream(sfz);
    stream << "<region> key=60 sample=" << wav.filename().string() << "\n";
    return sfz;
}

struct InputEvents {
    std::vector<const clap_event_header*> events;

    static std::uint32_t CLAP_ABI size(const clap_input_events* list) {
        return static_cast<std::uint32_t>(static_cast<const InputEvents*>(list->ctx)->events.size());
    }

    static const clap_event_header* CLAP_ABI get(const clap_input_events* list, std::uint32_t index) {
        return static_cast<const InputEvents*>(list->ctx)->events[index];
    }

    clap_input_events interface() {
        clap_input_events result{};
        result.ctx = this;
        result.size = &size;
        result.get = &get;
        return result;
    }
};

struct SentEvent {
    std::uint16_t type = 0;
    std::uint32_t time = 0;
    clap_id param_id = 0;
    double value = 0.0;
};

struct OutputEvents {
    std::vector<SentEvent> events;
    int failures_before_success = 0;

    static bool CLAP_ABI try_push(const clap_output_events* list, const clap_event_header* header) {
        auto& self = *static_cast<OutputEvents*>(list->ctx);
        if (self.failures_before_success > 0) {
            self.failures_before_success--;
            return false;
        }
        SentEvent sent;
        sent.type = header->type;
        sent.time = header->time;
        if (header->type == CLAP_EVENT_PARAM_VALUE && header->size >= sizeof(clap_event_param_value)) {
            const auto& event = *reinterpret_cast<const clap_event_param_value*>(header);
            sent.param_id = event.param_id;
            sent.value = event.value;
        } else if ((header->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ||
                    header->type == CLAP_EVENT_PARAM_GESTURE_END) &&
                   header->size >= sizeof(clap_event_param_gesture)) {
            sent.param_id = reinterpret_cast<const clap_event_param_gesture*>(header)->param_id;
        }
        self.events.push_back(sent);
        return true;
    }

    clap_output_events interface() {
        clap_output_events result{};
        result.ctx = this;
        result.try_push = &try_push;
        return result;
    }
};

struct MemoryStream {
    std::vector<std::uint8_t> data;
    std::size_t position = 0;
    std::size_t max_chunk = std::numeric_limits<std::size_t>::max();

    static std::int64_t CLAP_ABI write(const clap_ostream* stream, const void* buffer, std::uint64_t size) {
        auto& self = *static_cast<MemoryStream*>(stream->ctx);
        const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(size, self.max_chunk));
        const auto* bytes = static_cast<const std::uint8_t*>(buffer);
        self.data.insert(self.data.end(), bytes, bytes + count);
        return static_cast<std::int64_t>(count);
    }

    static std::int64_t CLAP_ABI read(const clap_istream* stream, void* buffer, std::uint64_t size) {
        auto& self = *static_cast<MemoryStream*>(stream->ctx);
        if (self.position >= self.data.size())
            return 0;
        const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(
            std::min<std::uint64_t>(size, self.max_chunk), self.data.size() - self.position));
        std::memcpy(buffer, self.data.data() + self.position, count);
        self.position += count;
        return static_cast<std::int64_t>(count);
    }

    clap_ostream output() {
        clap_ostream result{};
        result.ctx = this;
        result.write = &write;
        return result;
    }

    clap_istream input() {
        clap_istream result{};
        result.ctx = this;
        result.read = &read;
        return result;
    }
};

struct AudioFixture {
    static constexpr std::uint32_t frames = 16;
    std::array<float, frames> left{};
    std::array<float, frames> right{};
    std::array<float*, 2> channels{left.data(), right.data()};
    clap_audio_buffer buffer{};
    clap_process process{};

    AudioFixture() {
        buffer.data32 = channels.data();
        buffer.channel_count = 2;
        process.steady_time = 0;
        process.frames_count = frames;
        process.audio_outputs = &buffer;
        process.audio_outputs_count = 1;
    }
};

const clap_plugin_params* params_for(const clap_plugin* plugin) {
    return static_cast<const clap_plugin_params*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
}

const clap_plugin_state* state_for(const clap_plugin* plugin) {
    return static_cast<const clap_plugin_state*>(plugin->get_extension(plugin, CLAP_EXT_STATE));
}

void test_factory_and_metadata() {
    require(clap_entry.init("test") == true, "entry init");
    const auto* factory = static_cast<const clap_plugin_factory*>(clap_entry.get_factory(CLAP_PLUGIN_FACTORY_ID));
    require(factory != nullptr && factory->get_plugin_count(factory) == 1, "factory count");
    const auto* descriptor = factory->get_plugin_descriptor(factory, 0);
    require(descriptor != nullptr && std::string(descriptor->id) == "com.anachronaut.player", "descriptor id");
    require(std::string(descriptor->name) == "Anachronaut SFZ Player", "descriptor name");
    require(std::string(descriptor->vendor) == "Andreas Kleinwächter", "descriptor vendor");
    require(std::string(descriptor->name) + " (" + descriptor->vendor + ")" ==
            "Anachronaut SFZ Player (Andreas Kleinwächter)",
        "composed display name contains the vendor exactly once");
    require(editor_base_width == 840 && editor_base_height == 620,
        "compact editor base size");

    HostContext context;
    clap_host host = make_host(context);
    const clap_plugin* plugin = factory->create_plugin(factory, &host, descriptor->id);
    require(plugin != nullptr && plugin->init(plugin), "factory create and init");
    const auto* params = params_for(plugin);
    require(params != nullptr && params->count(plugin) == 7, "parameter count");
    clap_param_info info{};
    require(params->get_info(plugin, 0, &info) && info.id == 1 && info.max_value == 2000.0, "attack info");
    require(params->get_info(plugin, 1, &info) && info.id == 2 && info.max_value == 5000.0, "release info");
    require(params->get_info(plugin, 2, &info) && info.id == 3 && info.min_value == 0.0 &&
            info.max_value == 2.0 && info.default_value == 0.0 &&
            (info.flags & CLAP_PARAM_IS_STEPPED) != 0, "loop mode info");
    require(params->get_info(plugin, 3, &info) && info.id == 4 && info.min_value == -100.0 &&
            info.max_value == 100.0 && info.default_value == 0.0, "panorama info");
    require(params->get_info(plugin, 4, &info) && info.id == 5 && info.min_value == -60.0 &&
            info.max_value == 12.0 && info.default_value == 0.0 &&
            std::string(info.name) == "Volume" && std::string(info.module) == "Ausgang",
        "volume info");
    require(params->get_info(plugin, 5, &info) && info.id == 6 && info.min_value == 0.0 &&
            info.max_value == 1.0 && info.default_value == 0.0 &&
            (info.flags & CLAP_PARAM_IS_STEPPED) != 0 &&
            std::string(info.name) == "Latch" && std::string(info.module) == "Spielweise",
        "latch info");
    require(params->get_info(plugin, 6, &info) && info.id == 7 && info.min_value == 0.0 &&
            info.max_value == 1.0 && info.default_value == 1.0 &&
            (info.flags & CLAP_PARAM_IS_STEPPED) != 0 &&
            std::string(info.name) == "Velocity" && std::string(info.module) == "Spielweise",
        "velocity info");
    require(!params->get_info(plugin, 7, &info), "invalid parameter index");
    char text[64]{};
    require(params->value_to_text(plugin, 1, 12.4, text, sizeof(text)) && std::string(text) == "12 ms", "parameter text");
    require(params->value_to_text(plugin, 3, 0.0, text, sizeof(text)) && std::string(text) == "Auto", "loop auto text");
    require(params->value_to_text(plugin, 3, 1.0, text, sizeof(text)) && std::string(text) == "Ein", "loop on text");
    require(params->value_to_text(plugin, 3, 2.0, text, sizeof(text)) && std::string(text) == "Aus", "loop off text");
    require(params->value_to_text(plugin, 4, -25.0, text, sizeof(text)) && std::string(text) == "25 % links", "pan left text");
    require(params->value_to_text(plugin, 4, 0.0, text, sizeof(text)) && std::string(text) == "Mitte", "pan center text");
    require(params->value_to_text(plugin, 4, 0.4, text, sizeof(text)) && std::string(text) == "Mitte", "rounded pan center text");
    require(params->value_to_text(plugin, 4, 50.0, text, sizeof(text)) && std::string(text) == "50 % rechts", "pan right text");
    require(params->value_to_text(plugin, 5, -6.0, text, sizeof(text)) &&
            std::string(text) == "-6.0 dB", "volume text");
    require(params->value_to_text(plugin, 6, 1.0, text, sizeof(text)) &&
            std::string(text) == "Ein", "latch on text");
    require(params->value_to_text(plugin, 6, 0.0, text, sizeof(text)) &&
            std::string(text) == "Aus", "latch off text");
    require(params->value_to_text(plugin, 7, 1.0, text, sizeof(text)) &&
            std::string(text) == "An", "velocity sensitive text");
    require(params->value_to_text(plugin, 7, 0.0, text, sizeof(text)) &&
            std::string(text) == "127", "velocity fixed text");
    double value = 0.0;
    require(params->text_to_value(plugin, 1, " 25 ms ", &value) && value == 25.0, "parameter parse");
    require(!params->text_to_value(plugin, 1, "not a number", &value), "invalid parameter parse");
    require(params->text_to_value(plugin, 3, "Ein", &value) && value == 1.0, "loop text parse");
    require(params->text_to_value(plugin, 3, "aus", &value) && value == 2.0, "loop off text parse");
    require(params->text_to_value(plugin, 4, "50 % rechts", &value) && value == 50.0, "pan right parse");
    require(params->text_to_value(plugin, 4, "25 % links", &value) && value == -25.0, "pan left parse");
    require(params->text_to_value(plugin, 4, "Mitte", &value) && value == 0.0, "pan center parse");
    require(params->text_to_value(plugin, 5, "-6.0 dB", &value) && value == -6.0, "volume parse");
    require(params->text_to_value(plugin, 6, "Ein", &value) && value == 1.0 &&
            params->text_to_value(plugin, 6, "Aus", &value) && value == 0.0,
        "latch text parse");
    require(params->text_to_value(plugin, 7, "An", &value) && value == 1.0 &&
            params->text_to_value(plugin, 7, "127", &value) && value == 0.0,
        "velocity text parse");

    const auto* audio = static_cast<const clap_plugin_audio_ports*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
    require(audio != nullptr && audio->count(plugin, true) == 0 && audio->count(plugin, false) == 1, "audio port count");
    clap_audio_port_info audio_info{};
    require(audio->get(plugin, 0, false, &audio_info) && audio_info.channel_count == 2, "stereo output");
    const auto* notes = static_cast<const clap_plugin_note_ports*>(plugin->get_extension(plugin, CLAP_EXT_NOTE_PORTS));
    require(notes != nullptr && notes->count(plugin, true) == 1 && notes->count(plugin, false) == 0, "note port count");
    clap_note_port_info note_info{};
    require(notes->get(plugin, 0, true, &note_info) && note_info.preferred_dialect == CLAP_NOTE_DIALECT_MIDI, "MIDI preference");
    plugin->destroy(plugin);
    clap_entry.deinit();
}

void test_wheel_steps() {
    require(param_wheel_step(ParamId::attack_offset) == 10.0,
        "attack wheel step remains 10");
    require(param_wheel_step(ParamId::release_offset) == 10.0,
        "release wheel step remains 10");
    require(param_wheel_step(ParamId::panorama) == 5.0,
        "panorama wheel step is 5");
    require(param_wheel_step(ParamId::volume_db) == 0.5,
        "volume wheel step is 0.5 dB");
    require(coerce_param(ParamId::panorama,
            param_wheel_step(ParamId::panorama)) == 5.0,
        "panorama accepts the new wheel step");
    require(coerce_param(ParamId::volume_db,
            param_wheel_step(ParamId::volume_db)) == 0.5,
        "volume accepts fractional wheel steps");
}

void test_toggle_parameter_automation() {
    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "toggle automation plugin init");
    const clap_plugin* interface = plugin.plugin_interface();
    const auto* params = params_for(interface);
    clap_event_param_value event{};
    event.header.size = sizeof(event);
    event.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    event.header.type = CLAP_EVENT_PARAM_VALUE;
    InputEvents input;
    input.events.push_back(&event.header);
    auto input_interface = input.interface();
    OutputEvents output;
    auto output_interface = output.interface();
    event.param_id = static_cast<clap_id>(ParamId::latch_enabled);
    event.value = 1.0;
    params->flush(interface, &input_interface, &output_interface);
    require(plugin.latch_enabled() && plugin.parameter_value(ParamId::latch_enabled) == 1.0,
        "host automation enables latch");
    event.value = 0.0;
    params->flush(interface, &input_interface, &output_interface);
    require(!plugin.latch_enabled() && plugin.parameter_value(ParamId::latch_enabled) == 0.0,
        "host automation disables latch");
    event.param_id = static_cast<clap_id>(ParamId::velocity_enabled);
    event.value = 0.0;
    params->flush(interface, &input_interface, &output_interface);
    require(!plugin.velocity_enabled() && plugin.parameter_value(ParamId::velocity_enabled) == 0.0,
        "host automation selects fixed velocity");
    event.value = 1.0;
    params->flush(interface, &input_interface, &output_interface);
    require(plugin.velocity_enabled() && plugin.parameter_value(ParamId::velocity_enabled) == 1.0,
        "host automation restores velocity sensitivity");
}

void test_processing_and_state() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    const auto first_sfz = make_instrument(directory, "first", 0.5f);
    const auto second_sfz = make_instrument(directory, "second", 0.25f);
    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "plugin init");
    const clap_plugin* interface = plugin.plugin_interface();
    require(interface->activate(interface, 1000.0, 1, 64), "activate");
    require(plugin.load_sfz_file(first_sfz.string()), "load first SFZ");
    require(interface->start_processing(interface), "start processing");

    clap_event_note note{};
    note.header.size = sizeof(note);
    note.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    note.header.type = CLAP_EVENT_NOTE_ON;
    note.header.time = 2;
    note.note_id = 7;
    note.port_index = 0;
    note.channel = 0;
    note.key = 60;
    note.velocity = 1.0;
    InputEvents input;
    input.events.push_back(&note.header);
    auto input_interface = input.interface();
    AudioFixture audio;
    audio.process.in_events = &input_interface;
    OutputEvents output;
    auto output_interface = output.interface();
    audio.process.out_events = &output_interface;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE, "process note on");
    require(audio.left[0] == 0.0f && audio.left[1] == 0.0f && audio.left[2] != 0.0f, "sample accurate note on");
    require(audio.left[3] == audio.right[3], "stereo rendering");
    require(plugin.keyboard_level(60) > 0.99 && plugin.keyboard_level(61) == 0.0,
        "CLAP note illuminates only its keyboard key");

    note.header.type = CLAP_EVENT_NOTE_OFF;
    note.header.time = 4;
    note.velocity = 0.0;
    audio.process.steady_time = AudioFixture::frames;
    std::fill(audio.left.begin(), audio.left.end(), 99.0f);
    std::fill(audio.right.begin(), audio.right.end(), 99.0f);
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE, "process note off");
    require(audio.left[0] != 0.0f && audio.left[3] != 0.0f && audio.left[4] == 0.0f, "sample accurate note off");
    require(plugin.keyboard_level(60) > 0.0 && plugin.keyboard_level(60) < 1.0 &&
            plugin.keyboard_level(61) == 0.0, "note off starts keyboard decay");

    clap_event_midi midi{};
    midi.header.size = sizeof(midi);
    midi.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    midi.header.type = CLAP_EVENT_MIDI;
    midi.header.time = 0;
    midi.port_index = 0;
    midi.data[0] = 0x90;
    midi.data[1] = 60;
    midi.data[2] = 100;
    input.events.clear();
    input.events.push_back(&midi.header);
    audio.process.steady_time = 2 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE, "process MIDI");
    require(audio.left[0] != 0.0f, "MIDI note on");
    require(plugin.keyboard_level(60) > 0.99, "MIDI note illuminates keyboard key");

    plugin.set_parameter_from_gui(ParamId::attack_offset, 25.0);
    plugin.set_parameter_from_gui(ParamId::release_offset, 50.0);
    plugin.set_parameter_from_gui(ParamId::loop_mode, 1.0);
    plugin.set_parameter_from_gui(ParamId::panorama, -35.0);
    plugin.set_parameter_from_gui(ParamId::volume_db, -6.0);
    plugin.set_latch_enabled(true);
    plugin.set_velocity_enabled(false);
    const auto* state = state_for(interface);
    require(state != nullptr, "state extension");
    MemoryStream saved;
    saved.max_chunk = 3;
    auto saved_output = saved.output();
    require(state->save(interface, &saved_output) && saved.data.size() > 68 &&
            saved.data[4] == 4, "state save partial writes");

    Plugin restored(&host);
    require(restored.init(), "restored init");
    const clap_plugin* restored_interface = restored.plugin_interface();
    const auto* restored_state = state_for(restored_interface);
    MemoryStream loaded = saved;
    loaded.position = 0;
    loaded.max_chunk = 2;
    auto loaded_input = loaded.input();
    require(restored_state->load(restored_interface, &loaded_input), "state load partial reads");
    require(restored.parameter_value(ParamId::attack_offset) == 25.0 &&
            restored.parameter_value(ParamId::release_offset) == 50.0, "state parameter restore");
    require(restored.parameter_value(ParamId::loop_mode) == 1.0 &&
            restored.parameter_value(ParamId::panorama) == -35.0, "loop and panorama state restore");
    require(restored.parameter_value(ParamId::volume_db) == -6.0, "volume state restore");
    require(restored.latch_enabled() && !restored.velocity_enabled() &&
            restored.parameter_value(ParamId::latch_enabled) == 1.0 &&
            restored.parameter_value(ParamId::velocity_enabled) == 0.0,
        "latch and velocity state restore");
    require(std::string(restored.loaded_name()) == "first", "state instrument restore");
    require(restored.load_sfz_file(second_sfz.string()), "load second SFZ without resetting settings");
    require(restored.parameter_value(ParamId::attack_offset) == 25.0 &&
            restored.parameter_value(ParamId::release_offset) == 50.0 &&
            restored.parameter_value(ParamId::loop_mode) == 1.0 &&
            restored.parameter_value(ParamId::panorama) == -35.0 &&
            restored.parameter_value(ParamId::volume_db) == -6.0 &&
            restored.latch_enabled() && !restored.velocity_enabled() &&
            std::string(restored.loaded_name()) == "second",
        "direct SFZ change preserves every setting");

    interface->stop_processing(interface);
    interface->deactivate(interface);
}

void test_output_volume() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    const auto sfz = make_instrument(directory, "poly-volume", 0.5f);
    HostContext context;
    clap_host host = make_host(context);
    Plugin full(&host);
    Plugin reduced(&host);
    require(full.init() && reduced.init(), "volume plugin init");
    const clap_plugin* full_interface = full.plugin_interface();
    const clap_plugin* reduced_interface = reduced.plugin_interface();
    require(full_interface->activate(full_interface, 1000.0, 1, 64) &&
            reduced_interface->activate(reduced_interface, 1000.0, 1, 64), "volume activate");
    require(full.load_sfz_file(sfz.string()) && reduced.load_sfz_file(sfz.string()),
        "volume instrument load");
    require(full_interface->start_processing(full_interface) &&
            reduced_interface->start_processing(reduced_interface), "volume start processing");
    reduced.set_parameter_from_gui(ParamId::volume_db, -6.0);

    clap_event_note notes[2]{};
    InputEvents input;
    for (int index = 0; index < 2; ++index) {
        notes[index].header.size = sizeof(clap_event_note);
        notes[index].header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        notes[index].header.type = CLAP_EVENT_NOTE_ON;
        notes[index].header.time = 0;
        notes[index].note_id = index + 1;
        notes[index].channel = 0;
        notes[index].key = 60;
        notes[index].velocity = 1.0;
        input.events.push_back(&notes[index].header);
    }
    auto input_interface = input.interface();
    AudioFixture full_audio;
    AudioFixture reduced_audio;
    full_audio.process.in_events = &input_interface;
    reduced_audio.process.in_events = &input_interface;
    OutputEvents full_output;
    OutputEvents reduced_output;
    auto full_output_interface = full_output.interface();
    auto reduced_output_interface = reduced_output.interface();
    full_audio.process.out_events = &full_output_interface;
    reduced_audio.process.out_events = &reduced_output_interface;
    require(full_interface->process(full_interface, &full_audio.process) == CLAP_PROCESS_CONTINUE &&
            reduced_interface->process(reduced_interface, &reduced_audio.process) == CLAP_PROCESS_CONTINUE,
        "polyphonic volume processing");
    require(full_audio.left[0] > 0.9f, "two voices are summed before output volume");
    const double gain = std::pow(10.0, -6.0 / 20.0);
    for (std::size_t index = 0; index < AudioFixture::frames; ++index) {
        require(std::abs(reduced_audio.left[index] - full_audio.left[index] * gain) < 0.0001 &&
                std::abs(reduced_audio.right[index] - full_audio.right[index] * gain) < 0.0001,
            "volume attenuates the complete polyphonic stereo sum");
    }
    const double full_meter = full.output_level();
    const double reduced_meter = reduced.output_level();
    require(full_meter > 0.9, "output meter measures the polyphonic sum");
    require(std::abs(reduced_meter - full_meter * gain) < 0.001,
        "output meter measures after volume gain");
    full_interface->stop_processing(full_interface);
    reduced_interface->stop_processing(reduced_interface);
    full_interface->deactivate(full_interface);
    reduced_interface->deactivate(reduced_interface);
}

void test_keyboard_and_meter_decay() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    const auto sfz = make_instrument(directory, "keyboard-meter", 0.5f);
    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "keyboard meter plugin init");
    const clap_plugin* interface = plugin.plugin_interface();
    require(interface->activate(interface, 1000.0, 1, 64), "keyboard meter activate");
    require(plugin.load_sfz_file(sfz.string()), "keyboard meter instrument load");
    plugin.gui_note_on(60, 100);
    require(plugin.keyboard_level(60) == 0.0, "inactive plugin ignores mouse notes");
    require(interface->start_processing(interface), "keyboard meter start processing");

    AudioFixture audio;
    OutputEvents output;
    auto output_interface = output.interface();
    audio.process.out_events = &output_interface;
    plugin.gui_note_on(60, 100);
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "mouse note on processing");
    require(plugin.keyboard_level(60) > 0.99, "mouse note illuminates keyboard key");
    require(plugin.output_level() > 0.0, "mouse note reaches the sample engine");
    const double held_meter = plugin.output_level();

    plugin.gui_note_off(60);
    audio.process.steady_time = AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "mouse note off processing");
    const double expected_meter = held_meter * std::exp(
        -static_cast<double>(AudioFixture::frames) / (1000.0 * 0.18));
    require(std::abs(plugin.output_level() - expected_meter) < 0.001,
        "output meter uses the 180 ms decay");
    require(plugin.keyboard_level(60) > 0.0 && plugin.keyboard_level(60) < 1.0 &&
            plugin.keyboard_level(61) == 0.0, "mouse note off starts keyboard decay");

    for (int block = 2; block < 14; ++block) {
        audio.process.steady_time = block * AudioFixture::frames;
        require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
            "silent keyboard decay processing");
    }
    require(plugin.keyboard_level(60) == 0.0, "keyboard flash ends after 180 ms");
    require(plugin.output_level() < expected_meter * 0.5, "output meter keeps decaying in silence");
    interface->stop_processing(interface);
    require(plugin.keyboard_level(60) == 0.0 && plugin.output_level() == 0.0,
        "stop processing clears keyboard and meter");
    interface->deactivate(interface);
}

void test_latch() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    const auto sfz = make_instrument(directory, "latch", 0.5f);
    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "latch plugin init");
    const clap_plugin* interface = plugin.plugin_interface();
    require(interface->activate(interface, 1000.0, 1, 64), "latch activate");
    require(plugin.load_sfz_file(sfz.string()), "latch instrument load");

    AudioFixture audio;
    OutputEvents output;
    auto output_interface = output.interface();
    audio.process.out_events = &output_interface;
    clap_event_note note{};
    note.header.size = sizeof(note);
    note.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    note.header.type = CLAP_EVENT_NOTE_ON;
    note.header.time = 0;
    note.note_id = 7;
    note.port_index = 0;
    note.channel = 0;
    note.key = 60;
    note.velocity = 1.0;
    InputEvents input;
    input.events.push_back(&note.header);
    auto input_interface = input.interface();
    audio.process.in_events = &input_interface;

    require(!plugin.latch_enabled(), "latch defaults to off");
    require(interface->start_processing(interface), "latch start processing");
    plugin.set_latch_enabled(true);
    require(plugin.latch_enabled(), "latch enables from GUI");
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "latch note on processing");
    require(audio.left[0] != 0.0f && plugin.keyboard_level(60) > 0.99,
        "first note on starts latched voice");

    note.header.type = CLAP_EVENT_NOTE_OFF;
    note.velocity = 0.0;
    audio.process.steady_time = AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "latched note off processing");
    require(audio.left[0] != 0.0f && plugin.keyboard_level(60) > 0.99,
        "note off does not release latched voice");

    note.header.type = CLAP_EVENT_NOTE_ON;
    note.velocity = 1.0;
    audio.process.steady_time = 2 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "second note on processing");
    require(audio.left[0] == 0.0f && plugin.keyboard_level(60) > 0.0 &&
            plugin.keyboard_level(60) < 1.0, "second note on releases latched voice");

    note.header.type = CLAP_EVENT_NOTE_OFF;
    note.velocity = 0.0;
    audio.process.steady_time = 3 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "released note off processing");
    require(audio.left[0] == 0.0f, "released latch stays silent");

    input.events.clear();
    plugin.gui_note_on(60, 100);
    plugin.gui_note_off(60);
    audio.process.steady_time = 4 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "mouse latch processing");
    require(audio.left[0] != 0.0f && plugin.keyboard_level(60) > 0.99,
        "mouse click and release leaves note latched");

    plugin.set_latch_enabled(false);
    require(!plugin.latch_enabled(), "latch disables from GUI");
    audio.process.steady_time = 5 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "latch disable processing");
    require(audio.left[0] == 0.0f && plugin.keyboard_level(60) < 1.0,
        "disabling latch releases latched voices");

    plugin.set_latch_enabled(true);
    plugin.gui_note_on(60, 100);
    plugin.gui_note_off(60);
    audio.process.steady_time = 6 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "latch reenable processing");
    require(audio.left[0] != 0.0f, "latch can be reenabled");

    clap_event_midi midi{};
    midi.header.size = sizeof(midi);
    midi.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    midi.header.type = CLAP_EVENT_MIDI;
    midi.header.time = 0;
    midi.port_index = 0;
    midi.data[0] = 0xb0;
    midi.data[1] = 123;
    midi.data[2] = 0;
    input.events.push_back(&midi.header);
    audio.process.steady_time = 7 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "all notes off processing");
    require(audio.left[0] == 0.0f, "all notes off releases latched voices");

    input.events.clear();
    plugin.gui_note_on(60, 100);
    plugin.gui_note_off(60);
    audio.process.steady_time = 8 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "new latch after all notes off processing");
    require(audio.left[0] != 0.0f, "new note after all notes off starts a fresh latch");

    plugin.set_latch_enabled(false);
    audio.process.steady_time = 9 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "final latch disable processing");
    require(audio.left[0] == 0.0f, "final latch disable releases voice");

    plugin.gui_note_on(60, 100);
    plugin.gui_note_off(60);
    audio.process.steady_time = 10 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "momentary processing after latch disable");
    require(audio.left[0] == 0.0f, "disabled latch restores momentary note off");

    plugin.set_latch_enabled(true);
    plugin.gui_note_on(60, 100);
    plugin.gui_note_off(60);
    audio.process.steady_time = 11 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "latch before stop processing");
    require(audio.left[0] != 0.0f, "latch is active before stop");
    interface->stop_processing(interface);
    require(plugin.keyboard_level(60) == 0.0 && plugin.output_level() == 0.0,
        "stop clears latched keyboard and output state");

    require(interface->start_processing(interface), "restart after latch stop");
    plugin.gui_note_on(60, 100);
    plugin.gui_note_off(60);
    audio.process.steady_time = 12 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "new latch after restart processing");
    require(audio.left[0] != 0.0f, "new note after restart starts a fresh latch");
    plugin.set_latch_enabled(false);
    audio.process.steady_time = 13 * AudioFixture::frames;
    require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
        "post-restart latch disable processing");
    require(audio.left[0] == 0.0f, "post-restart latch disable releases voice");
    interface->stop_processing(interface);
    interface->deactivate(interface);
}

void test_velocity_override() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    std::filesystem::create_directories(directory);
    const auto low_wav = directory / "velocity-low.wav";
    const auto high_wav = directory / "velocity-high.wav";
    const auto sfz = directory / "velocity-override.sfz";
    write_test_wav(low_wav, std::vector<float>(64, 0.25f));
    write_test_wav(high_wav, std::vector<float>(64, 0.5f));
    std::ofstream stream(sfz);
    stream << "<region> key=60 lovel=0 hivel=63 sample=" << low_wav.filename().string() << "\n";
    stream << "<region> key=60 lovel=64 hivel=127 sample=" << high_wav.filename().string() << "\n";
    stream.close();

    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "velocity plugin init");
    const clap_plugin* interface = plugin.plugin_interface();
    require(interface->activate(interface, 1000.0, 1, 64), "velocity activate");
    require(plugin.load_sfz_file(sfz.string()), "velocity instrument load");
    require(interface->start_processing(interface), "velocity start processing");

    AudioFixture audio;
    OutputEvents output;
    auto output_interface = output.interface();
    audio.process.out_events = &output_interface;
    InputEvents input;
    auto input_interface = input.interface();
    audio.process.in_events = &input_interface;
    clap_event_note note{};
    note.header.size = sizeof(note);
    note.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    note.header.time = 0;
    note.note_id = 60;
    note.port_index = 0;
    note.channel = 0;
    note.key = 60;
    clap_event_midi midi{};
    midi.header.size = sizeof(midi);
    midi.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    midi.header.type = CLAP_EVENT_MIDI;
    midi.header.time = 0;
    midi.port_index = 0;
    midi.data[0] = 0x90;
    midi.data[1] = 60;
    std::int64_t steady_time = 0;

    auto process_event = [&](const clap_event_header* event) {
        input.events.clear();
        if (event != nullptr)
            input.events.push_back(event);
        audio.process.steady_time = steady_time;
        steady_time += AudioFixture::frames;
        require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
            "velocity event processing");
    };
    auto note_event = [&](bool on, double velocity) {
        note.header.type = static_cast<std::uint16_t>(on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF);
        note.velocity = on ? velocity : 0.0;
        process_event(&note.header);
    };
    auto midi_event = [&](bool on, int velocity) {
        midi.data[0] = static_cast<std::uint8_t>(on ? 0x90 : 0x80);
        midi.data[2] = static_cast<std::uint8_t>(on ? velocity : 0);
        process_event(&midi.header);
    };
    const double normal_level = 0.25 * 32.0 / 127.0;

    require(plugin.velocity_enabled(), "velocity sensitivity defaults to on");
    note_event(true, 32.0 / 127.0);
    require(std::abs(audio.left[0] - normal_level) < 0.0001,
        "velocity on preserves the input level and lower layer");
    note_event(false, 0.0);
    require(audio.left[0] == 0.0f, "velocity test note off");

    plugin.set_velocity_enabled(false);
    require(!plugin.velocity_enabled(), "velocity override disables from GUI");
    note_event(true, 32.0 / 127.0);
    require(std::abs(audio.left[0] - 0.5) < 0.0001,
        "velocity off applies full gain and selects the upper CLAP layer");
    note_event(false, 0.0);

    midi_event(true, 16);
    require(std::abs(audio.left[0] - 0.5) < 0.0001,
        "velocity off applies full velocity to MIDI notes");
    midi_event(false, 0);
    require(audio.left[0] == 0.0f, "velocity MIDI note off");

    plugin.gui_note_on(60, 8);
    process_event(nullptr);
    require(std::abs(audio.left[0] - 0.5) < 0.0001,
        "velocity off applies full velocity to mouse notes");
    plugin.gui_note_off(60);
    process_event(nullptr);
    require(audio.left[0] == 0.0f, "velocity mouse note off");

    plugin.set_velocity_enabled(true);
    note_event(true, 32.0 / 127.0);
    require(std::abs(audio.left[0] - normal_level) < 0.0001,
        "velocity on restores normal sensitivity and layer selection");
    note_event(false, 0.0);
    interface->stop_processing(interface);
    interface->deactivate(interface);
}

void test_pedals() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    std::filesystem::create_directories(directory);
    const auto wav = directory / "pedals.wav";
    const auto sfz = directory / "pedals.sfz";
    write_test_wav(wav, std::vector<float>(64, 0.5f));
    std::ofstream stream(sfz);
    stream << "<region> key=60 sample=" << wav.filename().string() << " loop_mode=loop_continuous\n";
    stream << "<region> key=61 sample=" << wav.filename().string() << " loop_mode=loop_continuous\n";
    stream.close();

    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "pedal plugin init");
    const clap_plugin* interface = plugin.plugin_interface();
    require(interface->activate(interface, 1000.0, 1, 64), "pedal activate");
    require(plugin.load_sfz_file(sfz.string()), "pedal instrument load");
    require(interface->start_processing(interface), "pedal start processing");

    AudioFixture audio;
    OutputEvents output;
    auto output_interface = output.interface();
    audio.process.out_events = &output_interface;
    InputEvents input;
    auto input_interface = input.interface();
    audio.process.in_events = &input_interface;
    clap_event_note note{};
    note.header.size = sizeof(note);
    note.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    note.header.time = 0;
    note.port_index = 0;
    clap_event_midi midi{};
    midi.header.size = sizeof(midi);
    midi.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    midi.header.type = CLAP_EVENT_MIDI;
    midi.header.time = 0;
    midi.port_index = 0;
    std::int64_t steady_time = 0;

    auto process_event = [&](const clap_event_header* event) {
        input.events.clear();
        if (event != nullptr)
            input.events.push_back(event);
        audio.process.steady_time = steady_time;
        steady_time += AudioFixture::frames;
        require(interface->process(interface, &audio.process) == CLAP_PROCESS_CONTINUE,
            "pedal event processing");
    };
    auto note_event = [&](bool on, int key, int channel) {
        note.header.type = static_cast<std::uint16_t>(on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF);
        note.note_id = static_cast<std::int16_t>(key);
        note.channel = static_cast<std::int16_t>(channel);
        note.key = static_cast<std::int16_t>(key);
        note.velocity = on ? 1.0 : 0.0;
        process_event(&note.header);
    };
    auto pedal_event = [&](int controller, int value, int channel) {
        midi.data[0] = static_cast<std::uint8_t>(0xb0 | channel);
        midi.data[1] = static_cast<std::uint8_t>(controller);
        midi.data[2] = static_cast<std::uint8_t>(value);
        process_event(&midi.header);
    };

    require(!plugin.sustain_pedal_active() && !plugin.sostenuto_pedal_active(),
        "pedal indicators default to off");
    pedal_event(64, 63, 0);
    require(!plugin.sustain_pedal_active(), "sustain values below 64 are off");
    pedal_event(64, 64, 0);
    require(plugin.sustain_pedal_active(), "sustain value 64 is on");
    note_event(true, 60, 0);
    require(audio.left[0] != 0.0f && plugin.keyboard_level(60) > 0.99,
        "note starts before sustain note off");
    note_event(false, 60, 0);
    require(audio.left[0] != 0.0f && plugin.keyboard_level(60) > 0.99,
        "sustain holds a released note and its keyboard light");
    pedal_event(64, 0, 0);
    require(audio.left[0] == 0.0f && !plugin.sustain_pedal_active() &&
            plugin.keyboard_level(60) > 0.0 && plugin.keyboard_level(60) < 1.0,
        "sustain release frees the note and starts keyboard decay");

    pedal_event(64, 127, 0);
    note_event(true, 60, 1);
    note_event(false, 60, 1);
    require(audio.left[0] == 0.0f && plugin.sustain_pedal_active(),
        "sustain on channel zero does not hold channel one");
    note_event(true, 60, 0);
    note_event(false, 60, 0);
    require(audio.left[0] != 0.0f, "sustain holds a note on its own channel");
    pedal_event(64, 0, 1);
    require(audio.left[0] != 0.0f && plugin.sustain_pedal_active(),
        "releasing another channel leaves sustain active");
    pedal_event(64, 0, 0);
    require(audio.left[0] == 0.0f && !plugin.sustain_pedal_active(),
        "releasing the owning channel frees sustain");

    note_event(true, 60, 0);
    pedal_event(66, 127, 0);
    require(plugin.sostenuto_pedal_active(), "sostenuto indicator turns on");
    note_event(false, 60, 0);
    require(audio.left[0] != 0.0f && plugin.keyboard_level(60) > 0.99,
        "sostenuto captures a note held when the pedal goes down");
    note_event(true, 61, 0);
    pedal_event(66, 127, 0);
    note_event(false, 61, 0);
    require(plugin.keyboard_level(60) > 0.99 &&
            plugin.keyboard_level(61) > 0.0 && plugin.keyboard_level(61) < 1.0,
        "sostenuto does not capture later notes or recapture on repeated CC");
    pedal_event(66, 0, 0);
    require(audio.left[0] == 0.0f && !plugin.sostenuto_pedal_active(),
        "sostenuto release frees its captured note");

    note_event(true, 60, 0);
    pedal_event(66, 127, 0);
    pedal_event(64, 127, 0);
    note_event(false, 60, 0);
    pedal_event(66, 0, 0);
    require(audio.left[0] != 0.0f && plugin.sustain_pedal_active() &&
            !plugin.sostenuto_pedal_active() && plugin.keyboard_level(60) > 0.99,
        "sustain keeps a note after sostenuto is released");
    pedal_event(64, 0, 0);
    require(audio.left[0] == 0.0f && !plugin.sustain_pedal_active(),
        "the last released pedal frees the shared note");

    pedal_event(64, 127, 0);
    note_event(true, 60, 0);
    note_event(false, 60, 0);
    require(audio.left[0] != 0.0f, "note is held before all notes off");
    pedal_event(123, 0, 0);
    require(audio.left[0] == 0.0f && plugin.sustain_pedal_active(),
        "all notes off overrides sounding holds but keeps the physical pedal indicator");
    pedal_event(64, 0, 0);
    pedal_event(66, 127, 0);
    require(plugin.sostenuto_pedal_active(), "sostenuto is active before stop");
    interface->stop_processing(interface);
    require(!plugin.sustain_pedal_active() && !plugin.sostenuto_pedal_active() &&
            plugin.keyboard_level(60) == 0.0,
        "stop clears pedal indicators and keyboard state");
    interface->deactivate(interface);
}

void test_legacy_state() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    const auto first_sfz = make_instrument(directory, "first", 0.5f);
    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "legacy state plugin init");
    plugin.set_latch_enabled(true);
    plugin.set_velocity_enabled(false);
    const clap_plugin* interface = plugin.plugin_interface();
    MemoryStream saved;
    saved.data.push_back('A');
    saved.data.push_back('P');
    saved.data.push_back('N');
    saved.data.push_back('1');
    append_u32(saved.data, 1);
    append_double(saved.data, 12.5);
    append_double(saved.data, 30.0);
    const std::string path = first_sfz.string();
    append_u32(saved.data, static_cast<std::uint32_t>(path.size()));
    saved.data.insert(saved.data.end(), path.begin(), path.end());
    auto input = saved.input();
    const auto* state = state_for(interface);
    require(state != nullptr && state->load(interface, &input), "version one state remains readable");
    require(plugin.parameter_value(ParamId::attack_offset) == 12.5 &&
            plugin.parameter_value(ParamId::release_offset) == 30.0,
        "version one envelope values restore");
    require(plugin.parameter_value(ParamId::loop_mode) == 0.0 &&
            plugin.parameter_value(ParamId::panorama) == 0.0 &&
            plugin.parameter_value(ParamId::volume_db) == 0.0 &&
            !plugin.latch_enabled() && plugin.velocity_enabled(),
        "version one restores legacy defaults including latch off and velocity on");
    require(std::string(plugin.loaded_name()) == "first", "version one instrument restore");

    MemoryStream version_two;
    version_two.data = {'A', 'P', 'N', '1'};
    append_u32(version_two.data, 2);
    append_double(version_two.data, 12.5);
    append_double(version_two.data, 30.0);
    append_double(version_two.data, 1.0);
    append_double(version_two.data, -35.0);
    const std::string version_two_path = first_sfz.string();
    append_u32(version_two.data, static_cast<std::uint32_t>(version_two_path.size()));
    version_two.data.insert(version_two.data.end(), version_two_path.begin(), version_two_path.end());
    Plugin version_two_plugin(&host);
    require(version_two_plugin.init(), "version two plugin init");
    version_two_plugin.set_latch_enabled(true);
    version_two_plugin.set_velocity_enabled(false);
    auto version_two_input = version_two.input();
    require(state_for(version_two_plugin.plugin_interface())->load(
        version_two_plugin.plugin_interface(), &version_two_input), "version two state remains readable");
    require(version_two_plugin.parameter_value(ParamId::loop_mode) == 1.0 &&
            version_two_plugin.parameter_value(ParamId::panorama) == -35.0 &&
            version_two_plugin.parameter_value(ParamId::volume_db) == 0.0 &&
            !version_two_plugin.latch_enabled() && version_two_plugin.velocity_enabled(),
        "version two preserves legacy values and defaults latch off and velocity on");

    MemoryStream version_three;
    version_three.data = {'A', 'P', 'N', '1'};
    append_u32(version_three.data, 3);
    append_double(version_three.data, 12.5);
    append_double(version_three.data, 30.0);
    append_double(version_three.data, 1.0);
    append_double(version_three.data, -35.0);
    append_double(version_three.data, -6.0);
    const std::string version_three_path = first_sfz.string();
    append_u32(version_three.data, static_cast<std::uint32_t>(version_three_path.size()));
    version_three.data.insert(version_three.data.end(), version_three_path.begin(), version_three_path.end());
    Plugin version_three_plugin(&host);
    require(version_three_plugin.init(), "version three plugin init");
    version_three_plugin.set_latch_enabled(true);
    version_three_plugin.set_velocity_enabled(false);
    auto version_three_input = version_three.input();
    require(state_for(version_three_plugin.plugin_interface())->load(
        version_three_plugin.plugin_interface(), &version_three_input), "version three state remains readable");
    require(version_three_plugin.parameter_value(ParamId::attack_offset) == 12.5 &&
            version_three_plugin.parameter_value(ParamId::release_offset) == 30.0 &&
            version_three_plugin.parameter_value(ParamId::loop_mode) == 1.0 &&
            version_three_plugin.parameter_value(ParamId::panorama) == -35.0 &&
            version_three_plugin.parameter_value(ParamId::volume_db) == -6.0 &&
            !version_three_plugin.latch_enabled() && version_three_plugin.velocity_enabled() &&
            std::string(version_three_plugin.loaded_name()) == "first",
        "version three restores all former values and defaults the new switches");
}

void test_pending_load_and_parameter_retry() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-plugin-test-data";
    const auto first_sfz = make_instrument(directory, "first", 0.5f);
    const auto second_sfz = make_instrument(directory, "second", 0.25f);
    HostContext context;
    clap_host host = make_host(context);
    Plugin plugin(&host);
    require(plugin.init(), "pending plugin init");
    const clap_plugin* interface = plugin.plugin_interface();
    require(interface->activate(interface, 1000.0, 1, 64), "pending activate");
    require(plugin.load_sfz_file(first_sfz.string()), "pending first load");
    require(interface->start_processing(interface), "pending start");
    plugin.set_parameter_from_gui(ParamId::attack_offset, 25.0);
    plugin.set_parameter_from_gui(ParamId::release_offset, 50.0);
    plugin.set_parameter_from_gui(ParamId::loop_mode, 1.0);
    plugin.set_parameter_from_gui(ParamId::panorama, -35.0);
    plugin.set_parameter_from_gui(ParamId::volume_db, -6.0);
    plugin.set_latch_enabled(true);
    plugin.set_velocity_enabled(false);
    require(plugin.load_sfz_file(second_sfz.string()), "pending second load");
    require(context.restart_requests == 1, "restart requested");
    require(std::string(plugin.status_text()).find("Neustart") != std::string::npos, "pending status");
    interface->stop_processing(interface);
    interface->deactivate(interface);
    require(interface->activate(interface, 1000.0, 1, 64), "reactivate");
    require(std::string(plugin.loaded_name()) == "second", "pending instrument activated");
    require(interface->start_processing(interface), "pending restart processing");
    require(plugin.parameter_value(ParamId::attack_offset) == 25.0 &&
            plugin.parameter_value(ParamId::release_offset) == 50.0 &&
            plugin.parameter_value(ParamId::loop_mode) == 1.0 &&
            plugin.parameter_value(ParamId::panorama) == -35.0 &&
            plugin.parameter_value(ParamId::volume_db) == -6.0 &&
            plugin.latch_enabled() && !plugin.velocity_enabled(),
        "pending SFZ change and restart preserve every setting");

    OutputEvents settings_output;
    auto settings_output_interface = settings_output.interface();
    params_for(interface)->flush(interface, nullptr, &settings_output_interface);
    OutputEvents output;
    output.failures_before_success = 1;
    auto output_interface = output.interface();
    const auto* params = params_for(interface);
    plugin.begin_parameter_gesture(ParamId::attack_offset);
    plugin.set_parameter_from_gui(ParamId::attack_offset, 75.0);
    plugin.end_parameter_gesture(ParamId::attack_offset);
    params->flush(interface, nullptr, &output_interface);
    require(output.events.empty(), "failed output remains queued");
    params->flush(interface, nullptr, &output_interface);
    require(output.events.size() == 3, "gesture and value delivered");
    require(output.events[0].type == CLAP_EVENT_PARAM_GESTURE_BEGIN &&
            output.events[1].type == CLAP_EVENT_PARAM_VALUE &&
            output.events[2].type == CLAP_EVENT_PARAM_GESTURE_END, "gesture order");
    require(output.events[1].value == 75.0, "GUI value delivered");

    OutputEvents loop_output;
    loop_output.failures_before_success = 1;
    auto loop_output_interface = loop_output.interface();
    plugin.begin_parameter_gesture(ParamId::loop_mode);
    plugin.set_parameter_from_gui(ParamId::loop_mode, 1.0);
    plugin.end_parameter_gesture(ParamId::loop_mode);
    params->flush(interface, nullptr, &loop_output_interface);
    require(loop_output.events.empty(), "failed loop output remains queued");
    params->flush(interface, nullptr, &loop_output_interface);
    require(loop_output.events.size() == 3 &&
            loop_output.events[0].param_id == 3 &&
            loop_output.events[1].param_id == 3 && loop_output.events[1].value == 1.0 &&
            loop_output.events[2].param_id == 3, "loop gestures and value delivered");
    interface->stop_processing(interface);
    interface->deactivate(interface);
}

}

int main() {
    test_factory_and_metadata();
    test_wheel_steps();
    test_toggle_parameter_automation();
    test_processing_and_state();
    test_output_volume();
    test_keyboard_and_meter_decay();
    test_latch();
    test_velocity_override();
    test_pedals();
    test_legacy_state();
    test_pending_load_and_parameter_retry();
    std::cout << "All Anachronaut plug-in tests passed\n";
    return 0;
}
