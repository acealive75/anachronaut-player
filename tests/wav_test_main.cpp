#include "sample.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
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

void u16(std::vector<std::uint8_t>& data, std::uint16_t value) {
    data.push_back(static_cast<std::uint8_t>(value));
    data.push_back(static_cast<std::uint8_t>(value >> 8));
}

void u32(std::vector<std::uint8_t>& data, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8)
        data.push_back(static_cast<std::uint8_t>(value >> shift));
}

void u64(std::vector<std::uint8_t>& data, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8)
        data.push_back(static_cast<std::uint8_t>(value >> shift));
}

void tag(std::vector<std::uint8_t>& data, const char* value) {
    data.insert(data.end(), value, value + 4);
}

void set_u32(std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value) {
    for (int index = 0; index < 4; ++index)
        data[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
}

std::vector<std::uint8_t> with_smpl(std::vector<std::uint8_t> data, std::uint32_t type,
                                    std::uint32_t start, std::uint32_t end,
                                    std::uint32_t count = 1, bool header_only = false) {
    std::vector<std::uint8_t> payload(36, 0);
    set_u32(payload, 28, count);
    if (count > 0 && !header_only) {
        payload.resize(60, 0);
        set_u32(payload, 40, type);
        set_u32(payload, 44, start);
        set_u32(payload, 48, end);
    }
    std::vector<std::uint8_t> chunk;
    tag(chunk, "smpl");
    u32(chunk, static_cast<std::uint32_t>(payload.size()));
    chunk.insert(chunk.end(), payload.begin(), payload.end());
    if ((payload.size() & 1u) != 0)
        chunk.push_back(0);
    data.insert(data.begin() + 12, chunk.begin(), chunk.end());
    set_u32(data, 4, static_cast<std::uint32_t>(data.size() - 8));
    return data;
}

void write_file(const std::filesystem::path& path, const std::vector<std::uint8_t>& data) {
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

std::vector<std::uint8_t> wav_bytes(std::uint16_t format, std::uint16_t bits,
                                    std::uint16_t channels, std::uint32_t rate,
                                    const std::vector<std::uint8_t>& samples,
                                    bool extensible = false) {
    std::vector<std::uint8_t> data;
    tag(data, "RIFF");
    u32(data, 0);
    tag(data, "WAVE");
    tag(data, "fmt ");
    u32(data, extensible ? 40 : 16);
    u16(data, extensible ? 0xfffe : format);
    u16(data, channels);
    u32(data, rate);
    u32(data, rate * channels * (bits / 8));
    u16(data, static_cast<std::uint16_t>(channels * (bits / 8)));
    u16(data, bits);
    if (extensible) {
        u16(data, 22);
        u16(data, bits);
        u32(data, channels == 1 ? 0x4 : 0x3);
        u32(data, format);
        u16(data, 0);
        u16(data, 0x0010);
        data.insert(data.end(), {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71});
    }
    tag(data, "data");
    u32(data, static_cast<std::uint32_t>(samples.size()));
    data.insert(data.end(), samples.begin(), samples.end());
    const std::uint32_t riff_size = static_cast<std::uint32_t>(data.size() - 8);
    for (int index = 0; index < 4; ++index)
        data[4 + index] = static_cast<std::uint8_t>(riff_size >> (index * 8));
    return data;
}

void test_pcm24() {
    const auto path = std::filesystem::temp_directory_path() / "anachronaut-wav-format-tests" / "pcm24.wav";
    std::filesystem::create_directories(path.parent_path());
    std::vector<std::uint8_t> samples{
        0x00, 0x00, 0x00,
        0xff, 0xff, 0x7f,
        0x00, 0x00, 0x80
    };
    write_file(path, wav_bytes(1, 24, 1, 48000, samples));
    std::string error;
    const auto sample = load_wav_sample(path, error);
    check(sample != nullptr && error.empty(), "PCM24 loads");
    if (sample != nullptr) {
        check(sample->frames() == 3 && sample->channels == 1, "PCM24 frame count");
        check(std::abs(sample->left[0]) < 0.00001f && sample->left[1] > 0.9999f &&
            std::abs(sample->left[2] + 1.0f) < 0.00001f, "PCM24 normalization and sign");
    }
}

void test_pcm32_stereo() {
    const auto path = std::filesystem::temp_directory_path() / "anachronaut-wav-format-tests" / "pcm32-stereo.wav";
    std::vector<std::uint8_t> samples;
    u32(samples, 0x40000000);
    u32(samples, 0xc0000000);
    u32(samples, 0x7fffffff);
    u32(samples, 0x80000000);
    write_file(path, wav_bytes(1, 32, 2, 44100, samples));
    std::string error;
    const auto sample = load_wav_sample(path, error);
    check(sample != nullptr && sample->frames() == 2 && sample->channels == 2, "PCM32 stereo loads");
    if (sample != nullptr) {
        check(std::abs(sample->left[0] - 0.5f) < 0.00001f &&
            std::abs(sample->right[0] + 0.5f) < 0.00001f, "PCM32 stereo values");
        check(sample->left[1] > 0.9999f && std::abs(sample->right[1] + 1.0f) < 0.00001f,
            "PCM32 extrema");
    }
}

void test_float_formats() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-wav-format-tests";
    std::vector<std::uint8_t> float32_samples;
    const float values[] = {0.25f, -0.5f, std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity()};
    for (float value : values) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        u32(float32_samples, bits);
    }
    const auto float32_path = directory / "float32.wav";
    write_file(float32_path, wav_bytes(3, 32, 1, 48000, float32_samples));
    std::string error;
    const auto float32 = load_wav_sample(float32_path, error);
    check(float32 != nullptr && float32->frames() == 4, "float32 loads");
    if (float32 != nullptr) {
        check(std::abs(float32->left[0] - 0.25f) < 0.00001f &&
            std::abs(float32->left[1] + 0.5f) < 0.00001f, "float32 values");
        check(float32->left[2] == 0.0f && float32->left[3] == 0.0f,
            "non-finite float samples are silenced");
    }

    std::vector<std::uint8_t> float64_samples;
    const double doubles[] = {0.75, -0.25};
    for (double value : doubles) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        u64(float64_samples, bits);
    }
    const auto float64_path = directory / "float64.wav";
    write_file(float64_path, wav_bytes(3, 64, 1, 96000, float64_samples));
    const auto float64 = load_wav_sample(float64_path, error);
    check(float64 != nullptr && float64->frames() == 2 &&
        std::abs(float64->left[0] - 0.75f) < 0.00001f &&
        std::abs(float64->left[1] + 0.25f) < 0.00001f, "float64 loads and converts");
}

