#include "editor/adsr.h"

#include "modules/adsr.h"
#include "modules/envelope.h"
#include "modules/fmx.h"

#include <algorithm>
#include <cmath>

namespace tracker::editor {

namespace {

using modules::Adsr;
using modules::Fmx;

constexpr float full = static_cast<float>(modules::envelope_one);

// adsr_controller() relies on this order.
static_assert(Adsr::sustain == Adsr::attack + adsr_settings - 1);
static_assert(Fmx::op_sustain == Fmx::op_attack + (adsr_settings - 1) * Fmx::operators);

bool is_adsr(std::string_view type) { return type == Adsr::static_descriptor.sunvox_type; }
bool is_fmx(std::string_view type) { return type == Fmx::static_descriptor.sunvox_type; }

std::int32_t to_time(float milliseconds) {
    const auto longest = static_cast<float>(Adsr::controller_info[Adsr::attack].max);
    return static_cast<std::int32_t>(std::lround(std::clamp(milliseconds, 0.0F, longest)));
}

} // namespace

std::size_t adsr_count(std::string_view module_type) {
    return is_adsr(module_type) ? 1 : is_fmx(module_type) ? Fmx::operators : 0;
}

std::size_t adsr_controller(std::string_view module_type, std::size_t envelope,
                            std::size_t setting) {
    return is_fmx(module_type) ? Fmx::op_attack + setting * Fmx::operators + envelope
                               : Adsr::attack + setting;
}

std::optional<std::size_t> adsr_of_controller(std::string_view module_type,
                                              std::size_t controller) {
    if (!is_fmx(module_type) || controller < Fmx::op_volume || controller >= Fmx::envelope_gain) {
        return std::nullopt;
    }
    return (controller - Fmx::op_volume) % Fmx::operators;
}

float adsr_hold(const AdsrEnvelope& envelope) {
    if (envelope[AdsrSetting::sustain] != modules::EnvelopeSettings::hold) {
        return 0.0F;
    }
    constexpr float shortest = 20.0F;
    const auto rest =
        static_cast<float>(envelope[AdsrSetting::attack] + envelope[AdsrSetting::decay] +
                           envelope[AdsrSetting::release]);
    return std::max(rest / 4, shortest);
}

AdsrTimes adsr_times(const AdsrEnvelope& envelope, float hold) {
    AdsrTimes times;
    times.attack_end = static_cast<float>(envelope[AdsrSetting::attack]);
    times.decay_end = times.attack_end + static_cast<float>(envelope[AdsrSetting::decay]);
    times.hold_end = times.decay_end + hold;
    times.release_end = times.hold_end + static_cast<float>(envelope[AdsrSetting::release]);
    return times;
}

std::vector<AdsrPoint> adsr_line(const AdsrEnvelope& envelope, float hold) {
    constexpr std::int32_t parts = 128; // Of each stage, so that 16 steps look like steps.
    const auto times = adsr_times(envelope, hold);
    const float sustained = static_cast<float>(envelope[AdsrSetting::sustain_level]) / full;
    std::vector<AdsrPoint> line;
    line.reserve(3 * (parts + 1));
    // Falling stages go through their curves backwards.
    const auto stage = [&](float from, float to, AdsrSetting curve, bool falls, float low,
                           float high) {
        for (std::int32_t i = 0; i <= parts; ++i) {
            const std::int32_t place = modules::envelope_one / parts * (falls ? parts - i : i);
            const float height =
                static_cast<float>(modules::envelope_curve(envelope[curve], place)) / full;
            const float part = static_cast<float>(i) / static_cast<float>(parts);
            line.push_back({from + (to - from) * part, low + (high - low) * height});
        }
    };
    stage(0.0F, times.attack_end, AdsrSetting::attack_curve, false, 0.0F, 1.0F);
    stage(times.attack_end, times.decay_end, AdsrSetting::decay_curve, true, sustained, 1.0F);
    stage(times.hold_end, times.release_end, AdsrSetting::release_curve, true, 0.0F, sustained);
    return line;
}

AdsrPoint place_of_handle(const AdsrEnvelope& envelope, float hold, AdsrHandle handle) {
    const auto times = adsr_times(envelope, hold);
    switch (handle) {
    case AdsrHandle::attack:
        return {times.attack_end, 1.0F};
    case AdsrHandle::decay:
        return {times.decay_end, static_cast<float>(envelope[AdsrSetting::sustain_level]) / full};
    case AdsrHandle::release:
        break;
    }
    return {times.release_end, 0.0F};
}

void move_handle(AdsrEnvelope& envelope, float hold, AdsrHandle handle, AdsrPoint to) {
    const auto times = adsr_times(envelope, hold);
    switch (handle) {
    case AdsrHandle::attack:
        envelope[AdsrSetting::attack] = to_time(to.time);
        break;
    case AdsrHandle::decay:
        envelope[AdsrSetting::decay] = to_time(to.time - times.attack_end);
        envelope[AdsrSetting::sustain_level] =
            static_cast<std::int32_t>(std::lround(std::clamp(to.level, 0.0F, 1.0F) * full));
        break;
    case AdsrHandle::release:
        envelope[AdsrSetting::release] = to_time(to.time - times.hold_end);
        break;
    }
}

} // namespace tracker::editor
