#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace anachronaut {

enum class ParamId : std::uint32_t {
    attack_offset = 1,
    release_offset = 2,
    loop_mode = 3,
    panorama = 4,
    volume_db = 5,
    latch_enabled = 6,
    velocity_enabled = 7
};

constexpr std::uint32_t param_count = 7;

constexpr int param_index(ParamId id) noexcept {
    switch (id) {
        case ParamId::attack_offset: return 0;
        case ParamId::release_offset: return 1;
        case ParamId::loop_mode: return 2;
        case ParamId::panorama: return 3;
        case ParamId::volume_db: return 4;
        case ParamId::latch_enabled: return 5;
        case ParamId::velocity_enabled: return 6;
    }
    return -1;
}

constexpr ParamId param_id_from_index(std::uint32_t index) noexcept {
    switch (index) {
        case 0: return ParamId::attack_offset;
        case 1: return ParamId::release_offset;
        case 2: return ParamId::loop_mode;
        case 3: return ParamId::panorama;
        case 4: return ParamId::volume_db;
        case 5: return ParamId::latch_enabled;
        case 6: return ParamId::velocity_enabled;
        default: return ParamId::attack_offset;
    }
}

constexpr double param_min(ParamId id) noexcept {
    if (id == ParamId::panorama)
        return -100.0;
    return id == ParamId::volume_db ? -60.0 : 0.0;
}

constexpr double param_max(ParamId id) noexcept {
    switch (id) {
        case ParamId::attack_offset: return 2000.0;
        case ParamId::release_offset: return 5000.0;
        case ParamId::loop_mode: return 2.0;
        case ParamId::panorama: return 100.0;
        case ParamId::volume_db: return 12.0;
        case ParamId::latch_enabled:
        case ParamId::velocity_enabled: return 1.0;
    }
    return 0.0;
}

constexpr double param_default(ParamId id) noexcept {
    return id == ParamId::velocity_enabled ? 1.0 : 0.0;
}

constexpr bool is_toggle_param(ParamId id) noexcept {
    return id == ParamId::latch_enabled || id == ParamId::velocity_enabled;
}

constexpr double param_wheel_step(ParamId id) noexcept {
    if (id == ParamId::volume_db)
        return 0.5;
    if (id == ParamId::panorama)
        return 5.0;
    return 10.0;
}

constexpr const char* param_name(ParamId id) noexcept {
    switch (id) {
        case ParamId::attack_offset: return "Attack +";
        case ParamId::release_offset: return "Release +";
        case ParamId::loop_mode: return "Loop-Modus";
        case ParamId::panorama: return "Panorama";
        case ParamId::volume_db: return "Volume";
        case ParamId::latch_enabled: return "Latch";
        case ParamId::velocity_enabled: return "Velocity";
    }
    return "";
}

constexpr const char* param_module(ParamId id) noexcept {
    switch (id) {
        case ParamId::attack_offset:
        case ParamId::release_offset:
            return "Hüllkurve";
        case ParamId::loop_mode:
            return "Samples";
        case ParamId::panorama:
        case ParamId::volume_db:
            return "Ausgang";
        case ParamId::latch_enabled:
        case ParamId::velocity_enabled:
            return "Spielweise";
    }
    return "";
}

inline double coerce_param(ParamId id, double value) noexcept {
    if (!std::isfinite(value))
        return param_default(id);
    value = std::clamp(value, param_min(id), param_max(id));
    return id == ParamId::loop_mode || is_toggle_param(id) ? std::round(value) : value;
}

}
