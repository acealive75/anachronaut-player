#include "sampler_engine.h"
#include "sfz.h"
#include "sample.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace anachronaut;

int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void check_output(const std::vector<float>& actual, const std::vector<float>& expected,
                  const char* message) {
    bool matches = actual.size() == expected.size();
    for (std::size_t i = 0; matches && i < actual.size(); ++i)
        matches = std::abs(actual[i] - expected[i]) < 0.0001f;
    check(matches, message);
}

void write_u16(std::ofstream& output, std::uint16_t value) {
    const char bytes[] = {static_cast<char>(value & 0xff), static_cast<char>(value >> 8)};
    output.write(bytes, 2);
}

void write_u32(std::ofstream& output, std::uint32_t value) {
    const char bytes[] = {static_cast<char>(value & 0xff), static_cast<char>((value >> 8) & 0xff),
        static_cast<char>((value >> 16) & 0xff), static_cast<char>((value >> 24) & 0xff)};
    output.write(bytes, 4);
}

void write_wav(const std::filesystem::path& path, const std::vector<float>& left,
               const std::vector<float>& right, std::uint32_t sample_rate = 48000) {
    const bool stereo = !right.empty();
    const std::uint16_t channels = stereo ? 2 : 1;
    const std::uint32_t data_size = static_cast<std::uint32_t>(left.size() * channels * 2);
    std::ofstream output(path, std::ios::binary);
    output.write("RIFF", 4);
    write_u32(output, 36 + data_size);
    output.write("WAVEfmt ", 8);
    write_u32(output, 16);
    write_u16(output, 1);
    write_u16(output, channels);
    write_u32(output, sample_rate);
    write_u32(output, sample_rate * channels * 2);
    write_u16(output, channels * 2);
    write_u16(output, 16);
    output.write("data", 4);
    write_u32(output, data_size);
    for (std::size_t i = 0; i < left.size(); ++i) {
        const auto sample = static_cast<std::int16_t>(std::lround(std::clamp(left[i], -1.0f, 1.0f) * 32767.0f));
        write_u16(output, static_cast<std::uint16_t>(sample));
        if (stereo) {
            const auto other = static_cast<std::int16_t>(std::lround(std::clamp(right[i], -1.0f, 1.0f) * 32767.0f));
            write_u16(output, static_cast<std::uint16_t>(other));
        }
    }
}

void set_vector_u32(std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value) {
    for (int index = 0; index < 4; ++index)
        data[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
}

void append_vector_u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8)
        data.push_back(static_cast<std::uint8_t>(value >> shift));
}

void add_embedded_loop(const std::filesystem::path& path, std::uint32_t start, std::uint32_t end) {
    std::ifstream input(path, std::ios::binary);
    std::vector<std::uint8_t> data(std::filesystem::file_size(path));
    input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    std::vector<std::uint8_t> payload(60, 0);
    set_vector_u32(payload, 28, 1);
    set_vector_u32(payload, 40, 0);
    set_vector_u32(payload, 44, start);
    set_vector_u32(payload, 48, end);
    std::vector<std::uint8_t> chunk{'s', 'm', 'p', 'l'};
    append_vector_u32(chunk, static_cast<std::uint32_t>(payload.size()));
    chunk.insert(chunk.end(), payload.begin(), payload.end());
    data.insert(data.begin() + 12, chunk.begin(), chunk.end());
    set_vector_u32(data, 4, static_cast<std::uint32_t>(data.size() - 8));
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

void write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream output(path, std::ios::binary);
    output << text;
}

std::shared_ptr<Sample> make_sample(const std::vector<float>& values, std::uint32_t rate = 48000) {
    auto sample = std::make_shared<Sample>();
    sample->sample_rate = rate;
    sample->channels = 1;
    sample->left = values;
    sample->path = "manual.wav";
    return sample;
}

std::shared_ptr<Instrument> make_instrument(const std::shared_ptr<Sample>& sample) {
    auto instrument = std::make_shared<Instrument>();
    Region region;
    region.sample = sample;
    region.loop_end = sample->frames();
    instrument->regions.push_back(region);
    return instrument;
}

