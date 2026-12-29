#include "core/edit.h"
#include "editor/adsr.h"
#include "editor/analyser.h"
#include "editor/autosave.h"
#include "editor/control_targets.h"
#include "editor/curves.h"
#include "editor/document.h"
#include "editor/export.h"
#include "editor/frame_view.h"
#include "editor/instrument.h"
#include "editor/metamodule.h"
#include "editor/midi_settings.h"
#include "editor/module_tools.h"
#include "editor/module_types.h"
#include "editor/notes.h"
#include "editor/song_stack.h"
#include "editor/vorbis_file.h"
#include "engine/engine.h"
#include "engine/module_factory.h"
#include "formats/file_io.h"
#include "formats/project_check.h"
#include "formats/project_file.h"
#include "formats/wav_reader.h"
#include "modules/envelope.h"
#include "modules/fmx.h"
#include "tests/instrument_data.h"
#include "tests/song_writer.h"
#include "tests/temporary_folder.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <limits>
#include <memory>
#include <numbers>
#include <ostream> // doctest prints strings with it.
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace tracker;
using namespace std::chrono_literals;
using editor::Field;
using editor::SampleEdit;

namespace {

core::Module sampler(const tests::InstrumentData& instrument) {
    auto module = tests::make_synth("Sampler");
    module.data = tests::instrument_data(instrument);
    return module;
}

editor::Sample ramp(std::size_t frames, std::uint32_t channels = 1) {
    editor::Sample sample;
    sample.channels = channels;
    sample.format = editor::SampleFormat::float32;
    for (std::size_t i = 0; i < frames * channels; ++i) {
        sample.values.push_back(static_cast<float>(i));
    }
    return sample;
}

/// The song's sound with one note of a module.
std::vector<float> play(core::Module module, int note, std::uint32_t rate = 44100) {
    core::Project song;
    song.modules = {tests::make_output({1}), std::move(module)};
    song.global_volume = 256;
    auto pattern = core::make_pattern(1, 32);
    *core::cell(pattern, 0, 0) = tests::note(note, 1);
    core::add_pattern(song, pattern, 0, 0);
    engine::Engine engine(std::make_shared<const core::Project>(song), {.sample_rate = rate});
    CHECK(engine.issues() == std::vector<std::string>{});
    std::vector<float> left(rate / 2);
    std::vector<float> right(rate / 2);
    engine.start();
    engine.render(left, right);
    return left;
}

float peak(const std::vector<float>& sound) {
    float result = 0.0F;
    for (const float value : sound) {
        result = std::max(result, std::fabs(value));
    }
    return result;
}

/// Upward crossings of zero.
int crossings(const std::vector<float>& sound, std::size_t frames) {
    int count = 0;
    for (std::size_t i = 1; i < frames; ++i) {
        count += sound[i - 1] < 0.0F && sound[i] >= 0.0F ? 1 : 0;
    }
    return count;
}

void wait(const editor::Export& job) {
    while (!job.finished()) {
        std::this_thread::sleep_for(1ms);
    }
}

} // namespace

TEST_CASE("pattern fields are shown and typed in hexadecimal") {
    CHECK(editor::note_name(0) == "---");
    CHECK(editor::note_name(1) == "C-0");
    CHECK(editor::note_name(61) == "C-5");
    CHECK(editor::note_name(120) == "B-9");
    CHECK(editor::note_name(128) == "===");
    CHECK(editor::note_name(133) == "SP");
    CHECK(editor::note_name(134) == "<<");
    CHECK(editor::note_name(140) == "XX");
    CHECK(editor::field_text({.note = 133}, Field::value, false) == "0000");
    core::NoteEvent event;
    const auto type = [&](Field field, std::initializer_list<std::uint32_t> digits,
                          bool wide = false) {
        for (const auto digit : digits) {
            editor::type_digit(event, field, digit, wide);
        }
        return editor::field_text(event, field, wide);
    };
    CHECK(editor::field_text(event, Field::velocity, false) == "--");
    CHECK(type(Field::velocity, {4, 0}) == "40");
    CHECK(event.velocity == 0x41); // Stored plus one.
    CHECK(type(Field::velocity, {15, 15}) == "80");
    CHECK(type(Field::module, {0, 0}) == "00");
    CHECK(type(Field::module, {1, 2, 3}) == "23");
    CHECK(type(Field::module, {1, 2, 3, 4}, true) == "1234");
    CHECK(type(Field::module, {15, 15, 15, 15}, true) == "FFFE");
    CHECK(editor::field_text(event, Field::value, false) == "----");
    CHECK(type(Field::controller, {1}) == "01");
    CHECK(editor::field_text(event, Field::value, false) == "0000");
    CHECK(type(Field::effect, {0, 10}) == "0A");
    CHECK(type(Field::value, {1, 2, 3, 4, 5}) == "2345");
    for (std::size_t i = 0; i < editor::field_count; ++i) {
        editor::clear_field(event, static_cast<Field>(i));
    }
    CHECK(event == core::NoteEvent{});
}

TEST_CASE("every module type can be added, and synths can be heard") {
    CHECK(editor::module_types().size() == engine::module_types().size());
    // Files must not report them as missing.
    for (const auto type : engine::module_types()) {
        CAPTURE(std::string(type));
        CHECK(formats::is_planned_module(type));
    }
    for (const auto& type : editor::module_types()) {
        CAPTURE(type.descriptor->name);
        const auto module = editor::make_module(type);
        for (const auto& info : type.controllers) {
            CHECK(editor::controller_value(module, info) == info.initial);
        }
        // A Sampler, a Vorbis player and an Input have nothing to play yet.
        if (type.descriptor->category == modules::Category::synth &&
            module.type != editor::input_type && module.type != editor::sampler_type &&
            module.type != editor::vorbis_player_type) {
            CHECK(peak(play(module, 61)) > 0.01F);
        }
    }
    const auto* generator = editor::find_module_type("Generator");
    REQUIRE(generator != nullptr);
    core::Module bare;
    editor::set_controller(bare, *generator, generator->controllers[2], 1000);
    CHECK(bare.controllers.size() == 3);
    CHECK(bare.controllers[0] == generator->controllers[0].initial);
    CHECK(bare.controllers[2] == generator->controllers[2].max);
    CHECK(editor::find_module_type("") == nullptr);
}

TEST_CASE("the song and the controllers of a MetaModule can be edited") {
    const auto* const plain = editor::find_module_type("MetaModule");
    REQUIRE(plain != nullptr);
    auto module = editor::make_module(*plain);
    CHECK(peak(play(module, 61)) > 0.01F);
    auto song = editor::read_song_inside(module);
    REQUIRE(song);
    REQUIRE(song->has_module(1));
    CHECK(editor::read_user_controllers(module).empty());

    std::vector<editor::UserController> users{{"Volume", 1, 1}, {"", 1, 3}};
    CHECK(editor::write_user_controllers(module, users));
    CHECK(editor::read_user_controllers(module) == users);
    auto type = editor::module_type_of(module);
    REQUIRE(type);
    CHECK(type->controllers[5].name == "Volume");
    CHECK(type->controllers[6].name == "Panning");
    CHECK(module.controllers.size() == 7);
    CHECK(editor::controller_value(module, type->controllers[5]) ==
          song->modules[1]->controllers[0]);
    editor::set_controller(module, *type, type->controllers[6], 200);

    users.erase(users.begin()); // The other one moves up with its value.
    CHECK(editor::write_user_controllers(module, users));
    CHECK(module.controllers.size() == 6);
    CHECK(module.controllers[5] == 200);
    CHECK_FALSE(editor::write_user_controllers(module, std::vector<editor::UserController>(97)));

    song->bpm = 90;
    song->global_volume = 300;
    song->modules[1]->controllers[2] = 50;
    CHECK(editor::write_song_inside(module, formats::write_project(*song).bytes).empty());
    CHECK(module.controllers == std::vector<std::int32_t>{300, 1, 0, 90, 6, 50});
    const auto before = module;
    CHECK_FALSE(editor::write_song_inside(module, {std::byte{1}}).empty());
    CHECK(module == before);
}

TEST_CASE("songs inside each other are edited, and the outermost has every change") {
    const auto& type = *editor::find_module_type("MetaModule");
    auto middle = editor::make_project();
    REQUIRE(core::add_module(middle, editor::make_module(type)) == std::size_t{2});
    auto root = editor::make_project();
    REQUIRE(core::add_module(root, editor::make_module(type)) == std::size_t{2});
    auto& module = *root.modules[2];
    REQUIRE(editor::store_song_inside(module, middle).empty());
    const std::vector<editor::UserController> users{{"Volume", 1, 1}};
    REQUIRE(editor::write_user_controllers(module, users));
    module.controllers[0] = 200;
    module.controllers[3] = 99;
    module.controllers[5] = 33;

    editor::SongStack stack;
    CHECK_FALSE(stack.open(root, 1).empty());
    CHECK_FALSE(stack.open(root, 7).empty());
    CHECK(stack.empty());
    REQUIRE(stack.open(root, 2).empty());
    // It is shown as it plays, not as it is in the file.
    CHECK(stack.song()->global_volume == 200);
    CHECK(stack.song()->bpm == 99);
    CHECK(stack.song()->modules[1]->controllers[0] == 33);
    // Storing what was opened only makes both agree.
    auto same = root;
    REQUIRE(stack.store(same, *stack.song()).empty());
    CHECK(same.modules[2]->controllers == module.controllers);

    REQUIRE(stack.open(*stack.song(), 2).empty());
    CHECK(stack.depth() == 2);
    auto next = *stack.song();
    next.bpm = 77;
    next.modules[1]->name = "Deep";
    const auto before = root;
    REQUIRE(stack.store(root, next).empty());
    CHECK((*stack.song() == next));
    CHECK(stack.song(0)->modules[2]->controllers[3] == 77);
    CHECK(root.modules[2]->controllers == module.controllers);
    CHECK((root.modules[1] == before.modules[1]));
    editor::SongStack again;
    REQUIRE(again.open(root, 2).empty());
    REQUIRE(again.open(*again.song(), 2).empty());
    CHECK((*again.song() == next));

    // What the module has changed inside becomes the value of its controller.
    stack.close();
    next = *stack.song();
    next.modules[1]->controllers[0] = 44;
    REQUIRE(stack.store(root, next).empty());
    CHECK(root.modules[2]->controllers[5] == 44);

    // After an undo that takes the module away.
    REQUIRE(stack.open(*stack.song(), 2).empty());
    stack.reload(before);
    REQUIRE(stack.depth() == 2);
    CHECK(stack.song()->modules[1]->name == "Generator");
    next = *stack.song(0);
    next.modules[2].reset();
    auto without = before;
    REQUIRE(editor::store_song_inside(*without.modules[2], next).empty());
    stack.reload(without);
    CHECK(stack.depth() == 1);
    without.modules[2].reset();
    stack.reload(without);
    CHECK(stack.empty());
}

