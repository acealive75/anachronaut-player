#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace anachronaut {

struct Sample {
    std::string path;
    std::uint32_t sample_rate = 48000;
    std::uint32_t channels = 1;
    std::vector<float> left;
    std::vector<float> right;
    bool has_embedded_loop = false;
    std::size_t embedded_loop_start = 0;
    std::size_t embedded_loop_end_exclusive = 0;

    [[nodiscard]] std::size_t frames() const noexcept {
        return left.size();
    }

    [[nodiscard]] float channel_sample(std::size_t channel, std::size_t index) const noexcept {
        if (index >= left.size())
            return 0.0f;
        if (channel == 0 || right.empty() || index >= right.size())
            return left[index];
        return right[index];
    }
};

std::shared_ptr<const Sample> load_wav_sample(const std::filesystem::path& path,
                                               std::string& error);

}