void test_wav_and_sfz() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-player-tests";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    write_wav(directory / "a.wav", std::vector<float>(32, 0.25f), {});
    write_wav(directory / "b.wav", std::vector<float>(32, 0.75f), {});
    write_wav(directory / "c.wav", std::vector<float>(32, 0.5f), {});
    write_wav(directory / "other sample.wav", std::vector<float>{1.0f, 2.0f, 3.0f, 4.0f}, {});

    std::string error;
    const auto wav = load_wav_sample(directory / "a.wav", error);
    check(wav != nullptr && error.empty(), "PCM16 WAV loads");
    check(wav != nullptr && wav->frames() == 32 && wav->channels == 1,
        "WAV frame count and channel count are correct");
    check(wav != nullptr && std::abs(wav->left[0] - 0.25f) < 0.0001f,
        "WAV samples are normalized");

    write_text(directory / "instrument.sfz",
        "<global> ampeg_attack=0.01 ampeg_release=0.2 lokey=60 hikey=60 pitch_keycenter=60 seq_length=2\n"
        "<group> seq_position=1\n"
        "<region> seq_position=1 lovel=1 hivel=64 sample=a.wav\n"
        "<region> seq_position=1 lovel=65 hivel=127 sample=c.wav\n"
        "<group> seq_position=2\n"
        "<region> lovel=1 hivel=64 sample=b.wav\n"
        "<region> lovel=65 hivel=127 sample=a.wav\n"
        "<group> seq_length=0 seq_position=0 key=62\n"
        "<region> sample=\"other sample.wav\" loop_mode=loop_continuous loop_start=1 loop_end=2\n");
    const auto loaded = load_sfz(directory / "instrument.sfz");
    check(loaded.ok(), "SFZ with round robin and quoted sample path loads");
    if (loaded.ok()) {
        check(loaded.instrument->regions.size() == 5, "all SFZ regions are parsed");
        check(loaded.instrument->round_robin_groups == 1,
            "velocity layers share one round-robin group");
        check(loaded.instrument->regions[0].attack_seconds == 0.01 &&
            loaded.instrument->regions[0].release_seconds == 0.2,
            "global envelope values are inherited");
        const auto& loop_region = loaded.instrument->regions.back();
        check(loop_region.loop_start == 1 && loop_region.loop_end == 3,
            "inclusive SFZ loop_end becomes an exclusive engine boundary");
        check(loop_region.matches(62, 100) && !loop_region.matches(61, 100),
            "key ranges are applied");
    }

    write_text(directory / "multiple.sfz",
        "<region> sample=a.wav <region> sample=b.wav // <region> sample=c.wav\n");
    const auto multiple = load_sfz(directory / "multiple.sfz");
    check(multiple.ok() && multiple.instrument->regions.size() == 2,
        "multiple headers on one line are parsed without reading comments as headers");

    const auto rooted_samples = directory / "Novachord" / "Novachord Octave Strings";
    std::filesystem::create_directories(rooted_samples);
    write_wav(rooted_samples / "Octave Strings01 C2.wav", std::vector<float>(32, 0.5f), {});
    write_text(directory / "rooted.sfz",
        "// Novachord Octave Strings\n"
        "<group>\n"
        "<region> sample=\\Novachord\\Novachord Octave Strings\\Octave Strings01 C2.wav key=36 lokey=0 hikey=38\n");
    const auto rooted = load_sfz(directory / "rooted.sfz");
    check(rooted.ok() && rooted.instrument->regions.size() == 1,
        "unquoted spaces and leading backslashes in sample paths load");
    if (rooted.ok() && !rooted.instrument->regions.empty()) {
        const auto& region = rooted.instrument->regions[0];
        check(region.sample->path.find("Octave Strings01 C2.wav") != std::string::npos &&
            region.key_center == 36 && region.lo_key == 0 && region.hi_key == 38,
            "the complete unquoted sample path and following opcodes are preserved");
    }

    write_text(directory / "broken.sfz", "<region> sample=missing.wav\n");
    const auto broken = load_sfz(directory / "broken.sfz");
    check(!broken.ok() && !broken.error.empty(), "missing samples produce a useful load error");
    std::filesystem::remove_all(directory);
}