TEST_CASE("a song inside is begun, or refused if it can't be read or would be silent") {
    auto module = editor::make_module(*editor::find_module_type("MetaModule"));
    auto root = editor::make_project();
    module.data.clear();
    root.modules.push_back(module);
    editor::SongStack stack;
    REQUIRE(stack.open(root, 2).empty());
    CHECK(stack.song()->has_module(1));
    REQUIRE(stack.store(root, *stack.song()).empty());
    CHECK(editor::read_song_inside(*root.modules[2]));

    root.modules[2] = module;
    root.modules[2]->data.push_back({0, {std::byte{1}}, std::nullopt, std::nullopt});
    stack.clear();
    CHECK_FALSE(stack.open(root, 2).empty());

    root.modules[2] = module;
    REQUIRE(stack.open(root, 2).empty());
    for (std::uint32_t songs = 2; songs < core::metamodule::max_songs; ++songs) {
        auto next = *stack.song();
        next.modules.push_back(module);
        REQUIRE(stack.store(root, next).empty());
        REQUIRE(stack.open(*stack.song(), 2).empty());
    }
    auto next = *stack.song();
    next.modules.push_back(module);
    REQUIRE(stack.store(root, next).empty());
    CHECK_FALSE(stack.open(*stack.song(), 2).empty());
}

TEST_CASE("options are read from a module's data and written to it") {
    const auto* type = editor::find_module_type("Sound2Ctl");
    REQUIRE(type != nullptr);
    const auto option = [](const editor::ModuleType& in, std::string_view id) {
        return *std::ranges::find(in.controllers, id, &modules::ControllerInfo::id);
    };
    auto module = editor::make_module(*type);
    CHECK(module.data.empty());
    // Older files store only the first option. Writing it must not turn the second one off.
    module.data = {{0, {std::byte{0}}, std::nullopt, std::nullopt}};
    CHECK(editor::controller_value(module, option(*type, "only_changes")) == 1);
    editor::set_controller(module, *type, option(*type, "record"), 1);
    CHECK(module.data[0].bytes == std::vector{std::byte{1}, std::byte{1}});

    type = editor::find_module_type("MultiSynth");
    REQUIRE(type != nullptr);
    module = editor::make_module(*type);
    editor::set_controller(module, *type, option(*type, "output_mode"), 6);
    editor::set_controller(module, *type, option(*type, "trigger"), 1);
    REQUIRE(module.data.size() == 1);
    CHECK(module.data_slots == 2);
    CHECK(module.data[0].index == 1);
    CHECK(module.data[0].bytes == std::vector{std::byte{0}, std::byte{0}, std::byte{0},
                                              std::byte{1}, std::byte{0x80}, std::byte{1}});
    CHECK(editor::controller_value(module, option(*type, "output_mode")) == 6);
    CHECK(editor::controller_value(module, option(*type, "transpose")) == 128);
}

TEST_CASE("the targets of a MultiCtl survive reading and writing") {
    auto module = editor::make_module(*editor::find_module_type("MultiCtl"));
    auto targets = editor::read_targets(module);
    REQUIRE(targets.size() == 16);
    CHECK(targets[3] == editor::ControlTarget{3, 0, 0x8000, 0});
    CHECK(editor::write_target(module, 3, {3, 100, 50, 7}));
    CHECK_FALSE(editor::write_target(module, 16, {}));
    CHECK(module.data_slots == 1);
    CHECK(module.data[0].bytes.size() == 16 * 32);
    CHECK(editor::read_targets(module)[3] == editor::ControlTarget{3, 100, 50, 7});
    CHECK(editor::read_targets(module)[15] == targets[15]);
    module.data[0].bytes[4 * 32 + 12] = std::byte{1}; // The same module once more.
    targets = editor::read_targets(module);
    CHECK(targets[4].port == 3);
    CHECK(targets[5].port == 4);
    module.data[0].bytes.resize(40); // Damaged.
    CHECK(editor::write_target(module, 0, {0, 1, 2, 3}));
    CHECK(editor::read_targets(module)[0] == editor::ControlTarget{0, 1, 2, 3});
    CHECK(editor::read_targets(module)[1] == editor::ControlTarget{1, 0, 0x8000, 0});
}

namespace {

/// All curves, with a module of their type.
template <typename Function> void for_each_curve(Function function) {
    int count = 0;
    for (const auto& type : editor::module_types()) {
        for (const auto& info : editor::curves_of(type.descriptor->sunvox_type)) {
            INFO(info.module_type, ", ", info.name);
            function(editor::make_module(type), info);
            ++count;
        }
    }
    CHECK(count == 8);
}

/// A song in which every curve can be heard: a MultiSynth and a MultiCtl change an Analog
/// Generator, which goes through a WaveShaper. A Generator plays along.
core::Project song_with_curves(bool spline) {
    auto song = tests::make_song({
        tests::make_output({1, 5, 6}),
        tests::make_effect("WaveShaper", {}, {2}),
        tests::make_synth("Analog generator", {80, spline ? 8 : 4}),
        tests::make_synth("MultiSynth"),
        tests::make_synth("MultiCtl"),
        tests::make_generator({40, 4}),
        tests::make_synth("FMX"),
    });
    auto& fmx = song.modules[6]->controllers;
    fmx.clear();
    for (const auto& info : modules::Fmx::controller_info) {
        if (info.option.count == 0) {
            fmx.push_back(info.initial);
        }
    }
    fmx[modules::Fmx::op_wave + modules::Fmx::operators - 1] = 0; // The custom one.
    song.global_volume = 256;
    song.modules[2]->inputs = {3, 4};
    CHECK(editor::write_target(*song.modules[4], 0, {0, 0, 0x8000, 1}));
    auto pattern = tests::make_pattern(4, 16);
    tests::cell(pattern, 3, 0) = tests::note(49, 6);
    tests::cell(pattern, 2, 0) = tests::note(49, 5);
    tests::cell(pattern, 0, 0) = tests::note(61, 3, 65);
    tests::cell(pattern, 1, 0) = {0, 0, 5, 1, 0, 0x2000};
    tests::place(song, pattern, 0);
    return song;
}

std::vector<float> render(const core::Project& song) {
    engine::Engine engine(std::make_shared<const core::Project>(song), {.sample_rate = 44100});
    CHECK(engine.issues().empty());
    std::vector<float> left(22050);
    std::vector<float> right(22050);
    engine.start();
    engine.render(left, right);
    return left;
}

} // namespace

TEST_CASE("curves survive reading and writing") {
    for_each_curve([](core::Module module, const editor::CurveInfo& info) {
        const auto original = editor::original_curve(info);
        REQUIRE(original.size() == info.points);
        CHECK(std::ranges::all_of(
            original, [&](auto value) { return value >= info.min && value <= info.max; }));
        CHECK(editor::read_curve(module, info) == original);

        auto values = original;
        values.front() = info.max;
        values.back() = info.min;
        CHECK(editor::write_curve(module, info, values));
        CHECK(editor::read_curve(module, info) == values);
        CHECK(module.data_slots > info.block);
        CHECK(std::ranges::is_sorted(module.data, {}, &core::ModuleData::index));
        const auto blocks = module.data.size();
        CHECK(editor::write_curve(module, info, original)); // In the same place.
        CHECK(module.data.size() == blocks);
        CHECK(editor::read_curve(module, info) == original);

        // Too few values change nothing, and values that can't be stored are limited.
        CHECK_FALSE(editor::write_curve(module, info, {1, 2}));
        CHECK(editor::read_curve(module, info) == original);
        CHECK(editor::write_curve(module, info, editor::CurveValues(info.points, 1'000'000)));
        CHECK(editor::read_curve(module, info)[0] >= info.max);

        // A damaged block counts as none, as for the module.
        for (auto& data : module.data) {
            data.bytes.resize(3);
        }
        CHECK(editor::read_curve(module, info) == original);
        CHECK(editor::write_curve(module, info, values));
        CHECK(editor::read_curve(module, info) == values);
    });
    CHECK(editor::curves_of("Echo").empty());
    CHECK(editor::curves_of("").empty());
}

