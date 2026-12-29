#pragma once

#include <cstdint>
#include <string_view>

/// The envelope of the ADSR module and of FMX's operators; see docs/adsr.md.
namespace tracker::modules {

inline constexpr std::int32_t envelope_one = 32768; ///< The highest level, and the end of a curve.

inline constexpr std::string_view envelope_curve_names =
    "linear/square/fourth power/mirrored square/mirrored fourth power/cosine/at once/"
    "almost at once/2 steps/4 steps/8 steps/16 steps";
inline constexpr std::int32_t envelope_curves = 12;

/// The height of a curve at x. Both go from 0 to envelope_one.
[[nodiscard]] std::int32_t envelope_curve(std::int32_t type, std::int32_t x) noexcept;

struct EnvelopeSettings {
    enum Sustain : std::uint8_t { no_sustain, hold, repeat };
    enum Restart : std::uint8_t { hard, soft, softer };

    std::uint32_t attack_step = 0; ///< What each frame adds to a phase. See envelope_phase_step().
    std::uint32_t decay_step = 0;
    std::uint32_t release_step = 0;
    std::int32_t sustain_level = 0; ///< 0 to envelope_one, as all levels.
    std::int32_t attack_curve = 0;
    std::int32_t decay_curve = 0;
    std::int32_t release_curve = 0;
    std::int32_t sustain = hold;
};

[[nodiscard]] std::uint32_t envelope_phase_step(std::uint32_t sample_rate,
                                                std::int32_t milliseconds) noexcept;

class Envelope {
public:
    [[nodiscard]] bool active() const noexcept { return stage_ != Stage::idle; }
    [[nodiscard]] float level() const noexcept { return level_; }

    void start(const EnvelopeSettings& settings, EnvelopeSettings::Restart restart) noexcept;
    void begin_release() noexcept;
    /// Ends it at once.
    void clear() noexcept { *this = {}; }

    /// The next value. `stopped` keeps one that repeats from doing so again. Sets `repeated` if it
    /// begins again.
    [[nodiscard]] float next(const EnvelopeSettings& settings, bool stopped,
                             bool& repeated) noexcept;

private:
    enum class Stage : std::uint8_t { idle, attack, decay, sustain };

    void rewind(const EnvelopeSettings& settings) noexcept;

    Stage stage_ = Stage::idle;
    std::uint32_t phase_ = 0; ///< Within the attack or decay.
    /// The release lowers what the other stages give, and can begin during any of them.
    bool releasing_ = false;
    std::uint32_t release_phase_ = 0;
    std::int64_t rest_ = 0; ///< What is left of the envelope before a soft restart, as a phase.
    float level_ = 0.0F;    ///< The last value.
};

/// The share of the way that a SmoothVolume goes in each frame.
[[nodiscard]] float smoothing_share(std::uint32_t sample_rate) noexcept;

/// A volume that moves to its setting through two low-pass filters, one after the other.
class SmoothVolume {
public:
    void set(std::int32_t volume) noexcept;
    /// Advances by one frame towards the setting.
    float next(std::int32_t volume, float share) noexcept;

private:
    float first_ = 0.0F;
    float second_ = 0.0F;
};

} // namespace tracker::modules