void test_embedded_wav_loops() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-player-tests";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    const auto wav_path = directory / "loop.wav";
    write_wav(wav_path, std::vector<float>(16, 0.25f), {});
    add_embedded_loop(wav_path, 4, 11);

    write_text(directory / "embedded.sfz", "<region> sample=loop.wav key=60\n");
    const auto loaded = load_sfz(directory / "embedded.sfz");
    check(loaded.ok() && loaded.instrument->regions.size() == 1,
        "SFZ with an embedded WAV loop loads");
    if (loaded.ok() && !loaded.instrument->regions.empty()) {
        const auto& region = loaded.instrument->regions[0];
        check(region.loop_mode == LoopMode::loop_continuous && region.loop_start == 4 &&
            region.loop_end == 12,
            "Auto adopts the embedded WAV loop when SFZ loop opcodes are missing");
        SamplerEngine engine;
        engine.set_sample_rate(48000);
        engine.set_instrument(loaded.instrument.get());
        engine.note_on(60, 127, 0, 1);
        std::vector<float> output(14, 0.0f);
        engine.render_add_float(output.data(), nullptr, output.size());
        check(engine.active_voices() == 1 && std::abs(engine.voice_info(0).position - 6.0) < 0.0001,
            "embedded WAV loop wraps during Auto playback");

        engine.set_loop_override(LoopOverride::disabled);
        engine.set_instrument(loaded.instrument.get());
        engine.note_on(60, 127, 0, 2);
        std::fill(output.begin(), output.end(), 0.0f);
        engine.render_add_float(output.data(), nullptr, output.size());
        check(std::abs(engine.voice_info(0).position - 14.0) < 0.0001,
            "Aus overrides an embedded WAV loop");
    }

    write_text(directory / "explicit-off.sfz",
        "<region> sample=loop.wav key=60 loop_mode=no_loop\n");
    const auto explicit_off = load_sfz(directory / "explicit-off.sfz");
    check(explicit_off.ok() && explicit_off.instrument->regions[0].loop_mode == LoopMode::no_loop,
        "explicit SFZ no_loop overrides embedded WAV metadata");

    write_text(directory / "explicit-points.sfz",
        "<region> sample=loop.wav key=60 loop_mode=loop_sustain loop_start=2 loop_end=5\n");
    const auto explicit_points = load_sfz(directory / "explicit-points.sfz");
    check(explicit_points.ok() &&
        explicit_points.instrument->regions[0].loop_mode == LoopMode::loop_sustain &&
        explicit_points.instrument->regions[0].loop_start == 2 &&
        explicit_points.instrument->regions[0].loop_end == 6,
        "explicit SFZ mode and loop points override embedded WAV metadata");

    write_text(directory / "partial-points.sfz",
        "<region> sample=loop.wav key=60 loop_start=2\n");
    const auto partial_points = load_sfz(directory / "partial-points.sfz");
    check(partial_points.ok() &&
        partial_points.instrument->regions[0].loop_mode == LoopMode::loop_continuous &&
        partial_points.instrument->regions[0].loop_start == 2 &&
        partial_points.instrument->regions[0].loop_end == 12,
        "missing SFZ loop values inherit the remaining embedded WAV values");
    std::filesystem::remove_all(directory);
}

void test_includes() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-player-tests";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory / "maps");
    std::filesystem::create_directories(directory / "nested");
    write_wav(directory / "a.wav", std::vector<float>(32, 0.25f), {});
    write_wav(directory / "b.wav", std::vector<float>(32, 0.75f), {});

    write_text(directory / "maps/first.sfz",
        "<group> seq_position=1\n"
        "<region> sample=a.wav key=60\n"
        "#include \"nested/shared.sfz\"\n");
    write_text(directory / "nested/shared.sfz", "<region> sample=b.wav key=62\n");
    write_text(directory / "main.sfz",
        "<global> seq_length=2\n"
        "#include \"maps/first.sfz\"\n"
        "<group> seq_position=2\n"
        "<region> sample=a.wav key=60\n");
    const auto loaded = load_sfz(directory / "main.sfz");
    check(loaded.ok() && loaded.instrument->regions.size() == 3,
        "nested includes are expanded relative to the main SFZ directory");
    if (loaded.ok() && loaded.instrument->regions.size() == 3) {
        check(loaded.instrument->regions[1].sample->path.find("b.wav") != std::string::npos &&
            loaded.instrument->regions[1].round_robin_position == 1 &&
            loaded.instrument->regions[2].round_robin_position == 2,
            "included regions retain samples and round-robin inheritance");
    }

    write_text(directory / "maps/layer one.sfz", "<region> sample=a.wav key=60\n");
    write_text(directory / "repeat.sfz",
        "<master> hivel=31 #include \"maps/layer one.sfz\"\n"
        "<master> lovel=32 hivel=127\n"
        "#include \"maps/layer one.sfz\"\n");
    const auto repeated = load_sfz(directory / "repeat.sfz");
    check(repeated.ok() && repeated.instrument->regions.size() == 2 &&
        repeated.instrument->regions[0].hi_velocity == 31 &&
        repeated.instrument->regions[1].lo_velocity == 32,
        "repeated includes with quoted spaces preserve master inheritance");

    write_text(directory / "missing_include.sfz",
        "#include \"maps/missing.sfz\"\n<region> sample=a.wav key=60\n");
    const auto missing = load_sfz(directory / "missing_include.sfz");
    check(missing.ok() && !missing.instrument->warnings.empty(),
        "a missing include leaves a warning without discarding direct regions");

    write_text(directory / "cycle.sfz", "#include \"cycle.sfz\"\n");
    const auto cycle = load_sfz(directory / "cycle.sfz");
    check(!cycle.ok() && cycle.error.find("Zykl") != std::string::npos,
        "include cycles are rejected");
    std::filesystem::remove_all(directory);
}

