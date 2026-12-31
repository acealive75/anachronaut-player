#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace anachronaut {

enum class ParamId : std::uint32_t {
    attack_offset = 1,
    release_offset = 2
};

constexpr int param_index(ParamId id) noexcept {
    return id == ParamId::attack_offset ? 0 : id == ParamId::release_offset ? 1 : -1;
}

constexpr ParamId param_id_from_index(std::uint32_t index) noexcept {
    return index == 0 ? ParamId::attack_offset : ParamId::release_offset;
}

constexpr double param_min(ParamId) noexcept {
    return 0.0;
}

constexpr double param_max(ParamId id) noexcept {
    return id == ParamId::attack_offset ? 2000.0 : 5000.0;
}

constexpr double param_default(ParamId) noexcept {
    return 0.0;
}

constexpr const char* param_name(ParamId id) noexcept {
    return id == ParamId::attack_offset ? "Attack +" : "Release +";
}

constexpr const char* param_module() noexcept {
    return "Hüllkurve";
}

inline double coerce_param(ParamId id, double value) noexcept {
    if (!std::isfinite(value))
        return param_default(id);
    return std::clamp(value, param_min(id), param_max(id));
}

}