void test_extensible_and_chunks() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-wav-format-tests";
    std::vector<std::uint8_t> samples;
    u16(samples, 0x4000);
    u16(samples, 0xc000);
    const auto path = directory / "extensible.wav";
    write_file(path, wav_bytes(1, 16, 1, 48000, samples, true));
    std::string error;
    const auto sample = load_wav_sample(path, error);
    check(sample != nullptr && sample->frames() == 2 && sample->left[0] > 0.49f &&
        sample->left[1] < -0.49f, "extensible PCM WAV loads");

    auto odd = wav_bytes(1, 16, 1, 48000, samples);
    odd.insert(odd.begin() + 12, {'L', 'I', 'S', 'T', 1, 0, 0, 0, 0, 0});
    const auto odd_path = directory / "odd-chunk.wav";
    write_file(odd_path, odd);
    const auto odd_sample = load_wav_sample(odd_path, error);
    check(odd_sample != nullptr && odd_sample->frames() == 2, "odd-sized chunks use padding");
}

void test_embedded_loop_metadata() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-wav-format-tests";
    const std::vector<std::uint8_t> samples(16, 0);
    const auto base = wav_bytes(1, 16, 1, 44100, samples);
    std::string error;

    const auto forward_path = directory / "embedded-forward.wav";
    write_file(forward_path, with_smpl(base, 0, 2, 5));
    const auto forward = load_wav_sample(forward_path, error);
    check(forward != nullptr && forward->has_embedded_loop &&
        forward->embedded_loop_start == 2 && forward->embedded_loop_end_exclusive == 6,
        "forward smpl loop uses inclusive end converted to exclusive boundary");

    const auto clamped_path = directory / "embedded-clamped.wav";
    write_file(clamped_path, with_smpl(base, 0, 2, 99));
    const auto clamped = load_wav_sample(clamped_path, error);
    check(clamped != nullptr && clamped->has_embedded_loop &&
        clamped->embedded_loop_start == 2 && clamped->embedded_loop_end_exclusive == 8,
        "embedded loop end is clamped to the WAV frame count");

    const auto backward_path = directory / "embedded-backward.wav";
    write_file(backward_path, with_smpl(base, 2, 2, 5));
    const auto backward = load_wav_sample(backward_path, error);
    check(backward != nullptr && !backward->has_embedded_loop,
        "unsupported backward loops are ignored");

    const auto invalid_path = directory / "embedded-invalid.wav";
    write_file(invalid_path, with_smpl(base, 0, 7, 2));
    const auto invalid = load_wav_sample(invalid_path, error);
    check(invalid != nullptr && !invalid->has_embedded_loop,
        "invalid embedded loop ranges are ignored");

    const auto zero_path = directory / "embedded-zero.wav";
    write_file(zero_path, with_smpl(base, 0, 0, 0, 0));
    const auto zero = load_wav_sample(zero_path, error);
    check(zero != nullptr && !zero->has_embedded_loop,
        "zero smpl loop count leaves the sample non-looping");

    const auto truncated_path = directory / "embedded-truncated.wav";
    write_file(truncated_path, with_smpl(base, 0, 2, 5, 1, true));
    const auto truncated = load_wav_sample(truncated_path, error);
    check(truncated != nullptr && !truncated->has_embedded_loop,
        "truncated smpl loop records are ignored safely");
}