void test_header_scopes() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-player-tests";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    write_wav(directory / "a.wav", std::vector<float>(32, 0.25f), {});
    write_wav(directory / "b.wav", std::vector<float>(32, 0.5f), {});
    write_wav(directory / "c.wav", std::vector<float>(32, 0.75f), {});
    write_text(directory / "scopes.sfz",
        "<global> volume=-6 seq_length=4\n"
        "<group> hivel=31 seq_position=1\n"
        "<region> sample=a.wav key=60\n"
        "<group> seq_position=2\n"
        "<region> sample=b.wav key=60\n"
        "<master> lovel=96 seq_position=1\n"
        "<region> sample=c.wav key=60\n"
        "<global> volume=3 seq_length=0\n"
        "<region> sample=a.wav key=60\n");
    const auto loaded = load_sfz(directory / "scopes.sfz");
    check(loaded.ok() && loaded.instrument->regions.size() == 4,
        "header scope fixture loads all regions");
    if (loaded.ok() && loaded.instrument->regions.size() == 4) {
        const auto& regions = loaded.instrument->regions;
        check(regions[0].hi_velocity == 31 && regions[1].hi_velocity == 127,
            "a new group does not inherit the previous group hivel");
        check(regions[1].volume_db == -6.0 && regions[1].round_robin_position == 2,
            "global values survive a group change while group values reset");
        check(regions[2].lo_velocity == 96 && regions[2].hi_velocity == 127 &&
            regions[2].volume_db == -6.0,
            "a new master resets group and previous master values");
        check(regions[3].volume_db == 3.0 && regions[3].lo_velocity == 0 &&
            regions[3].hi_velocity == 127 && regions[3].round_robin_length == 0,
            "a new global replaces all lower scopes and previous global values");
    }
    std::filesystem::remove_all(directory);
}

