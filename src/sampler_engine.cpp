#include "sampler_engine.h"

#include <algorithm>
#include <cmath>

namespace anachronaut {
namespace {

constexpr double loop_crossfade_seconds = 0.010;
constexpr double half_pi = 1.57079632679489661923;

}

SamplerEngine::SamplerEngine() noexcept {
    round_robin_next_.fill(1);
    round_robin_lengths_.fill(0);
}

void SamplerEngine::set_instrument(const Instrument* instrument) noexcept {
    reset();
    instrument_ = instrument;
    round_robin_lengths_.fill(0);
    if (instrument_ == nullptr)
        return;
    for (const auto& region : instrument_->regions) {
        if (region.round_robin_group >= 0 &&
            region.round_robin_group < static_cast<int>(max_round_robin_groups)) {
            round_robin_lengths_[region.round_robin_group] = region.round_robin_length;
        }
    }
}

void SamplerEngine::set_sample_rate(double sample_rate) noexcept {
    sample_rate_ = std::isfinite(sample_rate) && sample_rate > 0.0
        ? std::clamp(sample_rate, 1.0, 384000.0) : 48000.0;
    for (auto& voice : voices_) {
        if (voice.active && voice.sample != nullptr) {
            voice.step = voice.pitch_ratio * static_cast<double>(voice.sample->sample_rate) /
                sample_rate_;
        }
    }
}

void SamplerEngine::set_envelope_offsets(double attack_seconds, double release_seconds) noexcept {
    attack_offset_ = std::clamp(std::isfinite(attack_seconds) ? attack_seconds : 0.0, 0.0, 120.0);
    release_offset_ = std::clamp(std::isfinite(release_seconds) ? release_seconds : 0.0, 0.0, 120.0);
    for (auto& voice : voices_) {
        if (voice.active)
            update_envelope_times(voice);
    }
}

void SamplerEngine::set_loop_override(LoopOverride loop_override) noexcept {
    switch (loop_override) {
        case LoopOverride::automatic:
        case LoopOverride::enabled:
        case LoopOverride::disabled:
            loop_override_ = loop_override;
            break;
    }
}

void SamplerEngine::set_panorama(double panorama) noexcept {
    panorama_ = std::clamp(std::isfinite(panorama) ? panorama : 0.0, -1.0, 1.0);
}

void SamplerEngine::reset() noexcept {
    for (auto& voice : voices_)
        voice = Voice{};
    sustain_pedals_.fill(false);
    sostenuto_pedals_.fill(false);
    round_robin_next_.fill(1);
    next_serial_ = 1;
}

void SamplerEngine::start_voice(const Region& region, int key, int velocity, int channel,
                                int note_id) noexcept {
    if (region.sample == nullptr || region.sample->frames() == 0)
        return;
    std::size_t index = max_voices;
    for (std::size_t i = 0; i < voices_.size(); ++i) {
        if (!voices_[i].active) {
            index = i;
            break;
        }
    }
    if (index == max_voices) {
        index = 0;
        for (std::size_t i = 1; i < voices_.size(); ++i) {
            if (voices_[i].serial < voices_[index].serial)
                index = i;
        }
    }

    Voice voice;
    voice.active = true;
    voice.region = &region;
    voice.sample = region.sample.get();
    voice.key = key;
    voice.channel = channel;
    voice.note_id = note_id;
    voice.pitch_ratio = std::pow(2.0,
        (static_cast<double>(key + region.transpose - region.key_center) +
         region.tune_cents / 100.0) / 12.0);
    voice.step = voice.pitch_ratio * static_cast<double>(voice.sample->sample_rate) / sample_rate_;
    voice.velocity_gain = std::clamp(static_cast<double>(velocity) / 127.0, 0.0, 1.0) *
        region.gain();
    voice.attack_seconds = std::max(0.0, region.attack_seconds + attack_offset_);
    voice.release_seconds = std::max(0.0, region.release_seconds + release_offset_);
    voice.envelope_stage = voice.attack_seconds > 0.0 ? EnvelopeStage::attack : EnvelopeStage::hold;
    voice.serial = next_serial_++;
    voices_[index] = voice;
}

void SamplerEngine::note_on(int key, int velocity, int channel, int note_id) noexcept {
    if (instrument_ == nullptr || key < 0 || key > 127)
        return;
    velocity = std::clamp(velocity, 0, 127);
    std::array<bool, max_round_robin_groups> touched{};
    for (const auto& region : instrument_->regions) {
        if (key < region.lo_key || key > region.hi_key || region.round_robin_group < 0 ||
            region.round_robin_group >= static_cast<int>(max_round_robin_groups))
            continue;
        touched[region.round_robin_group] = true;
    }
    for (const auto& region : instrument_->regions) {
        if (!region.matches(key, velocity))
            continue;
        if (region.round_robin_group < 0) {
            start_voice(region, key, velocity, channel, note_id);
        } else if (region.round_robin_group < static_cast<int>(max_round_robin_groups) &&
                   region.round_robin_position == round_robin_next_[region.round_robin_group]) {
            start_voice(region, key, velocity, channel, note_id);
        }
    }
    for (std::size_t group = 0; group < touched.size(); ++group) {
        if (!touched[group])
            continue;
        const int length = std::max(1, round_robin_lengths_[group]);
        int& next = round_robin_next_[group];
        next = next % length + 1;
    }
}

void SamplerEngine::release_voice(Voice& voice, bool force) noexcept {
    if (!voice.active || voice.region == nullptr)
        return;
    if (!force && voice.region->loop_mode == LoopMode::one_shot &&
        loop_override_ != LoopOverride::enabled)
        return;
    if (voice.envelope_stage != EnvelopeStage::release) {
        voice.release_start_gain = envelope_gain(voice);
        voice.envelope_stage = EnvelopeStage::release;
        voice.envelope_elapsed = 0.0;
    }
    if (voice.release_seconds <= 0.0 || voice.release_start_gain <= 0.0)
        voice.active = false;
}

void SamplerEngine::note_off(int key, int channel, int note_id) noexcept {
    for (auto& voice : voices_) {
        if (!voice.active || voice.key != key)
            continue;
        if (channel >= 0 && voice.channel != channel)
            continue;
        if (note_id >= 0 && voice.note_id >= 0 && voice.note_id != note_id)
            continue;
        voice.note_released = true;
        if (voice.channel >= 0 && voice.channel < static_cast<int>(sustain_pedals_.size()) &&
            sustain_pedals_[voice.channel])
            voice.sustain_held = true;
        if (!voice.sustain_held && !voice.sostenuto_held)
            release_voice(voice);
    }
}

void SamplerEngine::set_sustain_pedal(int channel, bool down) noexcept {
    if (channel < 0 || channel >= static_cast<int>(sustain_pedals_.size()) ||
        sustain_pedals_[channel] == down)
        return;
    sustain_pedals_[channel] = down;
    if (down)
        return;
    for (auto& voice : voices_) {
        if (!voice.active || voice.channel != channel || !voice.sustain_held)
            continue;
        voice.sustain_held = false;
        if (voice.note_released && !voice.sostenuto_held)
            release_voice(voice);
    }
}

void SamplerEngine::set_sostenuto_pedal(int channel, bool down) noexcept {
    if (channel < 0 || channel >= static_cast<int>(sostenuto_pedals_.size()) ||
        sostenuto_pedals_[channel] == down)
        return;
    sostenuto_pedals_[channel] = down;
    for (auto& voice : voices_) {
        if (!voice.active || voice.channel != channel)
            continue;
        if (down) {
            if (!voice.note_released && voice.envelope_stage != EnvelopeStage::release)
                voice.sostenuto_held = true;
        } else if (voice.sostenuto_held) {
            voice.sostenuto_held = false;
            if (voice.note_released && !voice.sustain_held)
                release_voice(voice);
        }
    }
}

void SamplerEngine::all_notes_off() noexcept {
    for (auto& voice : voices_) {
        voice.note_released = true;
        voice.sustain_held = false;
        voice.sostenuto_held = false;
        release_voice(voice, true);
    }
}

bool SamplerEngine::key_held(int key) const noexcept {
    if (key < 0 || key > 127)
        return false;
    for (const auto& voice : voices_) {
        if (voice.active && voice.key == key &&
            voice.envelope_stage != EnvelopeStage::release &&
            (!voice.note_released || voice.sustain_held || voice.sostenuto_held))
            return true;
    }
    return false;
}

double SamplerEngine::envelope_gain(const Voice& voice) const noexcept {
    switch (voice.envelope_stage) {
        case EnvelopeStage::attack:
            return voice.attack_seconds <= 0.0 ? 1.0 :
                std::clamp(voice.envelope_elapsed / voice.attack_seconds, 0.0, 1.0);
        case EnvelopeStage::hold:
            return 1.0;
        case EnvelopeStage::release:
            if (voice.release_seconds <= 0.0)
                return 0.0;
            return voice.release_start_gain *
                std::clamp(1.0 - voice.envelope_elapsed / voice.release_seconds, 0.0, 1.0);
    }
    return 0.0;
}

void SamplerEngine::update_envelope_times(Voice& voice) noexcept {
    if (voice.region == nullptr)
        return;
    const double gain = envelope_gain(voice);
    const double new_attack = std::max(0.0, voice.region->attack_seconds + attack_offset_);
    const double new_release = std::max(0.0, voice.region->release_seconds + release_offset_);
    if (voice.envelope_stage == EnvelopeStage::attack) {
        voice.attack_seconds = new_attack;
        if (new_attack <= 0.0) {
            voice.envelope_stage = EnvelopeStage::hold;
            voice.envelope_elapsed = 0.0;
        } else {
            voice.envelope_elapsed = std::clamp(gain * new_attack, 0.0, new_attack);
        }
    } else if (voice.envelope_stage == EnvelopeStage::release) {
        voice.release_seconds = new_release;
        if (new_release <= 0.0 || voice.release_start_gain <= 0.0) {
            voice.active = false;
        } else {
            const double remaining = std::clamp(gain / voice.release_start_gain, 0.0, 1.0);
            voice.envelope_elapsed = (1.0 - remaining) * new_release;
        }
    }
    voice.attack_seconds = new_attack;
    voice.release_seconds = new_release;
}

void SamplerEngine::advance_envelope(Voice& voice, double seconds) noexcept {
    if (voice.envelope_stage == EnvelopeStage::attack) {
        voice.envelope_elapsed += seconds;
        if (voice.envelope_elapsed >= voice.attack_seconds) {
            voice.envelope_stage = EnvelopeStage::hold;
            voice.envelope_elapsed = 0.0;
        }
    } else if (voice.envelope_stage == EnvelopeStage::release) {
        voice.envelope_elapsed += seconds;
        if (voice.envelope_elapsed >= voice.release_seconds || envelope_gain(voice) <= 0.0)
            voice.active = false;
    }
}

bool SamplerEngine::is_looping(const Voice& voice) const noexcept {
    if (voice.region == nullptr)
        return false;
    if (loop_override_ == LoopOverride::enabled)
        return true;
    if (loop_override_ == LoopOverride::disabled)
        return false;
    if (voice.region->loop_mode == LoopMode::loop_continuous)
        return true;
    return voice.region->loop_mode == LoopMode::loop_sustain &&
        voice.envelope_stage != EnvelopeStage::release;
}

void SamplerEngine::loop_boundaries(const Voice& voice, std::size_t frames,
                                    std::size_t& loop_start, std::size_t& loop_end) const noexcept {
    loop_start = 0;
    loop_end = frames;
    if (loop_override_ == LoopOverride::enabled) {
        const std::size_t configured_start = voice.region->loop_start;
        const std::size_t configured_end = voice.region->loop_end;
        if (configured_start < frames &&
            (configured_end == 0 || configured_end > configured_start)) {
            loop_start = configured_start;
            loop_end = std::clamp(configured_end == 0 ? frames : configured_end,
                loop_start + 1, frames);
        }
        return;
    }
    loop_start = std::min(voice.region->loop_start, frames - 1);
    loop_end = std::clamp(voice.region->loop_end == 0 ? frames : voice.region->loop_end,
        loop_start + 1, frames);
}

double SamplerEngine::loop_crossfade_frames(const Voice& voice,
    std::size_t loop_start, std::size_t loop_end) const noexcept {
    if (loop_override_ != LoopOverride::enabled || loop_end <= loop_start)
        return 0.0;
    const double length = static_cast<double>(loop_end - loop_start);
    if (length < 4.0)
        return 0.0;
    const double desired = loop_crossfade_seconds * sample_rate_ * voice.step;
    if (!std::isfinite(desired) || desired < 1.0)
        return 0.0;
    return std::min(desired, length * 0.25);
}

void SamplerEngine::wrap_position(Voice& voice, std::size_t loop_start,
    std::size_t loop_end) const noexcept {
    const double length = static_cast<double>(loop_end - loop_start);
    const double crossfade = loop_crossfade_frames(voice, loop_start, loop_end);
    if (crossfade > 0.0) {
        const double cycle = length - crossfade;
        voice.position = static_cast<double>(loop_start) + crossfade +
            std::fmod(voice.position - static_cast<double>(loop_end), cycle);
        return;
    }
    voice.position = static_cast<double>(loop_start) +
        std::fmod(voice.position - static_cast<double>(loop_start), length);
}

float SamplerEngine::interpolated_sample(const Sample& sample, double position,
    std::size_t loop_start, std::size_t loop_end, bool looping, std::size_t channel) noexcept {
    const std::size_t frames = sample.frames();
    if (frames == 0 || !std::isfinite(position) || position < 0.0)
        return 0.0f;
    const std::size_t index = static_cast<std::size_t>(position);
    if (index >= frames)
        return 0.0f;
    const double fraction = position - std::floor(position);
    std::size_t next = index + 1;
    if (looping && next >= loop_end)
        next = loop_start;
    else if (next >= frames)
        next = index;
    const float current = sample.channel_sample(channel, index);
    return current + static_cast<float>(fraction) *
        (sample.channel_sample(channel, next) - current);
}

bool SamplerEngine::normalize_position(Voice& voice) noexcept {
    if (voice.sample == nullptr || voice.region == nullptr ||
        !std::isfinite(voice.position) || !std::isfinite(voice.step) || voice.step <= 0.0)
        return false;
    const std::size_t frames = voice.sample->frames();
    if (frames == 0)
        return false;
    std::size_t loop_start = 0;
    std::size_t loop_end = frames;
    loop_boundaries(voice, frames, loop_start, loop_end);
    const bool looping = is_looping(voice) && loop_end > loop_start;
    if (voice.position < 0.0)
        voice.position = 0.0;
    if (looping && voice.position >= static_cast<double>(loop_end))
        wrap_position(voice, loop_start, loop_end);
    if (voice.position >= static_cast<double>(frames)) {
        if (!looping)
            return false;
        wrap_position(voice, loop_start, loop_end);
    }
    return true;
}

template <typename T>
void SamplerEngine::render_add(T* left, T* right, std::size_t frames) noexcept {
    if (frames == 0)
        return;
    const double seconds = 1.0 / sample_rate_;
    const double left_gain = std::min(1.0, 1.0 - panorama_);
    const double right_gain = std::min(1.0, 1.0 + panorama_);
    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (auto& voice : voices_) {
            if (!voice.active)
                continue;
            if (!normalize_position(voice)) {
                voice.active = false;
                continue;
            }
            const std::size_t frames_in_sample = voice.sample->frames();
            std::size_t loop_start = 0;
            std::size_t loop_end = frames_in_sample;
            loop_boundaries(voice, frames_in_sample, loop_start, loop_end);
            const std::size_t index = static_cast<std::size_t>(voice.position);
            if (index >= frames_in_sample) {
                voice.active = false;
                continue;
            }
            const bool looping = is_looping(voice);
            const double crossfade_frames = looping
                ? loop_crossfade_frames(voice, loop_start, loop_end) : 0.0;
            double crossfade_mix = 0.0;
            double crossfade_position = 0.0;
            if (crossfade_frames > 0.0) {
                const double crossfade_start = static_cast<double>(loop_end) - crossfade_frames;
                if (voice.position >= crossfade_start) {
                    const double offset = voice.position - crossfade_start;
                    crossfade_mix = std::clamp(offset / crossfade_frames, 0.0, 1.0);
                    crossfade_position = static_cast<double>(loop_start) + offset;
                }
            }
            float left_sample = interpolated_sample(*voice.sample, voice.position,
                loop_start, loop_end, looping, 0);
            float right_sample = interpolated_sample(*voice.sample, voice.position,
                loop_start, loop_end, looping, 1);
            if (crossfade_mix > 0.0) {
                const float fade_left = interpolated_sample(*voice.sample, crossfade_position,
                    loop_start, loop_end, looping, 0);
                const float fade_right = interpolated_sample(*voice.sample, crossfade_position,
                    loop_start, loop_end, looping, 1);
                const double angle = crossfade_mix * half_pi;
                const double main_gain = std::cos(angle);
                const double fade_gain = std::sin(angle);
                left_sample = static_cast<float>(left_sample * main_gain + fade_left * fade_gain);
                right_sample = static_cast<float>(right_sample * main_gain + fade_right * fade_gain);
            }
            const double gain = envelope_gain(voice) * voice.velocity_gain;
            if (left != nullptr && right != nullptr) {
                left[frame] += static_cast<T>(left_sample * left_gain * gain);
                right[frame] += static_cast<T>(right_sample * right_gain * gain);
            } else if (left != nullptr) {
                left[frame] += static_cast<T>((left_sample * left_gain +
                    right_sample * right_gain) * 0.5 * gain);
            } else if (right != nullptr) {
                right[frame] += static_cast<T>(right_sample * right_gain * gain);
            }
            voice.position += voice.step;
            advance_envelope(voice, seconds);
        }
    }
}

void SamplerEngine::render_add_float(float* left, float* right, std::size_t frames) noexcept {
    render_add(left, right, frames);
}

void SamplerEngine::render_add_double(double* left, double* right, std::size_t frames) noexcept {
    render_add(left, right, frames);
}

std::size_t SamplerEngine::active_voices() const noexcept {
    std::size_t count = 0;
    for (const auto& voice : voices_) {
        if (voice.active)
            ++count;
    }
    return count;
}

SamplerEngine::VoiceInfo SamplerEngine::voice_info(std::size_t index) const noexcept {
    if (index >= voices_.size())
        return {};
    const auto& voice = voices_[index];
    VoiceInfo info;
    info.active = voice.active;
    info.key = voice.key;
    info.channel = voice.channel;
    info.note_id = voice.note_id;
    info.sample = voice.sample;
    info.position = voice.position;
    info.gain = voice.active ? envelope_gain(voice) * voice.velocity_gain : 0.0;
    info.round_robin_group = voice.region != nullptr ? voice.region->round_robin_group : -1;
    return info;
}

}
