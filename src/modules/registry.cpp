#include "modules/registry.h"

#include "modules/adsr.h"
#include "modules/amplifier.h"
#include "modules/analog_generator.h"
#include "modules/compressor.h"
#include "modules/ctl2note.h"
#include "modules/dc_blocker.h"
#include "modules/delay.h"
#include "modules/distortion.h"
#include "modules/drum_synth.h"
#include "modules/echo.h"
#include "modules/eq.h"
#include "modules/feedback.h"
#include "modules/fft.h"
#include "modules/filter.h"
#include "modules/filter_pro.h"
#include "modules/flanger.h"
#include "modules/fm.h"
#include "modules/fmx.h"
#include "modules/generator.h"
#include "modules/glide.h"
#include "modules/input.h"
#include "modules/kicker.h"
#include "modules/lfo.h"
#include "modules/loop.h"
#include "modules/modulator.h"
#include "modules/multictl.h"
#include "modules/multisynth.h"
#include "modules/pitch2ctl.h"
#include "modules/pitch_detector.h"
#include "modules/pitch_shifter.h"
#include "modules/reverb.h"
#include "modules/sampler.h"
#include "modules/smooth.h"
#include "modules/sound2ctl.h"
#include "modules/spectravoice.h"
#include "modules/velocity2ctl.h"
#include "modules/vibrato.h"
#include "modules/vocal_filter.h"
#include "modules/vorbis_player.h"
#include "modules/waveshaper.h"

#include <array>

namespace tracker::modules {

namespace {

template <typename... Types> struct Registry {
    static constexpr std::array<std::string_view, sizeof...(Types)> names{
        Types::static_descriptor.sunvox_type...};

    static std::unique_ptr<Module> create(std::string_view type) {
        std::unique_ptr<Module> result;
        static_cast<void>(((type == Types::static_descriptor.sunvox_type &&
                            (result = std::make_unique<Types>(), true)) ||
                           ...));
        return result;
    }
};

using BuiltIn =
    Registry<Adsr, Amplifier, AnalogGenerator, Compressor, Ctl2Note, DcBlocker, Delay, Distortion,
             DrumSynth, Echo, Eq, Feedback, Fft, Filter, FilterPro, Flanger, Fm, Fmx, Generator,
             Glide, Input, Kicker, Lfo, Loop, Modulator, MultiCtl, MultiSynth, PitchDetector,
             PitchShifter, Pitch2Ctl, Reverb, Sampler, Smooth, Sound2Ctl, SpectraVoice,
             Velocity2Ctl, Vibrato, VocalFilter, VorbisPlayer, WaveShaper>;

} // namespace

std::unique_ptr<Module> create_from_sunvox_type(std::string_view type) {
    return BuiltIn::create(type);
}

std::span<const std::string_view> sunvox_types() noexcept { return BuiltIn::names; }

std::int32_t stored_value(const core::Module& module, const ControllerInfo& info) {
    if (info.option.count != 0) {
        for (auto data = module.data.rbegin(); data != module.data.rend(); ++data) {
            if (data->index == info.option.block) {
                return read_option(data->bytes, info.option).value_or(info.initial);
            }
        }
        return info.initial;
    }
    const std::size_t number = info.sunvox_number;
    return number != 0 && number <= module.controllers.size() ? module.controllers[number - 1]
                                                              : info.initial;
}

} // namespace tracker::modules