void test_round_robin() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-player-tests";
    std::filesystem::create_directories(directory);
    write_wav(directory / "a.wav", std::vector<float>(32, 0.25f), {});
    write_wav(directory / "b.wav", std::vector<float>(32, 0.75f), {});
    write_wav(directory / "c.wav", std::vector<float>(32, 0.5f), {});
    write_text(directory / "instrument.sfz",
        "<global> key=60 seq_length=2\n"
        "<group>\n"
        "<region> lovel=1 hivel=64 sample=a.wav\n"
        "<region> lovel=65 hivel=127 sample=c.wav\n"
        "<group> seq_position=2\n"
        "<region> lovel=1 hivel=64 sample=b.wav\n"
        "<region> lovel=65 hivel=127 sample=a.wav\n");
    const auto loaded = load_sfz(directory / "instrument.sfz");
    check(loaded.ok(), "round-robin fixture loads");
    if (!loaded.ok()) {
        std::filesystem::remove_all(directory);
        return;
    }
    check(loaded.instrument->regions.size() == 4 &&
        loaded.instrument->regions[0].round_robin_position == 1 &&
        loaded.instrument->regions[1].round_robin_position == 1 &&
        loaded.instrument->regions[2].round_robin_position == 2 &&
        loaded.instrument->regions[3].round_robin_position == 2,
        "missing seq_position defaults to position one");
    SamplerEngine engine;
    engine.set_instrument(loaded.instrument.get());
    engine.note_on(60, 32, 0, 1);
    const auto first_voice = engine.voice_info(0);
    check(first_voice.active && first_voice.note_id == 1 && first_voice.sample != nullptr &&
        first_voice.sample->path.find("a.wav") != std::string::npos,
        "the first round-robin note starts the default-position region");
    engine.note_on(60, 32, 0, 2);
    engine.note_on(60, 32, 0, 3);
    check(engine.active_voices() == 3, "round-robin note-ons create voices");
    bool first = false;
    bool second = false;
    bool third = false;
    bool velocity_layer = false;
    for (std::size_t i = 0; i < SamplerEngine::max_voices; ++i) {
        const auto info = engine.voice_info(i);
        if (!info.active || info.sample == nullptr)
            continue;
        const std::string path = info.sample->path;
        first = first || path.find("a.wav") != std::string::npos;
        second = second || path.find("b.wav") != std::string::npos;
        third = third || info.note_id == 3;
    }
    check(first && second && third, "sequential round robin alternates samples");
    SamplerEngine velocity_engine;
    velocity_engine.set_instrument(loaded.instrument.get());
    velocity_engine.note_on(60, 90, 0, 4);
    const auto velocity_voice = velocity_engine.voice_info(0);
    velocity_layer = velocity_voice.active && velocity_voice.sample != nullptr &&
        velocity_voice.sample->path.find("c.wav") != std::string::npos;
    check(velocity_layer, "round robin selects the matching velocity layer");

    write_text(directory / "zero.sfz",
        "<global> key=60 seq_length=2\n"
        "<region> sample=a.wav seq_position=0\n"
        "<region> sample=b.wav seq_position=1\n");
    const auto zero = load_sfz(directory / "zero.sfz");
    check(zero.ok() && zero.instrument->regions.size() == 1 &&
        zero.instrument->regions[0].sample->path.find("b.wav") != std::string::npos,
        "an explicit seq_position zero remains distinct from a missing value");
    std::filesystem::remove_all(directory);
}

void test_envelope_and_end() {
    auto sample = make_sample(std::vector<float>(100, 1.0f), 1000);
    auto instrument = make_instrument(sample);
    SamplerEngine engine;
    engine.set_sample_rate(1000);
    engine.set_instrument(instrument.get());
    engine.set_envelope_offsets(0.01, 0.02);
    engine.note_on(60, 127, 0, 1);
    std::vector<float> left(5, 0.0f);
    engine.render_add_float(left.data(), nullptr, left.size());
    const auto attack_info = engine.voice_info(0);
    check(attack_info.active && attack_info.gain > 0.0 && attack_info.gain < 1.0,
        "attack offset creates a gradual attack");
    engine.note_off(60, 0, 1);
    std::vector<float> release(5, 0.0f);
    engine.render_add_float(release.data(), nullptr, release.size());
    const auto release_info = engine.voice_info(0);
    check(release_info.active && release_info.gain < attack_info.gain,
        "release offset reduces the gain after note-off");
    std::vector<float> tail(30, 0.0f);
    engine.render_add_float(tail.data(), nullptr, tail.size());
    check(engine.active_voices() == 0, "release finishes and deactivates the voice");

    auto short_sample = make_sample(std::vector<float>{1.0f, 1.0f}, 48000);
    auto short_instrument = make_instrument(short_sample);
    engine.set_instrument(short_instrument.get());
    engine.set_envelope_offsets(0.0, 0.0);
    engine.note_on(60, 127, 0, 1);
    std::vector<float> end(4, 0.0f);
    engine.render_add_float(end.data(), nullptr, end.size());
    check(engine.active_voices() == 0, "sample end deactivates a non-looping voice");
}

