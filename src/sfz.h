#pragma once

#include "sample.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace anachronaut {

enum class LoopMode {
    no_loop,
    one_shot,
    loop_continuous,
    loop_sustain
};

struct Region {
    std::shared_ptr<const Sample> sample;
    int lo_key = 0;
    int hi_key = 127;
    int lo_velocity = 0;
    int hi_velocity = 127;
    int key_center = 60;
    int transpose = 0;
    double tune_cents = 0.0;
    double volume_db = 0.0;
    double attack_seconds = 0.0;
    double release_seconds = 0.0;
    LoopMode loop_mode = LoopMode::no_loop;
    std::size_t loop_start = 0;
    std::size_t loop_end = 0;
    int round_robin_group = -1;
    int round_robin_position = 0;
    int round_robin_length = 0;

    [[nodiscard]] bool matches(int key, int velocity) const noexcept {
        return key >= lo_key && key <= hi_key && velocity >= lo_velocity && velocity <= hi_velocity;
    }

    [[nodiscard]] double gain() const noexcept;
};

struct Instrument {
    std::string source_path;
    std::string name;
    std::vector<Region> regions;
    std::vector<std::string> warnings;
    std::size_t round_robin_groups = 0;
};

struct LoadResult {
    std::shared_ptr<const Instrument> instrument;
    std::string error;

    [[nodiscard]] bool ok() const noexcept {
        return instrument != nullptr;
    }
};

LoadResult load_sfz(const std::filesystem::path& path);

}