TEST_CASE("the picture of an envelope shows what is played") {
    using editor::AdsrSetting;
    constexpr std::uint32_t rate = 48000; // Whole frames for every millisecond.
    constexpr std::int32_t hold = 30;
    for (std::int32_t curve = 0; curve < modules::envelope_curves; ++curve) {
        CAPTURE(curve);
        const editor::AdsrEnvelope shape{
            {40, 80, 20000, 160, curve, curve, curve, modules::EnvelopeSettings::hold}};
        const modules::EnvelopeSettings settings{
            .attack_step = modules::envelope_phase_step(rate, 40),
            .decay_step = modules::envelope_phase_step(rate, 80),
            .release_step = modules::envelope_phase_step(rate, 160),
            .sustain_level = 20000,
            .attack_curve = curve,
            .decay_curve = curve,
            .release_curve = curve,
        };
        modules::Envelope envelope;
        envelope.start(settings, modules::EnvelopeSettings::hard);
        std::vector<float> played{0.0F}; // Before the first frame.
        for (std::uint32_t i = 0; i < rate * (40 + 80 + hold + 160) / 1000; ++i) {
            if (i == rate * (40 + 80 + hold) / 1000) {
                envelope.begin_release();
            }
            bool repeated = false;
            played.push_back(envelope.next(settings, true, repeated) / 32768.0F);
        }
        const auto line = editor::adsr_line(shape, static_cast<float>(hold));
        std::size_t wrong = 0;
        for (const auto& point : line) {
            // A step may come a few frames earlier or later.
            const auto frame = static_cast<std::ptrdiff_t>(point.time * rate / 1000);
            const auto size = static_cast<std::ptrdiff_t>(played.size());
            const auto from = std::clamp<std::ptrdiff_t>(frame - 3, 0, size - 1);
            const auto to = std::clamp<std::ptrdiff_t>(frame + 3, 0, size - 1);
            const auto [low, high] =
                std::minmax_element(played.begin() + from, played.begin() + to + 1);
            wrong += point.level < *low - 0.01F || point.level > *high + 0.01F ? 1U : 0U;
        }
        CHECK(wrong == 0);
    }
}

TEST_CASE("the points of an envelope change its settings") {
    using editor::AdsrHandle;
    using editor::AdsrSetting;
    const editor::AdsrEnvelope original{
        {100, 200, 16384, 300, 0, 0, 0, modules::EnvelopeSettings::hold}};
    const float hold = editor::adsr_hold(original);
    CHECK(hold == 150.0F);
    for (const auto handle : editor::adsr_handles) {
        auto envelope = original;
        const auto place = editor::place_of_handle(envelope, hold, handle);
        editor::move_handle(envelope, hold, handle, place);
        CHECK(envelope == original);
        editor::move_handle(envelope, hold, handle, {place.time + 50, 2.0F});
        CHECK(envelope[AdsrSetting::attack] == (handle == AdsrHandle::attack ? 150 : 100));
        CHECK(envelope[AdsrSetting::decay] == (handle == AdsrHandle::decay ? 250 : 200));
        CHECK(envelope[AdsrSetting::release] == (handle == AdsrHandle::release ? 350 : 300));
        CHECK(envelope[AdsrSetting::sustain_level] ==
              (handle == AdsrHandle::decay ? 32768 : 16384));
        editor::move_handle(envelope, hold, handle, {-1.0F, -1.0F});
        CHECK(std::ranges::min(envelope.values) == 0);
        editor::move_handle(envelope, hold, handle, {1.0e9F, 0.0F});
        CHECK(envelope[AdsrSetting::attack] <= 10000);
        CHECK(envelope[AdsrSetting::decay] <= 10000);
        CHECK(envelope[AdsrSetting::release] <= 10000);
    }
    // Without a note to wait for, the release follows the decay.
    auto once = original;
    once[AdsrSetting::sustain] = modules::EnvelopeSettings::no_sustain;
    CHECK(editor::adsr_hold(once) == 0.0F);
    CHECK(editor::adsr_times(once, 0.0F).release_end == 600.0F);
}

TEST_CASE("the envelopes of modules are found among their controllers") {
    CHECK(editor::adsr_count("Generator") == 0);
    CHECK(editor::adsr_count("") == 0);
    const std::array<std::string_view, editor::adsr_settings> ids{
        "attack",       "decay",       "sustain_level", "release",
        "attack_curve", "decay_curve", "release_curve", "sustain"};
    for (const auto& [name, count] : {std::pair{"ADSR", 1U}, std::pair{"FMX", 5U}}) {
        REQUIRE(editor::adsr_count(name) == count);
        const auto& controllers = editor::find_module_type(name)->controllers;
        for (std::size_t envelope = 0; envelope < count; ++envelope) {
            for (std::size_t i = 0; i < ids.size(); ++i) {
                const auto place = editor::adsr_controller(name, envelope, i);
                const auto number = count == 1 ? std::string() : std::format("_{}", envelope + 1);
                CHECK(controllers[place].id == std::string(ids[i]) + number);
                if (count > 1) {
                    CHECK(editor::adsr_of_controller(name, place) == envelope);
                }
            }
        }
        CHECK_FALSE(editor::adsr_of_controller(name, 0));
        CHECK_FALSE(editor::adsr_of_controller(name, controllers.size() - 1));
    }
}

TEST_CASE("modules play the curves that are written") {
    for (const bool spline : {false, true}) {
        const auto song = song_with_curves(spline);
        const auto before = render(song);
        CHECK(peak(before) > 0.01F);
        int count = 0;
        for (std::size_t slot = 1; slot < song.modules.size(); ++slot) {
            for (const auto& info : editor::curves_of(song.modules[slot]->type)) {
                INFO(info.module_type, ", ", info.name);
                // The original is what the module uses without any data.
                auto changed = song;
                auto values = editor::original_curve(info);
                CHECK(editor::write_curve(*changed.modules[slot], info, values));
                CHECK(render(changed) == before);
                if (info.silent) {
                    CHECK(editor::draw_line(values, info, 0, info.min, 255, info.max));
                }
                editor::edit_curve(values, info, editor::CurveEdit::upside_down);
                CHECK(editor::write_curve(*changed.modules[slot], info, values));
                CHECK(render(changed) != before);
                ++count;
            }
        }
        CHECK(count == 8);
    }
}

TEST_CASE("curves are drawn and changed") {
    const auto& wave = editor::curves_of("Analog generator")[0];
    const auto& pitch = editor::curves_of("MultiSynth")[2];
    const auto& line = editor::curves_of("WaveShaper")[0];

    editor::CurveValues values(wave.points, 0);
    CHECK(editor::draw_line(values, wave, 6, 40, 2, -40)); // Backwards.
    CHECK(values[1] == 0);
    CHECK(values[2] == -40);
    CHECK(values[3] == -20);
    CHECK(values[4] == 0);
    CHECK(values[6] == 40);
    CHECK(values[7] == 0);
    CHECK(editor::draw_line(values, wave, 31, 5, 31, 9)); // A single point.
    CHECK(values[31] == 9);
    CHECK_FALSE(editor::draw_line(values, wave, 0, 1, 32, 1));
    CHECK(values[0] == 0);

    // Whole notes between the ends.
    auto notes = editor::original_curve(pitch);
    CHECK(editor::draw_line(notes, pitch, 0, 0, 4, 300));
    CHECK(notes[1] == 0);
    CHECK(notes[2] == 256);
    CHECK(notes[4] == 300);

    // A wave goes on at its beginning, and a line keeps its ends.
    values.assign(wave.points, 0);
    values[0] = 100;
    editor::edit_curve(values, wave, editor::CurveEdit::smooth);
    CHECK(values[0] == 50);
    CHECK(values[1] == 25);
    CHECK(values[31] == 25);
    auto shape = editor::original_curve(line);
    const auto straight = shape;
    editor::edit_curve(shape, line, editor::CurveEdit::smooth);
    CHECK(shape == straight);
    editor::edit_curve(shape, line, editor::CurveEdit::upside_down);
    CHECK(shape[0] == 65535);
    CHECK(shape[255] == 255);
    editor::edit_curve(shape, line, editor::CurveEdit::back_to_front);
    CHECK(shape[0] == 255);

    using Unit = editor::CurveInfo::Unit;
    CHECK(editor::curve_text(Unit::number, -5) == "-5");
    CHECK(editor::curve_text(Unit::note, 60) == editor::note_name(61));
    CHECK(editor::curve_text(Unit::note, 127) == "127");
    CHECK(editor::curve_text(Unit::pitch, 60 * 256) == editor::note_name(61));
    CHECK(editor::curve_text(Unit::pitch, 60 * 256 + 128) == editor::note_name(61) + " +128");
    CHECK(editor::curve_text(Unit::pitch, -128) == "-0.50");
}

TEST_CASE("a scale makes a pitch curve") {
    const auto& pitch = editor::curves_of("MultiSynth")[2];
    const auto original = editor::original_curve(pitch);
    CHECK(editor::scale_of_curve(pitch, original) == 0xFFF);
    CHECK(editor::curve_of_scale(pitch, 0xFFF) == original);
    for (std::uint32_t scale = 1; scale < 0x1000; ++scale) {
        const auto curve = editor::curve_of_scale(pitch, scale);
        REQUIRE(editor::scale_of_curve(pitch, curve) == scale);
    }
    const auto major = editor::curve_of_scale(pitch, 0xAB5);
    CHECK(major[60] == 60 * 256);
    CHECK(major[61] == 60 * 256); // Halfway, so down.
    CHECK(major[127] == 127 * 256);
    auto other = major;
    other[70] += 1;
    CHECK(editor::scale_of_curve(pitch, other) == 0);
}

TEST_CASE("samples survive reading and writing") {
    tests::InstrumentData instrument;
    for (int format = 0; format < 3; ++format) {
        for (const bool stereo : {false, true}) {
            instrument.samples.push_back({.format = format,
                                          .stereo = stereo,
                                          .loop = format,
                                          .loop_start = format == 0 ? 0U : 10U,
                                          .loop_length = format == 0 ? 0U : 100U,
                                          .volume = 50,
                                          .finetune = -5,
                                          .panning = 200,
                                          .relative_note = 7});
        }
    }
    const auto module = sampler(instrument);
    REQUIRE(editor::sample_count(module) == 6);
    auto copy = module;
    for (std::size_t i = 0; i < 6; ++i) {
        const auto sample = editor::read_sample(module, i);
        REQUIRE(sample);
        CHECK(sample->channels == (i % 2 == 0 ? 1 : 2));
        CHECK(sample->info.panning == 200);
        CHECK(sample->info.relative_note == 7);
        REQUIRE(editor::write_sample(copy, i, *sample));
    }
    CHECK((copy.data == module.data));
    CHECK_FALSE(editor::read_sample(module, 6));
    CHECK_FALSE(editor::write_sample(copy, 8, ramp(1)));
    CHECK_FALSE(editor::write_sample(copy, 0, editor::Sample{}));
    REQUIRE(editor::write_sample(copy, 6, ramp(5)));
    CHECK(editor::sample_count(copy) == 7);
    CHECK(editor::read_sample(copy, 6)->values == ramp(5).values);
    CHECK(editor::use_for_all_notes(copy, 6));
    CHECK_FALSE(editor::use_for_all_notes(copy, 7));
}