void test_loop_and_voice_limit() {
    auto sample = make_sample(std::vector<float>{1.0f, 2.0f, 3.0f, 4.0f}, 4);
    auto instrument = make_instrument(sample);
    instrument->regions[0].loop_mode = LoopMode::loop_continuous;
    instrument->regions[0].loop_start = 1;
    instrument->regions[0].loop_end = 3;
    SamplerEngine engine;
    engine.set_sample_rate(4);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 1);
    std::vector<float> output(8, 0.0f);
    engine.render_add_float(output.data(), nullptr, output.size());
    const std::vector<float> expected{1.0f, 2.0f, 3.0f, 2.0f, 3.0f, 2.0f, 3.0f, 2.0f};
    bool loop_ok = true;
    for (std::size_t i = 0; i < output.size(); ++i)
        loop_ok = loop_ok && std::abs(output[i] - expected[i]) < 0.0001f;
    check(loop_ok, "continuous loop wraps at the configured boundaries");
    check(engine.active_voices() == 1, "looping voice remains active");

    engine.set_instrument(instrument.get());
    for (int i = 0; i < 100; ++i)
        engine.note_on(60, 100, 0, i);
    check(engine.active_voices() == SamplerEngine::max_voices,
        "voice pool remains bounded and steals oldest voices");
}

void test_loop_override_and_panorama() {
    auto sample = make_sample(std::vector<float>{1.0f, 2.0f, 3.0f, 4.0f}, 4);
    auto instrument = make_instrument(sample);
    SamplerEngine engine;
    engine.set_sample_rate(4);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 1);
    std::vector<float> left(6, 0.0f);
    std::vector<float> right(6, 0.0f);
    engine.render_add_float(left.data(), right.data(), left.size());
    check_output(left, {1.0f, 2.0f, 3.0f, 4.0f, 0.0f, 0.0f},
        "automatic mode preserves a non-looping region");
    check_output(right, left, "center panorama keeps mono samples on both channels");
    check(engine.active_voices() == 0, "automatic non-looping voice ends at sample end");

    instrument->regions[0].loop_mode = LoopMode::loop_continuous;
    instrument->regions[0].loop_start = 1;
    instrument->regions[0].loop_end = 3;
    engine.set_loop_override(LoopOverride::disabled);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 2);
    std::fill(left.begin(), left.end(), 0.0f);
    engine.render_add_float(left.data(), nullptr, left.size());
    check_output(left, {1.0f, 2.0f, 3.0f, 4.0f, 0.0f, 0.0f},
        "disabled mode overrides continuous SFZ looping");
    check(engine.active_voices() == 0, "disabled looping allows sample end");

    engine.set_loop_override(LoopOverride::enabled);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 3);
    std::fill(left.begin(), left.end(), 0.0f);
    engine.render_add_float(left.data(), nullptr, left.size());
    check_output(left, {1.0f, 2.0f, 3.0f, 2.0f, 3.0f, 2.0f},
        "enabled mode uses valid existing loop points");
    check(engine.active_voices() == 1, "forced loop remains active");

    instrument->regions[0].loop_mode = LoopMode::no_loop;
    instrument->regions[0].loop_start = 0;
    instrument->regions[0].loop_end = 0;
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 4);
    std::fill(left.begin(), left.end(), 0.0f);
    engine.render_add_float(left.data(), nullptr, left.size());
    check_output(left, {1.0f, 2.0f, 3.0f, 4.0f, 1.0f, 2.0f},
        "enabled mode loops the whole sample without loop points");

    instrument->regions[0].loop_start = 99;
    instrument->regions[0].loop_end = 100;
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 5);
    std::fill(left.begin(), left.end(), 0.0f);
    engine.render_add_float(left.data(), nullptr, 5);
    check_output(std::vector<float>(left.begin(), left.begin() + 5),
        {1.0f, 2.0f, 3.0f, 4.0f, 1.0f},
        "invalid forced loop points fall back to the whole sample");

    instrument->regions[0].loop_mode = LoopMode::one_shot;
    instrument->regions[0].loop_start = 0;
    instrument->regions[0].loop_end = 0;
    engine.set_loop_override(LoopOverride::automatic);
    engine.set_envelope_offsets(0.0, 0.0);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 6);
    engine.note_off(60, 0, 6);
    check(engine.active_voices() == 1, "automatic mode preserves one-shot note-off behavior");

    engine.set_loop_override(LoopOverride::enabled);
    engine.set_envelope_offsets(0.0, 0.5);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 7);
    engine.note_off(60, 0, 7);
    check(engine.active_voices() == 1, "forced one-shot enters its release");
    engine.render_add_float(left.data(), right.data(), 4);
    check(engine.active_voices() == 0, "forced one-shot release cannot loop forever");

    instrument->regions[0].loop_mode = LoopMode::no_loop;
    engine.set_loop_override(LoopOverride::automatic);
    engine.set_envelope_offsets(0.0, 0.0);
    engine.set_panorama(-1.0);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 8);
    std::fill(left.begin(), left.end(), 0.0f);
    std::fill(right.begin(), right.end(), 0.0f);
    engine.render_add_float(left.data(), right.data(), 2);
    check_output(std::vector<float>(left.begin(), left.begin() + 2), {1.0f, 2.0f},
        "hard left keeps the left channel");
    check_output(std::vector<float>(right.begin(), right.begin() + 2), {0.0f, 0.0f},
        "hard left mutes the right channel");

    engine.set_panorama(1.0);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 9);
    std::fill(left.begin(), left.end(), 0.0f);
    std::fill(right.begin(), right.end(), 0.0f);
    engine.render_add_float(left.data(), right.data(), 2);
    check_output(std::vector<float>(left.begin(), left.begin() + 2), {0.0f, 0.0f},
        "hard right mutes the left channel");
    check_output(std::vector<float>(right.begin(), right.begin() + 2), {1.0f, 2.0f},
        "hard right keeps the right channel");

    engine.set_panorama(-0.5);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 10);
    std::fill(left.begin(), left.end(), 0.0f);
    std::fill(right.begin(), right.end(), 0.0f);
    engine.render_add_float(left.data(), right.data(), 1);
    check(left[0] == 1.0f && right[0] == 0.5f,
        "intermediate panorama attenuates only the opposite channel");
}