void test_malformed_and_unsupported() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-wav-format-tests";
    std::string error;
    const auto unsupported_path = directory / "unsupported.wav";
    write_file(unsupported_path, wav_bytes(1, 8, 1, 48000, {0x80}));
    check(load_wav_sample(unsupported_path, error) == nullptr && !error.empty(),
        "unsupported PCM8 is rejected");

    auto malformed = wav_bytes(1, 16, 1, 48000, {0, 0});
    malformed[40] = 0xff;
    malformed[41] = 0xff;
    malformed[42] = 0xff;
    malformed[43] = 0x7f;
    const auto malformed_path = directory / "malformed.wav";
    write_file(malformed_path, malformed);
    check(load_wav_sample(malformed_path, error) == nullptr && !error.empty(),
        "out-of-bounds chunks are rejected");

    auto bad_align = wav_bytes(1, 16, 2, 48000, {0, 0});
    bad_align[32] = 2;
    bad_align[33] = 0;
    const auto bad_align_path = directory / "bad-align.wav";
    write_file(bad_align_path, bad_align);
    check(load_wav_sample(bad_align_path, error) == nullptr && !error.empty(),
        "invalid block alignment is rejected");
}

}

int main() {
    const auto directory = std::filesystem::temp_directory_path() / "anachronaut-wav-format-tests";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    test_pcm24();
    test_pcm32_stereo();
    test_float_formats();
    test_extensible_and_chunks();
    test_embedded_loop_metadata();
    test_malformed_and_unsupported();
    std::filesystem::remove_all(directory);
    if (failures != 0)
        return 1;
    std::cout << "All Anachronaut WAV tests passed\n";
    return 0;
}