TEST_CASE("damaged sample data is no danger to the editor") {
    tests::InstrumentData instrument;
    instrument.samples = {{}, {.format = 2, .stereo = true}};
    const auto good = sampler(instrument);
    for (std::size_t block = 0; block < good.data.size(); ++block) {
        for (const std::size_t size : {0U, 1U, 15U, 30U, 247U}) {
            auto module = good;
            auto& bytes = module.data[block].bytes;
            bytes.resize(std::min(bytes.size(), size));
            for (std::size_t i = 0; i < 4; ++i) {
                if (const auto sample = editor::read_sample(module, i)) {
                    CHECK(sample->frames() > 0);
                }
            }
            for (std::size_t number = 0; number < editor::envelope_kinds; ++number) {
                const auto kind = static_cast<editor::EnvelopeKind>(number);
                auto copy = module;
                const auto envelope = editor::read_envelope(copy, kind);
                REQUIRE_FALSE(envelope.points.empty());
                CHECK(envelope.loop_end < envelope.points.size());
                CHECK(editor::write_envelope(copy, kind, envelope));
                editor::write_instrument_settings(copy, editor::read_instrument_settings(module));
                static_cast<void>(editor::use_for_notes(copy, 0, 0, 95));
            }
            CHECK(editor::write_sample(module, 0, ramp(3)));
            CHECK(editor::read_sample(module, 0)->frames() == 3);
        }
    }
}

TEST_CASE("envelopes and the settings of an instrument survive reading and writing") {
    using editor::EnvelopeKind;
    tests::InstrumentData instrument;
    instrument.samples = {{.frames = 40000}, {}};
    instrument.volume = {.flags = 7,
                         .points = {{0, 64}, {7, 3}, {20, 50}},
                         .sustain = 1,
                         .loop_start = 1,
                         .loop_end = 2};
    instrument.panning = {.flags = 1, .points = {{0, 0}, {15, 64}}};
    instrument.vibrato_type = 2;
    instrument.vibrato_sweep = 10;
    instrument.vibrato_depth = 20;
    instrument.vibrato_rate = 30;
    instrument.fadeout = 400;
    instrument.level = 60;
    instrument.finetune = -3;
    instrument.relative_note = -12;
    for (const bool stored_levels : {true, false}) {
        CAPTURE(stored_levels);
        instrument.stored_levels = stored_levels;
        const auto module = sampler(instrument);
        auto copy = module;
        const auto volume = editor::read_envelope(module, EnvelopeKind::volume);
        CHECK((volume == editor::Envelope{true, true, true, {{0, 64}, {7, 3}, {20, 50}}, 1, 1, 2}));
        const auto settings = editor::read_instrument_settings(module);
        CHECK((settings == editor::InstrumentSettings{60, -3, -12, 400, 2, 10, 20, 30}));
        CHECK(editor::write_envelope(copy, EnvelopeKind::volume, volume));
        CHECK(editor::write_envelope(copy, EnvelopeKind::panning,
                                     editor::read_envelope(module, EnvelopeKind::panning)));
        editor::write_instrument_settings(copy, settings);
        CHECK((copy.data == module.data));

        // A changed envelope is heard, whether the file has levels or not.
        const auto before = play(module, 61);
        auto silent = volume;
        for (auto& point : silent.points) {
            point.level = 0;
        }
        CHECK(peak(before) > 0.01F);
        REQUIRE(editor::write_envelope(copy, EnvelopeKind::volume, silent));
        CHECK(peak(play(copy, 61)) == 0.0F);
        CHECK((editor::read_envelope(copy, EnvelopeKind::panning) ==
               editor::read_envelope(module, EnvelopeKind::panning)));

        // Also one that is too long for the levels.
        auto late = volume;
        late.looped = late.sustained = false;
        late.points = {{0, 64}, {600, 64}, {601, 0}};
        REQUIRE(editor::write_envelope(copy, EnvelopeKind::volume, late));
        CHECK((editor::read_envelope(copy, EnvelopeKind::volume).points == late.points));
        CHECK(peak(play(copy, 61)) > 0.01F);
    }

    auto module = sampler(instrument);
    CHECK_FALSE(editor::write_envelope(module, EnvelopeKind::volume, {}));
    CHECK_FALSE(editor::write_envelope(module, EnvelopeKind::volume, {.points = {{5, 0}, {4, 0}}}));
    CHECK_FALSE(editor::write_envelope(module, EnvelopeKind::volume,
                                       {.points = std::vector<editor::EnvelopePoint>(13)}));
    CHECK_FALSE(
        editor::write_envelope(module, EnvelopeKind::volume, {.points = {{0, 65}, {4, 0}}}));

    CHECK(editor::use_for_notes(module, 1, 40, 50));
    const auto samples = editor::samples_of_notes(module);
    CHECK(samples[39] == 0);
    CHECK(samples[40] == 1);
    CHECK(samples[50] == 1);
    CHECK(samples[51] == 0);
    CHECK_FALSE(editor::use_for_notes(module, 2, 40, 50));
    CHECK_FALSE(editor::use_for_notes(module, 1, 50, 40));
    CHECK_FALSE(editor::use_for_notes(module, 1, 40, 96));
}

TEST_CASE("an instrument of SunVox 2 keeps what the editor can't show") {
    using editor::EnvelopeKind;
    tests::InstrumentData instrument;
    instrument.samples = {{.frames = 9000}, {.frames = 9000}};
    tests::FineEnvelopeData fine;
    fine.flags = 0x13;
    fine.gain = 70;
    fine.velocity_influence = 30;
    fine.sustain = 1;
    fine.loop_end = 3;
    for (int i = 0; i < 20; ++i) {
        fine.points.emplace_back(i * 3, 32700 - i * 1000);
    }
    instrument.fine = {fine, fine, fine};
    const auto module = sampler(instrument);
    const auto volume = editor::read_envelope(module, EnvelopeKind::volume);
    REQUIRE(volume.points.size() == 20);
    CHECK((volume.points[0] == editor::EnvelopePoint{0, 64}));
    CHECK((volume.points[4] == editor::EnvelopePoint{12, 56}));
    CHECK(volume.on);
    CHECK(volume.sustained);
    CHECK_FALSE(volume.looped);
    CHECK(volume.loop_end == 3);
    auto copy = module;
    REQUIRE(editor::write_envelope(copy, EnvelopeKind::volume, volume));
    CHECK((copy.data == module.data));

    // Only what is changed gets the coarser levels.
    auto changed = volume;
    editor::move_point(changed, 4, {13, 10});
    REQUIRE(editor::remove_point(changed, 19));
    REQUIRE(editor::write_envelope(copy, EnvelopeKind::volume, changed));
    CHECK((editor::read_envelope(copy, EnvelopeKind::volume) == changed));
    fine.points.pop_back();
    fine.points[4] = {13, 10 * 512};
    const auto stored = std::ranges::find(copy.data, 0x102U, &core::ModuleData::index);
    REQUIRE(stored != copy.data.end());
    CHECK((stored->bytes == tests::envelope_bytes(fine)));
    CHECK((editor::read_envelope(copy, EnvelopeKind::panning) ==
           editor::read_envelope(module, EnvelopeKind::panning)));

    // Its notes have a second map, with more of them.
    CHECK(editor::use_for_notes(copy, 1, 90, 95));
    CHECK(editor::samples_of_notes(copy)[89] == 0);
    CHECK(editor::samples_of_notes(copy)[90] == 1);
    CHECK(copy.data[0].bytes[260 + 89] == std::byte{0});
    CHECK(copy.data[0].bytes[260 + 127] == std::byte{1});
}

TEST_CASE("every envelope of a Sampler can be changed, also in old instruments") {
    using editor::EnvelopeKind;
    tests::InstrumentData old;
    old.samples = {{.frames = 40000}};
    old.volume = {.flags = 1, .points = {{0, 64}, {200, 64}}};
    auto empty = editor::make_module(*editor::find_module_type("Sampler"));
    REQUIRE(editor::write_sample(empty, 0, *editor::read_sample(sampler(old), 0)));
    for (const auto& module : {sampler(old), empty}) {
        // The pitch: an octave up doubles the crossings of a plain sound.
        auto copy = module;
        auto sine = *editor::read_sample(module, 0);
        for (std::size_t i = 0; i < sine.values.size(); ++i) {
            sine.values[i] = std::sin(static_cast<float>(i) * 0.05F);
        }
        REQUIRE(editor::write_sample(copy, 0, sine));
        const auto before = crossings(play(copy, 61), 10000);
        auto pitch = editor::read_envelope(copy, EnvelopeKind::pitch);
        CHECK_FALSE(pitch.on);
        CHECK(pitch.top == editor::max_fine_level);
        pitch.on = true;
        for (auto& point : pitch.points) {
            CHECK(point.level == 512);
            point.level += 12 * 8;
        }
        REQUIRE(editor::write_envelope(copy, EnvelopeKind::pitch, pitch));
        CHECK((editor::read_envelope(copy, EnvelopeKind::pitch) == pitch));
        CHECK(std::abs(crossings(play(copy, 61), 10000) - 2 * before) <= 2);
        CHECK((editor::read_envelope(copy, EnvelopeKind::volume) ==
               editor::read_envelope(module, EnvelopeKind::volume)));

        // The gain needs a block, which the volume envelope doesn't have yet.
        copy = module;
        auto volume = editor::read_envelope(copy, EnvelopeKind::volume);
        const auto loud = peak(play(copy, 61));
        volume.gain = 50;
        volume.velocity_influence = 20;
        REQUIRE(editor::write_envelope(copy, EnvelopeKind::volume, volume));
        CHECK((editor::read_envelope(copy, EnvelopeKind::volume) == volume));
        CHECK(peak(play(copy, 61)) == doctest::Approx(loud / 2).epsilon(0.02));
    }
    // Levels of the wrong size are refused.
    CHECK_FALSE(editor::write_envelope(empty, EnvelopeKind::pitch,
                                       editor::read_envelope(empty, EnvelopeKind::volume)));
}