void test_forced_loop_crossfade() {
    std::vector<float> values(40, 0.0f);
    for (std::size_t i = 30; i < values.size(); ++i)
        values[i] = static_cast<float>(i - 30) / 9.0f;
    auto sample = make_sample(values, 1000);
    auto instrument = make_instrument(sample);
    SamplerEngine engine;
    engine.set_sample_rate(1000);
    engine.set_loop_override(LoopOverride::enabled);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 1);
    std::vector<float> left(41, 0.0f);
    std::vector<float> right(41, 0.0f);
    engine.render_add_float(left.data(), right.data(), left.size());
    const double pi = std::acos(-1.0);
    check(std::abs(left[30]) < 0.0001f, "crossfade starts without an additional jump");
    check(std::abs(left[35] - (5.0 / 9.0) * std::cos(0.5 * pi / 2.0)) < 0.0001,
        "crossfade attenuates the loop tail with an equal-power curve");
    check(std::abs(left[39] - std::cos(0.9 * pi / 2.0)) < 0.0001,
        "crossfade reaches the loop boundary smoothly");
    check(std::abs(left[40]) < 0.0001f && std::abs(left[40] - left[39]) < 0.2f,
        "wrapped loop no longer jumps from full tail level to the head");
    check(left == right, "crossfade preserves centered stereo output");
    check(engine.active_voices() == 1 && std::abs(engine.voice_info(0).position - 11.0) < 0.0001,
        "crossfade wrap continues at the overlapped loop position");

    instrument->regions[0].loop_mode = LoopMode::loop_continuous;
    engine.set_loop_override(LoopOverride::automatic);
    engine.set_instrument(instrument.get());
    engine.note_on(60, 127, 0, 2);
    std::fill(left.begin(), left.end(), 0.0f);
    engine.render_add_float(left.data(), nullptr, left.size());
    check(std::abs(left[39] - 1.0f) < 0.0001f && std::abs(left[40]) < 0.0001f,
        "automatic mode keeps the original SFZ loop behavior");

    auto short_sample = make_sample(std::vector<float>{1.0f, 2.0f, 3.0f}, 1000);
    auto short_instrument = make_instrument(short_sample);
    engine.set_loop_override(LoopOverride::enabled);
    engine.set_instrument(short_instrument.get());
    engine.note_on(60, 127, 0, 3);
    std::vector<float> short_output(6, 0.0f);
    engine.render_add_float(short_output.data(), nullptr, short_output.size());
    check_output(short_output, {1.0f, 2.0f, 3.0f, 1.0f, 2.0f, 3.0f},
        "very short loops bypass crossfade and retain their original wrapping");
}

}

int main() {
    test_wav_and_sfz();
    test_embedded_wav_loops();
    test_includes();
    test_header_scopes();
    test_round_robin();
    test_envelope_and_end();
    test_loop_and_voice_limit();
    test_loop_override_and_panorama();
    test_forced_loop_crossfade();
    if (failures != 0) {
        std::cerr << failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "All Anachronaut core tests passed\n";
    return 0;
}
