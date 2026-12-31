#include "sample.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace anachronaut {
namespace {

constexpr std::uint64_t max_wav_bytes = 512ull * 1024ull * 1024ull;

std::uint16_t read_u16(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset]) |
        static_cast<std::uint16_t>(data[offset + 1] << 8);
}

std::uint32_t read_u32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
        (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
        (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
        (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

std::uint64_t read_u64(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint64_t>(read_u32(data, offset)) |
        (static_cast<std::uint64_t>(read_u32(data, offset + 4)) << 32);
}

bool has_tag(const std::vector<std::uint8_t>& data, std::size_t offset, const char* tag) {
    return offset + 4 <= data.size() && std::memcmp(data.data() + offset, tag, 4) == 0;
}

float read_sample(const std::vector<std::uint8_t>& data, std::size_t offset,
                  std::uint16_t format, std::uint16_t bits) {
    if (format == 1 && bits == 16) {
        const auto value = static_cast<std::int16_t>(read_u16(data, offset));
        return static_cast<float>(value / 32768.0);
    }
    if (format == 1 && bits == 24) {
        std::int32_t value = static_cast<std::int32_t>(data[offset]) |
            (static_cast<std::int32_t>(data[offset + 1]) << 8) |
            (static_cast<std::int32_t>(data[offset + 2]) << 16);
        if ((value & 0x00800000) != 0)
            value |= static_cast<std::int32_t>(0xff000000);
        return static_cast<float>(value / 8388608.0);
    }
    if (format == 1 && bits == 32) {
        const auto value = static_cast<std::int32_t>(read_u32(data, offset));
        return static_cast<float>(value / 2147483648.0);
    }
    if (format == 3 && bits == 32) {
        const std::uint32_t bits_value = read_u32(data, offset);
        float value = 0.0f;
        static_assert(sizeof(value) == sizeof(bits_value), "unexpected float size");
        std::memcpy(&value, &bits_value, sizeof(value));
        return std::isfinite(value) ? value : 0.0f;
    }
    if (format == 3 && bits == 64) {
        const std::uint64_t bits_value = read_u64(data, offset);
        double value = 0.0;
        static_assert(sizeof(value) == sizeof(bits_value), "unexpected double size");
        std::memcpy(&value, &bits_value, sizeof(value));
        return std::isfinite(value) ? static_cast<float>(value) : 0.0f;
    }
    return 0.0f;
}

}

std::shared_ptr<const Sample> load_wav_sample(const std::filesystem::path& path,
                                               std::string& error) {
    error.clear();
    std::error_code ecosystem;
    const auto file_size = std::filesystem::file_size(path, ecosystem);
    if (ecosystem) {
        error = "WAV-Datei wurde nicht gefunden oder ist nicht lesbar: " + path.u8string();
        return nullptr;
    }
    if (file_size < 12) {
        error = "WAV-Datei ist zu klein oder beschädigt: " + path.u8string();
        return nullptr;
    }
    if (file_size > max_wav_bytes) {
        error = "WAV-Datei überschreitet das Limit von 512 MiB: " + path.u8string();
        return nullptr;
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "WAV-Datei konnte nicht geöffnet werden: " + path.u8string();
        return nullptr;
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(file_size));
    input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!input || static_cast<std::size_t>(input.gcount()) != data.size()) {
        error = "WAV-Datei konnte nicht vollständig gelesen werden: " + path.u8string();
        return nullptr;
    }
    if (!has_tag(data, 0, "RIFF") || !has_tag(data, 8, "WAVE")) {
        error = "Keine RIFF/WAVE-Datei: " + path.u8string();
        return nullptr;
    }

    std::size_t fmt_offset = 0;
    std::size_t fmt_size = 0;
    std::size_t data_offset = 0;
    std::size_t data_size = 0;
    std::size_t smpl_offset = 0;
    std::size_t smpl_size = 0;
    std::size_t cursor = 12;
    while (cursor + 8 <= data.size()) {
        const std::uint32_t chunk_size = read_u32(data, cursor + 4);
        const std::size_t chunk_offset = cursor + 8;
        if (chunk_size > data.size() - chunk_offset) {
            error = "Ungültige WAV-Chunk-Größe: " + path.u8string();
            return nullptr;
        }
        if (has_tag(data, cursor, "fmt ")) {
            fmt_offset = chunk_offset;
            fmt_size = chunk_size;
        } else if (has_tag(data, cursor, "data") && data_offset == 0) {
            data_offset = chunk_offset;
            data_size = chunk_size;
        } else if (has_tag(data, cursor, "smpl") && smpl_offset == 0) {
            smpl_offset = chunk_offset;
            smpl_size = chunk_size;
        }
        const std::size_t advance = static_cast<std::size_t>(chunk_size) + (chunk_size & 1u);
        if (advance > data.size() - chunk_offset)
            break;
        cursor = chunk_offset + advance;
    }

    if (fmt_offset == 0 || fmt_size < 16 || data_offset == 0) {
        error = "WAV-Datei ohne vollständiges fmt-/data-Chunk: " + path.u8string();
        return nullptr;
    }

    std::uint16_t format = read_u16(data, fmt_offset);
    const std::uint16_t channels = read_u16(data, fmt_offset + 2);
    const std::uint32_t sample_rate = read_u32(data, fmt_offset + 4);
    const std::uint16_t block_align = read_u16(data, fmt_offset + 12);
    const std::uint16_t bits = read_u16(data, fmt_offset + 14);
    if (format == 0xfffe) {
        if (fmt_size < 40) {
            error = "Unvollständiges extensibles WAV-Format: " + path.u8string();
            return nullptr;
        }
        format = read_u16(data, fmt_offset + 24);
    }
    const bool valid_format = (format == 1 && (bits == 16 || bits == 24 || bits == 32)) ||
        (format == 3 && (bits == 32 || bits == 64));
    if (!valid_format || (channels != 1 && channels != 2) || sample_rate == 0 ||
        sample_rate > 384000) {
        error = "Nur PCM 16/24/32 Bit und Float 32/64 Bit, mono/stereo werden unterstützt: " +
            path.u8string();
        return nullptr;
    }
    const std::size_t bytes_per_sample = bits / 8;
    const std::size_t expected_align = static_cast<std::size_t>(channels) * bytes_per_sample;
    if (block_align != expected_align || block_align == 0 || data_size % block_align != 0) {
        error = "Ungültiges WAV-Block-Align: " + path.u8string();
        return nullptr;
    }

    const std::size_t frames = data_size / block_align;
    if (frames == 0) {
        error = "WAV-Datei enthält keine Samples: " + path.u8string();
        return nullptr;
    }

    auto sample = std::make_shared<Sample>();
    sample->path = path.u8string();
    sample->sample_rate = sample_rate;
    sample->channels = channels;
    if (smpl_offset != 0 && smpl_size >= 60 && read_u32(data, smpl_offset + 28) > 0 &&
        read_u32(data, smpl_offset + 40) == 0) {
        const std::uint64_t loop_start = read_u32(data, smpl_offset + 44);
        const std::uint64_t loop_end = static_cast<std::uint64_t>(
            read_u32(data, smpl_offset + 48)) + 1;
        if (loop_start < frames) {
            const std::size_t valid_start = static_cast<std::size_t>(loop_start);
            const std::size_t valid_end = static_cast<std::size_t>(
                std::min<std::uint64_t>(loop_end, frames));
            if (valid_end > valid_start) {
                sample->has_embedded_loop = true;
                sample->embedded_loop_start = valid_start;
                sample->embedded_loop_end_exclusive = valid_end;
            }
        }
    }
    sample->left.resize(frames);
    if (channels == 2)
        sample->right.resize(frames);

    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const std::size_t offset = data_offset + frame * block_align +
                channel * bytes_per_sample;
            const float value = read_sample(data, offset, format, bits);
            if (channel == 0)
                sample->left[frame] = value;
            else
                sample->right[frame] = value;
        }
    }
    return sample;
}

}