TEST_CASE("a module can be put into a Sampler, and envelopes move its controllers") {
    using editor::EnvelopeKind;
    tests::InstrumentData old;
    old.samples = {{.frames = 40000}};
    old.volume = {.flags = 1, .points = {{0, 64}, {200, 64}}};
    auto fresh = editor::make_module(*editor::find_module_type("Sampler"));
    REQUIRE(editor::write_sample(fresh, 0, *editor::read_sample(sampler(old), 0)));
    const auto& type = *editor::find_module_type("Amplifier");
    for (const auto& module : {sampler(old), fresh}) {
        auto copy = module;
        CHECK_FALSE(editor::read_effect(copy));
        CHECK_FALSE(editor::remove_effect(copy));
        const auto loud = peak(play(copy, 61));

        // It is used at once, with its own settings.
        auto effect = editor::make_module(type);
        REQUIRE(editor::write_effect(copy, effect).empty());
        CHECK(editor::uses_effect(copy));
        CHECK((editor::read_effect(copy) == effect));
        CHECK(peak(play(copy, 61)) == doctest::Approx(loud).epsilon(0.02));
        editor::set_controller(effect, type, type.controllers[0], 0);
        REQUIRE(editor::write_effect(copy, effect).empty());
        CHECK(peak(play(copy, 61)) == 0.0F);

        // An envelope decides instead: the middle of the range is the usual volume.
        auto envelope = editor::read_envelope(copy, EnvelopeKind::effect_1);
        CHECK(envelope.on);
        CHECK(envelope.controller == editor::Envelope::no_controller);
        envelope.controller = 1;
        REQUIRE(editor::write_envelope(copy, EnvelopeKind::effect_1, envelope));
        CHECK((editor::read_envelope(copy, EnvelopeKind::effect_1) == envelope));
        CHECK(peak(play(copy, 61)) > loud * 0.4F);

        // Turned off by the user, it stays off.
        envelope.on = false;
        REQUIRE(editor::write_envelope(copy, EnvelopeKind::effect_1, envelope));
        REQUIRE(editor::write_effect(copy, effect).empty());
        CHECK_FALSE(editor::uses_effect(copy));
        CHECK(peak(play(copy, 61)) == doctest::Approx(loud).epsilon(0.02));

        // The envelopes belong to a type of effect.
        REQUIRE(editor::write_effect(copy, editor::make_module(*editor::find_module_type("Filter")))
                    .empty());
        envelope = editor::read_envelope(copy, EnvelopeKind::effect_1);
        CHECK(envelope.on);
        CHECK(envelope.controller == editor::Envelope::no_controller);
        CHECK(editor::remove_effect(copy));
        CHECK(editor::effect_file(copy).empty());
        CHECK_FALSE(editor::uses_effect(copy));
    }
    CHECK(editor::can_be_effect(*type.descriptor));
    CHECK_FALSE(editor::can_be_effect(*editor::find_module_type("Generator")->descriptor));
    CHECK_FALSE(editor::can_be_effect(*editor::find_module_type("MultiSynth")->descriptor));
}

TEST_CASE("the points of an envelope stay in order, and its loop stays with them") {
    editor::Envelope envelope{
        .points = {{0, 64}, {10, 32}, {20, 0}}, .sustain = 1, .loop_start = 1, .loop_end = 2};
    editor::move_point(envelope, 0, {5, 10});
    CHECK((envelope.points[0] == editor::EnvelopePoint{0, 10}));
    editor::move_point(envelope, 1, {50, 100});
    CHECK((envelope.points[1] == editor::EnvelopePoint{19, 64}));
    editor::move_point(envelope, 1, {-5, -5});
    CHECK((envelope.points[1] == editor::EnvelopePoint{1, 0}));
    CHECK_FALSE(editor::insert_point_after(envelope, 0)); // No tick between them.
    CHECK(editor::insert_point_after(envelope, 1) == 2U);
    CHECK((envelope.points[2] == editor::EnvelopePoint{10, 0}));
    CHECK(envelope.sustain == 1);
    CHECK(envelope.loop_end == 3);
    CHECK(editor::insert_point_after(envelope, 3) == 4U);
    CHECK(envelope.points[4].tick == 28);
    CHECK_FALSE(editor::insert_point(envelope, {28, 5}));

    REQUIRE(editor::remove_point(envelope, 0));
    CHECK(envelope.points[0].tick == 0);
    CHECK(envelope.sustain == 0);
    CHECK(envelope.loop_start == 0);
    CHECK(envelope.loop_end == 2);
    editor::set_loop_start(envelope, 3);
    CHECK(envelope.loop_end == 3);
    REQUIRE(editor::remove_point(envelope, 3)); // The last one.
    CHECK(envelope.loop_end == 2);
    editor::set_loop_end(envelope, 0);
    CHECK(envelope.loop_start == 0);
    REQUIRE(editor::remove_point(envelope, 1));
    CHECK_FALSE(editor::remove_point(envelope, 1));
    for (std::int32_t tick = 100; envelope.points.size() < editor::max_envelope_points; ++tick) {
        REQUIRE(editor::insert_point(envelope, {tick, 0}));
    }
    CHECK_FALSE(editor::insert_point(envelope, {50, 0}));
}

TEST_CASE("samples are edited") {
    auto sample = ramp(10);
    sample.info.loop = editor::LoopMode::forward;
    sample.info.loop_start = 4;
    sample.info.loop_length = 4;
    SUBCASE("crop") {
        REQUIRE(editor::edit_sample(sample, SampleEdit::crop, 2, 6));
        CHECK(sample.values == std::vector<float>{2, 3, 4, 5});
        CHECK(sample.info.loop_start == 2);
        CHECK(sample.info.loop_length == 2);
        CHECK(sample.info.frames == 4);
    }
    SUBCASE("cut before the loop") {
        REQUIRE(editor::edit_sample(sample, SampleEdit::cut, 1, 3));
        CHECK(sample.values == std::vector<float>{0, 3, 4, 5, 6, 7, 8, 9});
        CHECK(sample.info.loop_start == 2);
        CHECK(sample.info.loop_length == 4);
    }
    SUBCASE("cut the loop") {
        REQUIRE(editor::edit_sample(sample, SampleEdit::cut, 3, 9));
        CHECK(sample.info.loop == editor::LoopMode::off);
    }
    SUBCASE("reverse stereo") {
        auto stereo = ramp(3, 2);
        REQUIRE(editor::edit_sample(stereo, SampleEdit::reverse, 0, 3));
        CHECK(stereo.values == std::vector<float>{4, 5, 2, 3, 0, 1});
    }
    SUBCASE("levels") {
        REQUIRE(editor::edit_sample(sample, SampleEdit::normalize, 0, 100));
        CHECK(sample.values.back() == 1.0F);
        REQUIRE(editor::edit_sample(sample, SampleEdit::fade_in, 8, 10));
        CHECK(sample.values[8] == 0.0F);
        CHECK(sample.values[9] == 0.5F);
        REQUIRE(editor::edit_sample(sample, SampleEdit::silence, 0, 10));
        CHECK_FALSE(editor::edit_sample(sample, SampleEdit::normalize, 0, 10));
    }
    SUBCASE("nothing to do") {
        CHECK_FALSE(editor::edit_sample(sample, SampleEdit::cut, 0, 10));
        CHECK_FALSE(editor::edit_sample(sample, SampleEdit::crop, 0, 10));
        CHECK_FALSE(editor::edit_sample(sample, SampleEdit::reverse, 5, 5));
        CHECK_FALSE(editor::edit_sample(sample, SampleEdit::reverse, 20, 30));
    }
}

TEST_CASE("a part of a sample is shown") {
    using editor::FrameRange;
    using editor::FrameView;
    CHECK((editor::visible_frames({}, 1000) == FrameRange{0, 1000}));
    CHECK((editor::visible_frames({100, 50}, 1000) == FrameRange{100, 150}));
    // The sample has become shorter.
    CHECK((editor::visible_frames({100, 50}, 120) == FrameRange{70, 120}));
    CHECK((editor::visible_frames({100, 50}, 50) == FrameRange{0, 50}));
    CHECK((editor::visible_frames({100, 50}, 0) == FrameRange{0, 0}));

    CHECK((editor::zoom_view({}, 1000, 2.0, 500.0) == FrameView{250, 500}));
    CHECK((editor::zoom_view({}, 1000, 2.0, 0.0) == FrameView{0, 500}));
    CHECK((editor::zoom_view({}, 1000, 2.0, 1000.0) == FrameView{500, 500}));
    CHECK((editor::zoom_view({200, 400}, 1000, 2.0, 300.0) == FrameView{250, 200}));
    CHECK((editor::zoom_view({200, 400}, 1000, 2.0, 9999.0) == FrameView{400, 200}));
    CHECK((editor::zoom_view({0, 400}, 1000, 0.5, 400.0) == FrameView{0, 800}));
    CHECK((editor::zoom_view({200, 400}, 1000, 0.25, 300.0) == FrameView{}));
    CHECK((editor::zoom_view({500, 20}, 1000, 1000.0, 510.0).count == editor::min_visible_frames));
    CHECK((editor::zoom_view({}, 5, 2.0, 2.0) == FrameView{}));
    CHECK((editor::zoom_view({}, 0, 2.0, 0.0) == FrameView{}));

    CHECK((editor::scroll_view({200, 400}, 1000, 100.0) == FrameView{300, 400}));
    CHECK((editor::scroll_view({200, 400}, 1000, 1e9) == FrameView{600, 400}));
    CHECK((editor::scroll_view({200, 400}, 1000, -1e9) == FrameView{0, 400}));
    CHECK((editor::scroll_view({}, 1000, 10.0) == FrameView{}));

    CHECK((editor::view_of({300, 700}, 1000) == FrameView{300, 400}));
    CHECK((editor::view_of({500, 502}, 1000) == FrameView{493, 16}));
    CHECK((editor::view_of({998, 1000}, 1000) == FrameView{984, 16}));
    CHECK((editor::view_of({0, 1000}, 1000) == FrameView{}));
}

