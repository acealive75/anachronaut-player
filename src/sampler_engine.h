#pragma once

#include "sfz.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace anachronaut {

enum class LoopOverride : std::uint8_t {
    automatic = 0,
    enabled = 1,
    disabled = 2
};

class SamplerEngine {
public:
    static constexpr std::size_t max_voices = 64;
    static constexpr std::size_t max_round_robin_groups = 64;

    struct VoiceInfo {
        bool active = false;
        int key = 0;
        int channel = 0;
        int note_id = -1;
        const Sample* sample = nullptr;
        double position = 0.0;
        double gain = 0.0;
        int round_robin_group = -1;
    };

    SamplerEngine() noexcept;

    void set_instrument(const Instrument* instrument) noexcept;
    void set_sample_rate(double sample_rate) noexcept;
    void set_envelope_offsets(double attack_seconds, double release_seconds) noexcept;
    void set_loop_override(LoopOverride loop_override) noexcept;
    void set_panorama(double panorama) noexcept;
    void reset() noexcept;
    void note_on(int key, int velocity, int channel, int note_id) noexcept;
    void note_off(int key, int channel, int note_id) noexcept;
    void set_sustain_pedal(int channel, bool down) noexcept;
    void set_sostenuto_pedal(int channel, bool down) noexcept;
    void all_notes_off() noexcept;
    void render_add_float(float* left, float* right, std::size_t frames) noexcept;
    void render_add_double(double* left, double* right, std::size_t frames) noexcept;

    [[nodiscard]] std::size_t active_voices() const noexcept;
    [[nodiscard]] VoiceInfo voice_info(std::size_t index) const noexcept;
    [[nodiscard]] bool key_held(int key) const noexcept;

private:
    enum class EnvelopeStage {
        attack,
        hold,
        release
    };

    struct Voice {
        bool active = false;
        const Region* region = nullptr;
        const Sample* sample = nullptr;
        int key = 0;
        int channel = 0;
        int note_id = -1;
        bool note_released = false;
        bool sustain_held = false;
        bool sostenuto_held = false;
        double position = 0.0;
        double pitch_ratio = 1.0;
        double step = 1.0;
        double velocity_gain = 0.0;
        double attack_seconds = 0.0;
        double release_seconds = 0.0;
        double envelope_elapsed = 0.0;
        double release_start_gain = 0.0;
        EnvelopeStage envelope_stage = EnvelopeStage::attack;
        std::uint64_t serial = 0;
    };

    void start_voice(const Region& region, int key, int velocity, int channel, int note_id) noexcept;
    void release_voice(Voice& voice, bool force = false) noexcept;
    void update_envelope_times(Voice& voice) noexcept;
    [[nodiscard]] double envelope_gain(const Voice& voice) const noexcept;
    void advance_envelope(Voice& voice, double seconds) noexcept;
    [[nodiscard]] bool normalize_position(Voice& voice) noexcept;
    [[nodiscard]] bool is_looping(const Voice& voice) const noexcept;
    void loop_boundaries(const Voice& voice, std::size_t frames,
                         std::size_t& loop_start, std::size_t& loop_end) const noexcept;
    [[nodiscard]] double loop_crossfade_frames(const Voice& voice,
        std::size_t loop_start, std::size_t loop_end) const noexcept;
    void wrap_position(Voice& voice, std::size_t loop_start, std::size_t loop_end) const noexcept;
    [[nodiscard]] static float interpolated_sample(const Sample& sample, double position,
        std::size_t loop_start, std::size_t loop_end, bool looping, std::size_t channel) noexcept;

    template <typename T>
    void render_add(T* left, T* right, std::size_t frames) noexcept;

    std::array<Voice, max_voices> voices_{};
    std::array<bool, 16> sustain_pedals_{};
    std::array<bool, 16> sostenuto_pedals_{};
    std::array<int, max_round_robin_groups> round_robin_next_{};
    std::array<int, max_round_robin_groups> round_robin_lengths_{};
    const Instrument* instrument_ = nullptr;
    double sample_rate_ = 48000.0;
    double attack_offset_ = 0.0;
    double release_offset_ = 0.0;
    LoopOverride loop_override_ = LoopOverride::automatic;
    double panorama_ = 0.0;
    std::uint64_t next_serial_ = 1;
};

}
