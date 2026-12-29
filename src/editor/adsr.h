#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

/// The envelopes that modules set with controllers, as pictures: that of an ADSR, and those of an
/// FMX's operators.
namespace tracker::editor {

/// In the order of the modules' controllers.
enum class AdsrSetting : std::uint8_t {
    attack, ///< Times are in milliseconds.
    decay,
    sustain_level,
    release,
    attack_curve,
    decay_curve,
    release_curve,
    sustain,
};
inline constexpr std::size_t adsr_settings = 8;

struct AdsrEnvelope {
    std::array<std::int32_t, adsr_settings> values{};

    [[nodiscard]] std::int32_t operator[](AdsrSetting setting) const {
        return values[static_cast<std::size_t>(setting)];
    }
    std::int32_t& operator[](AdsrSetting setting) {
        return values[static_cast<std::size_t>(setting)];
    }
    bool operator==(const AdsrEnvelope&) const = default;
};

/// How many a type of module has.
[[nodiscard]] std::size_t adsr_count(std::string_view module_type);
/// The place of a setting among the module's controllers. The envelope must exist.
[[nodiscard]] std::size_t adsr_controller(std::string_view module_type, std::size_t envelope,
                                          std::size_t setting);
/// The envelope of the operator to which a controller belongs. Nothing if there is only one
/// envelope, or if the controller is for all operators.
[[nodiscard]] std::optional<std::size_t> adsr_of_controller(std::string_view module_type,
                                                            std::size_t controller);

/// When its stages end, in milliseconds.
struct AdsrTimes {
    float attack_end = 0.0F;
    float decay_end = 0.0F;
    float hold_end = 0.0F; ///< Where the picture lets the note go.
    float release_end = 0.0F;
};
/// How long the picture holds a note, in proportion to the rest. 0 if the envelope doesn't wait.
[[nodiscard]] float adsr_hold(const AdsrEnvelope& envelope);
[[nodiscard]] AdsrTimes adsr_times(const AdsrEnvelope& envelope, float hold);

struct AdsrPoint {
    float time = 0.0F;
    float level = 0.0F; ///< From 0 to 1.
};
/// The points of a line that shows it.
[[nodiscard]] std::vector<AdsrPoint> adsr_line(const AdsrEnvelope& envelope, float hold);

/// The points that can be moved: the ends of attack, decay and release.
enum class AdsrHandle : std::uint8_t { attack, decay, release };
inline constexpr std::array adsr_handles{AdsrHandle::attack, AdsrHandle::decay,
                                         AdsrHandle::release};
[[nodiscard]] AdsrPoint place_of_handle(const AdsrEnvelope& envelope, float hold,
                                        AdsrHandle handle);
/// Moves one as far as the settings allow. Only the end of the decay has a level to change.
void move_handle(AdsrEnvelope& envelope, float hold, AdsrHandle handle, AdsrPoint to);

} // namespace tracker::editor