TEST_CASE("a WAV file plays at its own pitch at C5") {
    for (const std::uint32_t rate : {8000U, 22050U, 44100U, 96000U}) {
        CAPTURE(rate);
        formats::Sound wav;
        wav.sample_rate = rate;
        for (std::uint32_t i = 0; i < rate; ++i) {
            wav.values.push_back(
                static_cast<float>(std::sin(2.0 * std::numbers::pi * 440.0 * (i + 0.5) / rate)));
        }
        auto module = editor::make_module(*editor::find_module_type("Sampler"));
        REQUIRE(editor::write_sample(module, 0, editor::sample_from_sound(wav)));
        const auto sound = play(module, 61);
        CHECK(peak(sound) > 0.3F);
        CHECK(std::abs(crossings(sound, 22050) - 220) <= 1); // Half a second.
    }
}

TEST_CASE("harmonics are read and written") {
    auto module = editor::make_module(*editor::find_module_type("SpectraVoice"));
    auto harmonics = editor::read_harmonics(module);
    CHECK(harmonics[0].frequency == 1098); // The module's own default.
    const auto before = play(module, 61);
    editor::write_harmonics(module, harmonics);
    CHECK(play(module, 61) == before);
    harmonics[3] = {5000, 100, 20, 2};
    editor::write_harmonics(module, harmonics);
    CHECK((editor::read_harmonics(module) == harmonics));
    CHECK(play(module, 61) != before);
}

TEST_CASE("harmonics are added, and their width follows a frequency") {
    editor::Harmonics harmonics;
    harmonics[0] = {1000, 200, 9, 2};
    CHECK(editor::add_harmonic(harmonics, 2000, 100, 0) == 1);
    CHECK((harmonics[1] == editor::Harmonic{2000, 100, 9, 2}));
    CHECK(editor::add_harmonic(harmonics, 99999, 0, 0) == 2); // It has to sound.
    CHECK((harmonics[2] == editor::Harmonic{22050, 1, 9, 2}));
    CHECK_FALSE(editor::add_harmonic(harmonics, 2000, 100, 16));
    for (auto& harmonic : harmonics) {
        harmonic.volume = 1;
    }
    CHECK_FALSE(editor::add_harmonic(harmonics, 2000, 100, 0));

    CHECK(editor::width_reaching({1000, 255, 3, 0}, 1000) == 0);
    CHECK(editor::width_reaching({1000, 255, 3, 0}, 1538) == 99); // 5.38 Hz for each.
    CHECK(editor::width_reaching({1000, 255, 3, 0}, 462) == 99);
    CHECK(editor::width_reaching({1000, 255, 3, 0}, 22050) == 255);
}

TEST_CASE("a spectrum is drawn") {
    for (const std::int32_t frequency : {20, 21, 440, 1098, 22050}) {
        CHECK(editor::frequency_at_place(editor::place_of_frequency(frequency)) == frequency);
    }
    CHECK(editor::place_of_frequency(0) == 0.0);
    CHECK(editor::frequency_at_place(2.0) == 22050);

    constexpr std::size_t columns = 500;
    const auto column = [](double frequency) {
        return static_cast<std::size_t>(editor::place_of_frequency(frequency) * columns);
    };
    const auto draw = [](editor::Harmonic harmonic) {
        return editor::draw_spectrum(std::span(&harmonic, 1), columns);
    };
    // A square of 100 has its edges 538 Hz to each side.
    const auto square = draw({2000, 200, 99, 1});
    CHECK(square[column(2000)] == 199);
    CHECK(square[column(2000 - 500)] == 199);
    CHECK(square[column(2000 + 500)] == 199);
    CHECK(square[column(2000 - 580)] == 0);
    CHECK(square[column(2000 + 580)] == 0);
    // The organs have eight.
    const auto organ = draw({500, 200, 0, 2});
    for (int multiple = 1; multiple <= 8; ++multiple) {
        const auto at = column(500.0 * multiple);
        CHECK(std::max({organ[at - 1], organ[at], organ[at + 1]}) > 150);
    }
    CHECK(organ[column(4500)] == 0);
    // Silence, unknown shapes and the ends of the range.
    CHECK(std::ranges::count(draw({2000, 0, 99, 1}), 0) == columns);
    CHECK(draw({2000, 200, 9, 200}) == draw({2000, 200, 9, 0}));
    CHECK(draw({0, 200, 0, 1}).front() > 0);
    CHECK(draw({22050, 200, 255, 5}).back() > 0);
    CHECK(editor::draw_spectrum({}, 0).empty());
}

TEST_CASE("documents are saved and opened") {
    const tests::TemporaryFolder folder;
    const auto file = folder.path / editor::from_utf8("s\u00F6ng.tracker");
    editor::Document document;
    CHECK_FALSE(document.modified());
    auto project = document.project();
    project.name = "Changed";
    document.history().commit(project, "Rename");
    CHECK(document.modified());
    CHECK(document.save(folder.path / "missing" / "song.tracker") != "");
    CHECK(document.modified());
    REQUIRE(document.save(file) == "");
    CHECK_FALSE(document.modified());
    CHECK(document.title() == "s\u00F6ng.tracker");
    document.history().undo();
    CHECK(document.modified());
    document.history().redo();
    CHECK_FALSE(document.modified());

    editor::Document other;
    CHECK(other.open(file).error == "");
    CHECK((other.project() == project));
    CHECK(other.path() == file);
    CHECK(other.open(folder.path / "none").error != "");
    CHECK(other.path() == file); // Unchanged.
    CHECK(other.recover(file).error == "");
    CHECK(other.path().empty());
    CHECK(other.modified());

    // A SunVox song can't be saved to its own file.
    const auto imported = folder.path / "old.sunvox";
    REQUIRE(formats::replace_file(imported, tests::write_sunvox(project)) == "");
    CHECK(other.open(imported).error == "");
    CHECK(other.path().empty());
    CHECK(other.title() == "old");
    CHECK_FALSE(other.modified());

    // A song without an output gets one.
    REQUIRE(formats::replace_file(file, formats::write_project({}).bytes) == "");
    CHECK(other.open(file).error == "");
    CHECK(other.project().has_module(0));
}

TEST_CASE("an export has the song and what follows it") {
    const tests::TemporaryFolder folder;
    const auto file = folder.path / "song.wav";
    const auto song = std::make_shared<const core::Project>(editor::make_project());
    {
        const editor::Export job(song, file, {.sample_rate = 8000, .tail_seconds = 0.5});
        wait(job);
        CHECK(job.error() == "");
        CHECK(job.progress() == 1.0F);
    }
    const auto wav = formats::read_wav(formats::read_file(file).bytes);
    REQUIRE(wav.value);
    const engine::Engine engine(song, {.sample_rate = 8000});
    CHECK(wav.value->frames() == engine.song_frames() + 4000);

    const editor::Export empty(std::make_shared<const core::Project>(), folder.path / "b.wav", {});
    wait(empty);
    CHECK(empty.error() != "");
    auto endless = *song;
    core::clone_pattern(endless, 0, 40000, 0);
    {
        editor::Export cancelled(std::make_shared<const core::Project>(endless),
                                 folder.path / "c.wav", {});
        cancelled.cancel();
        wait(cancelled);
        CHECK(cancelled.error() == "cancelled");
    }
    // Nothing but the good file is left.
    CHECK(folder.count() == 1);
}

TEST_CASE("an export can have a file for each module, which add up to the song") {
    const tests::TemporaryFolder folder;
    auto song = editor::make_project();
    song.global_volume = 100;
    song.patterns.clear();
    song.modules.resize(1);
    for (int i = 0; i < 3; ++i) {
        song.modules.emplace_back(tests::make_generator({128, i, 128 - 60 * i, 0, 0}));
    }
    song.modules[1]->name = "a/b: \u00F6";
    song.modules[2]->name = "";
    song.modules[0]->inputs = {2, core::Module::no_link, 1, 99};
    auto pattern = tests::make_pattern(3, 4);
    for (int i = 0; i < 3; ++i) { // The last one isn't linked to anything.
        tests::cell(pattern, static_cast<std::uint32_t>(i), 0) = tests::note(50 + 5 * i, i + 1);
    }
    tests::place(song, std::move(pattern), 0);
    const auto files = editor::export_files(song, folder.path / "song.wav", true);
    REQUIRE(files.size() == 2);
    CHECK(files[0] ==
          editor::ExportFile{folder.path / editor::from_utf8("song 01 a_b_ \u00F6.wav"), 1});
    CHECK(files[1] == editor::ExportFile{folder.path / "song 02 module.wav", 2});

    const auto shared = std::make_shared<const core::Project>(song);
    const auto run = [&](bool split) {
        const editor::Export job(shared, folder.path / "song.wav",
                                 {.sample_rate = 8000, .tail_seconds = 0.5, .split = split});
        wait(job);
        return job.error();
    };
    CHECK(run(false) == "");
    CHECK(run(true) == "");
    CHECK(folder.count() == 3);
    const auto read = [](const std::filesystem::path& file) {
        const auto wav = formats::read_wav(formats::read_file(file).bytes);
        REQUIRE(wav.value);
        return wav.value->values;
    };
    const auto whole = read(folder.path / "song.wav");
    const auto first = read(files[0].path);
    const auto second = read(files[1].path);
    REQUIRE(first.size() == whole.size());
    REQUIRE(second.size() == whole.size());
    float difference = 0.0F;
    float loudest_first = 0.0F;
    float loudest_second = 0.0F;
    for (std::size_t i = 0; i < whole.size(); ++i) {
        difference = std::max(difference, std::fabs(first[i] + second[i] - whole[i]));
        loudest_first = std::max(loudest_first, std::fabs(first[i]));
        loudest_second = std::max(loudest_second, std::fabs(second[i]));
    }
    CHECK(difference < 1e-6F); // Only the rounding of the sums.
    CHECK(loudest_first > 0.01F);
    CHECK(loudest_second > 0.01F);

    // Nobody was asked about these files, so they aren't replaced.
    std::filesystem::remove(files[0].path);
    CHECK(run(true).find("exists already") != std::string::npos);
    CHECK(folder.count() == 2);
    CHECK(read(files[1].path) == second);
    CHECK(editor::export_files({}, "song.wav", true).empty());
}

TEST_CASE("names from files become safe file names") {
    const auto name = [](std::string text) {
        return editor::to_utf8(editor::file_name(std::move(text), "module"));
    };
    CHECK(name("Kicker 2") == "Kicker 2");
    CHECK(name("../a\\b\n") == "___a_b_");
    CHECK(name("") == "module");
    CHECK(name("\xFF") == "module");
    CHECK(name(std::string(63, 'a') + "\u00F6") == std::string(63, 'a'));
}

TEST_CASE("MIDI messages are chosen and changed by the settings") {
    using Bytes = std::array<std::uint8_t, 3>;
    editor::MidiSettings settings;
    const auto filter = [&](const char* port, Bytes bytes, std::uint8_t size = 3) {
        const auto result = settings.filter(port, {bytes, size});
        return result ? result->bytes : Bytes{};
    };
    CHECK(settings.listens_to("Any"));
    CHECK(filter("Any", {0x95, 60, 7}) == Bytes{0x95, 60, 7});
    CHECK(filter("Any", {0xF8, 0, 0}, 1) == Bytes{});
    CHECK(filter("Any", {0x90, 60, 7}, 0) == Bytes{});

    settings.sync_port = "Clock";
    CHECK(filter("Any", {0xF8, 0, 0}, 1) == Bytes{});
    CHECK(filter("Clock", {0xF8, 0, 0}, 1) == Bytes{0xF8, 0, 0});
    CHECK(filter("Clock", {0xF2, 1, 2}) == Bytes{0xF2, 1, 2});
    CHECK(filter("Clock", {0xFE, 0, 0}, 1) == Bytes{}); // Nothing here needs it.
    settings.every_device = false;
    CHECK(settings.listens_to("Clock"));
    CHECK(filter("Clock", {0x90, 60, 7}) == Bytes{}); // Its notes aren't wanted.
    settings = {};

    settings.note_channel = 2; // Not for the filter: other modules may play the rest.
    settings.ignore_velocity = true;
    settings.set_octaves(1);
    CHECK(filter("Any", {0x90, 60, 7}) == Bytes{0x90, 72, 127});
    CHECK(filter("Any", {0x91, 60, 7}) == Bytes{0x91, 72, 127});
    CHECK(filter("Any", {0x91, 60, 0}) == Bytes{0x91, 72, 0}); // Still the end of the note.
    CHECK(filter("Any", {0x81, 60, 7}) == Bytes{0x81, 72, 7});
    CHECK(filter("Any", {0x91, 116, 7}) == Bytes{});
    CHECK(filter("Any", {0x91, 200, 7}) == Bytes{});
    CHECK(filter("Any", {0xB0, 60, 7}) == Bytes{0xB0, 60, 7}); // Controllers have their own.
    settings.set_octaves(-99);
    CHECK(settings.octaves == -editor::MidiSettings::max_octaves);
    CHECK(filter("Any", {0x91, 59, 7}) == Bytes{});

    settings = {};
    settings.every_device = false;
    CHECK_FALSE(settings.listens_to(""));
    settings.devices[0] = {"Keys", 3};
    settings.devices[2] = {"Keys", 5};
    settings.devices[3] = {"Pads", editor::MidiSettings::any_channel};
    CHECK(settings.listens_to("Keys"));
    CHECK_FALSE(settings.listens_to("Any"));
    CHECK(filter("Any", {0x92, 60, 7}) == Bytes{});
    CHECK(filter("Keys", {0x92, 60, 7}) == Bytes{0x92, 60, 7});
    CHECK(filter("Keys", {0xB4, 1, 7}) == Bytes{0xB4, 1, 7});
    CHECK(filter("Keys", {0xB3, 1, 7}) == Bytes{});
    CHECK(filter("Pads", {0xB3, 1, 7}) == Bytes{0xB3, 1, 7});
}

TEST_CASE("an export of a song that repeats for ever plays it once") {
    const tests::TemporaryFolder folder;
    const auto file = folder.path / "song.wav";
    auto song = editor::make_project();
    song.modules.emplace_back(tests::make_generator({128, 0, 128, 0, 0}));
    song.modules[0]->inputs = {static_cast<std::int32_t>(song.modules.size() - 1)};
    auto pattern = tests::make_pattern(2, 4);
    tests::cell(pattern, 0, 0) = tests::note(60, static_cast<int>(song.modules.size() - 1));
    tests::cell(pattern, 1, 2) = tests::effect(0x31, 0);
    song.patterns.clear();
    tests::place(song, std::move(pattern), 0);
    {
        const editor::Export job(std::make_shared<const core::Project>(song), file,
                                 {.sample_rate = 8000, .tail_seconds = 0.5});
        wait(job);
        CHECK(job.error() == "");
    }
    const auto wav = formats::read_wav(formats::read_file(file).bytes);
    REQUIRE(wav.value);
    CHECK(wav.value->frames() == 3 * 960 + 4000);
    const auto loudest = [&](std::size_t first, std::size_t last) {
        float result = 0.0F;
        for (auto i = first * 2; i < last * 2; ++i) {
            result = std::max(result, std::fabs(wav.value->values[i]));
        }
        return result;
    };
    CHECK(loudest(0, 3 * 960) > 0.1F);
    CHECK(loudest(3 * 960 + 1000, 3 * 960 + 4000) == 0.0F);
}

TEST_CASE("unsaved changes are copied and can be recovered") {
    const tests::TemporaryFolder folder;
    const auto song = std::make_shared<const core::Project>(editor::make_project());
    const auto start = editor::Autosave::Clock::time_point() + 1h;
    std::filesystem::path left;
    {
        editor::Autosave autosave(folder.path / "autosave", 60s);
        CHECK(autosave.leftovers().empty());
        CHECK(autosave.update(song, 0, false, start) == "");
        CHECK(autosave.update(song, 1, true, start) == "");
        CHECK(autosave.update(song, 1, true, start + 59s) == "");
        CHECK_FALSE(std::filesystem::exists(autosave.file()));
        CHECK(autosave.update(song, 1, true, start + 60s) == "");
        left = autosave.file();
    } // As if it had crashed. The destructor waits for the copy.
    CHECK(std::filesystem::exists(left));

    editor::Autosave next(folder.path / "autosave", 0s);
    CHECK(next.leftovers() == std::vector{left});
    editor::Document document;
    CHECK(document.recover(left).error == "");
    CHECK((document.project() == *song));

    CHECK(next.update(song, 1, true, start) == "");
    next.discard();
    CHECK_FALSE(std::filesystem::exists(next.file()));
    CHECK(next.leftovers().size() == 1); // Others are left alone.
}

TEST_CASE("a controller's value in patterns sets it to the same value") {
    for (const auto& type : editor::module_types()) {
        for (const auto& info : type.controllers) {
            CAPTURE(info.id);
            const auto range = std::int64_t{info.max} - info.min;
            const auto step = std::max<std::int64_t>(range / 97, 1);
            for (std::int64_t value = info.min; value <= info.max; value += step) {
                const auto written = editor::pattern_value(info, static_cast<std::int32_t>(value));
                // Finer ranges than that of patterns can't be met exactly.
                const auto error = std::abs(info.from_automation(written) - value);
                CHECK(error <= range / modules::automation_max);
            }
        }
    }
}

TEST_CASE("modules choose the MIDI notes that they play") {
    using When = core::MidiNotes::When;
    core::Project song;
    song.modules.emplace_back(tests::make_output({}));
    for (int i = 0; i < 12; ++i) {
        song.modules.emplace_back(tests::make_synth("Generator", {}));
    }
    song.modules[4].reset();
    const auto players = [&](std::size_t selected, std::size_t channel, std::uint8_t only = 0) {
        std::vector<std::uint32_t> slots;
        const auto map = editor::midi_map(song, selected, only); // Channels count from 1 here.
        for (const auto slot : map.note_modules.at(channel - 1)) {
            if (slot != engine::MidiMap::no_module) {
                slots.push_back(slot);
            }
        }
        return slots;
    };
    using Slots = std::vector<std::uint32_t>;
    CHECK(players(1, 16) == Slots{1});
    CHECK(players(0, 1) == Slots{}); // The output plays nothing.
    CHECK(players(4, 1) == Slots{});
    CHECK(players(99, 1) == Slots{});
    song.modules[2]->midi_notes = {When::always, 3};
    song.modules[5]->midi_notes.when = When::always;
    CHECK(players(1, 3) == Slots{1, 2, 5});
    CHECK(players(1, 4) == Slots{1, 5});
    CHECK(players(2, 3) == Slots{2, 5}); // Once, also if it is selected.
    CHECK(players(2, 4) == Slots{5});
    // The settings keep the selected module to a channel, but not the others.
    CHECK(players(1, 3, 4) == Slots{2, 5});
    CHECK(players(1, 4, 4) == Slots{1, 5});
    CHECK(players(2, 3, 4) == Slots{2, 5});
    song.modules[1]->midi_notes = {When::selected, 7};
    CHECK(players(1, 7) == Slots{1, 5});
    CHECK(players(1, 3) == Slots{2, 5});
    song.modules[1]->midi_notes = {When::never, 7};
    CHECK(players(1, 7) == Slots{5});
    // The selected one has a place even if there are too many.
    for (std::size_t slot = 1; slot < 12; ++slot) {
        if (song.modules[slot]) {
            song.modules[slot]->midi_notes = {When::always, 0};
        }
    }
    CHECK(players(12, 1).size() == engine::MidiMap::max_layers);
    CHECK(players(12, 1).front() == 12);
}

TEST_CASE("MIDI controllers are assigned to controllers of modules") {
    const auto& type = *editor::find_module_type("Generator");
    auto song = editor::make_project();
    auto& module = *song.modules[1];
    const auto& volume = type.controllers[0];
    REQUIRE(editor::takes_midi(volume));
    CHECK(editor::midi_control(module, 1) == nullptr);
    CHECK_FALSE(editor::set_midi_control(module, {}));
    CHECK_FALSE(editor::set_midi_control(module, {1, 17, 0, 0, 1}));
    CHECK_FALSE(editor::set_midi_control(module, {1, 0, 120, 0, 1}));
    CHECK(editor::set_midi_control(module, editor::make_midi_control(volume, 3, 7)));
    CHECK(editor::set_midi_control(module, {4, 0, 7, 5, 6}));
    CHECK(editor::set_midi_control(module, {4, 0, 7, 100, 0})); // Replaces the one before.
    CHECK(module.midi_controls.size() == 2);

    const auto map = editor::midi_map(song, 1);
    CHECK(map.note_modules[15][0] == 1);
    REQUIRE(map.controllers.size() == 2);
    const auto& first = map.controllers[0];
    CHECK(first.module == 1);
    CHECK_FALSE(first.value_for(0, 7, 1)); // Channel 3 is number 2 in messages.
    CHECK_FALSE(first.value_for(2, 8, 1));
    CHECK(volume.from_automation(first.value_for(2, 7, 0).value_or(9999)) == volume.min);
    CHECK(volume.from_automation(first.value_for(2, 7, 127).value_or(0)) == volume.max);
    CHECK(map.controllers[1].value_for(9, 7, 0) == 100);
    CHECK(map.controllers[1].value_for(9, 7, 127) == 0);

    CHECK(editor::remove_midi_control(module, 1));
    CHECK_FALSE(editor::remove_midi_control(module, 1));
    CHECK(module.midi_controls.size() == 1);

    // Imported songs give the whole range of patterns to lists too, which take values as they are.
    REQUIRE(type.controllers[1].id == "waveform");
    CHECK(editor::set_midi_control(module, {2, 0, 7, 0, 0x8000}));
    const auto imported = editor::midi_map(song, 1);
    REQUIRE(imported.controllers.size() == 2);
    CHECK(imported.controllers[1].value_for(0, 7, 0) == 0);
    CHECK(imported.controllers[1].value_for(0, 7, 64) == 4);
    CHECK(imported.controllers[1].value_for(0, 7, 127) == 8);

    // Every end of every controller can be reached.
    for (const auto& other : editor::module_types()) {
        for (const auto& info : other.controllers) {
            if (editor::takes_midi(info)) {
                CAPTURE(info.id);
                const auto control = editor::make_midi_control(info, 0, 1);
                CHECK(info.from_automation(control.first) == info.min);
                CHECK(info.from_automation(control.last) == info.max);
            }
        }
    }
}

TEST_CASE("all controllers of a module are written and randomized") {
    for (const auto& type : editor::module_types()) {
        CAPTURE(type.descriptor->id);
        auto module = editor::make_module(type);
        const auto full = editor::module_type_of(module);
        REQUIRE(full);
        const auto before = module;
        const bool any = editor::randomize(module, *full, 5);
        auto again = before;
        CHECK(editor::randomize(again, *full, 5) == any);
        CHECK((again == module)); // The same for the same seed.
        CHECK(module.data == before.data);
        std::size_t listed = 0;
        for (const auto& info : full->controllers) {
            listed += editor::is_listed(info) && info.sunvox_number != 0 ? 1U : 0U;
            if (info.option.count == 0 && info.sunvox_number != 0) {
                CHECK(info.contains(module.controllers[info.sunvox_number - 1U]));
            }
            if (info.id == "volume") {
                CHECK(editor::controller_value(module, info) == info.initial);
            }
        }
        const auto controls = editor::controls_of(module, *full);
        REQUIRE(controls.size() == listed);
        for (const auto& control : controls) {
            const auto info = std::ranges::find(full->controllers, control.number,
                                                &modules::ControllerInfo::sunvox_number);
            CHECK(std::abs(info->from_automation(control.value) -
                           editor::controller_value(module, *info)) <=
                  (std::int64_t{info->max} - info->min) / modules::automation_max);
        }
    }
}

TEST_CASE("controllers that belong together form groups") {
    const auto groups = [](std::initializer_list<std::string_view> ids) {
        std::vector<modules::ControllerInfo> infos;
        for (const auto id : ids) {
            infos.emplace_back().id = id;
        }
        return editor::controller_groups(infos);
    };
    using Groups = std::vector<std::size_t>;
    CHECK(groups({}) == Groups{});
    CHECK(groups({"volume", "panning", "filter", "filter_type", "mode", "lfo_a", "lfo_b",
                  "eq_a"}) == Groups{0, 0, 1, 1, 2, 3, 3, 4});
    CHECK(groups({"a_1", "a_2", "b_1", "b_2"}) == Groups{0, 0, 1, 1});
}

TEST_CASE("the spectrum of a sound is shown") {
    constexpr std::size_t size = 2048;
    editor::Analyser analyser(size);
    std::vector<float> columns(48);
    const auto draw = [&](double hertz, double level, double rate) {
        std::vector<float> sound(size);
        for (std::size_t i = 0; i < size; ++i) {
            sound[i] = static_cast<float>(
                level * std::sin(2 * std::numbers::pi * hertz * static_cast<double>(i) / rate));
        }
        analyser.draw(sound, rate, columns);
        return static_cast<double>(std::ranges::max(columns));
    };
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
        for (const double hertz : {50.0, 440.0, 5000.0, 20000.0}) {
            CAPTURE(rate);
            CAPTURE(hertz);
            // The window hides at most 1.5 dB.
            CHECK(draw(hertz, 1.0, rate) == doctest::Approx(1.0).epsilon(0.03));
            const auto highest = std::ranges::max_element(columns) - columns.begin();
            CHECK(std::fabs(static_cast<double>(highest) + 0.5 -
                            editor::place_of_frequency(hertz) * 48) < 3);
            // 36 dB less is half the height.
            CHECK(draw(hertz, 0.01585, rate) == doctest::Approx(0.5).epsilon(0.05));
        }
    }
    // Nothing above half the sample rate, and nothing at all without a sound.
    CHECK(draw(1000, 1.0, 16000) > 0.9);
    CHECK(columns.back() == 0.0F);
    CHECK(draw(1000, 0.0, 44100) == 0.0);
    CHECK(draw(1000, 1.0, 44100) > 0.9);
    analyser.draw(std::vector<float>(size - 1, 1.0F), 44100, columns);
    CHECK(std::ranges::max(columns) == 0.0F);
    analyser.draw(std::vector<float>(size, 1.0F), 0, columns);
    CHECK(std::ranges::max(columns) == 0.0F);
    analyser.draw(std::vector<float>(size, std::numeric_limits<float>::infinity()), 44100, columns);
    CHECK(std::ranges::max(columns) == 0.0F);
    analyser.draw(std::vector<float>(size, 1.0F), 44100, {});
}

TEST_CASE("modules are found by number and by name") {
    auto song = editor::make_project(); // An output and a Generator.
    song.modules.resize(5);
    song.modules[3] = editor::make_module(*editor::find_module_type("Reverb"));
    song.modules[4] = editor::make_module(*editor::find_module_type("FM"));
    CHECK(editor::neighbour_module(song, 1, true, false) == 3);
    CHECK(editor::neighbour_module(song, 1, true, true) == 4);
    CHECK(editor::neighbour_module(song, 4, true, false) == 0);
    CHECK(editor::neighbour_module(song, 0, false, false) == 4);
    CHECK(editor::neighbour_module(song, 1, false, true) == 4);
    song.modules[4].reset();
    CHECK(editor::neighbour_module(song, 1, true, true) == 1);
    CHECK(editor::neighbour_module({}, 0, true, false) == 0);

    CHECK_FALSE(editor::unmute_all(song));
    song.modules[1]->flags |= core::Module::flag_mute | core::Module::flag_bypass;
    song.modules[3]->flags |= core::Module::flag_solo;
    CHECK(editor::unmute_all(song));
    CHECK((song.modules[1]->flags & core::Module::flag_mute) == 0);
    CHECK((song.modules[1]->flags & core::Module::flag_bypass) != 0);
    CHECK((song.modules[3]->flags & core::Module::flag_solo) == 0);

    CHECK(editor::wave_start(std::vector{0.0F, -1.0F, 1.0F, 1.0F, -1.0F, -1.0F, 1.0F}, 3) == 2);
    CHECK(editor::wave_start(std::vector{1.0F, 1.0F, 1.0F, 1.0F}, 3) == 1);
    CHECK(editor::wave_start(std::vector{-1.0F, 1.0F}, 3) == 0);
    CHECK(editor::wave_start({}, 3) == 0);

    CHECK(editor::contains_text("Analog Generator", "gEN"));
    CHECK(editor::contains_text("FM", ""));
    CHECK_FALSE(editor::contains_text("FM", "FMX"));
}
