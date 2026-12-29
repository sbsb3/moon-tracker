#include "engine/live_patterns.h"
#include "engine/sequencer.h"
#include "tests/song_writer.h"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <string>
#include <utility>
#include <vector>

using namespace tracker;
using namespace tracker::tests;
using modules::EventType;

namespace {

/// Writes events down as text, one string per tick.
class Recorder final : public engine::SequencerSink {
public:
    void send(std::size_t module, const modules::Event& event) noexcept override {
        const auto id = " #" + std::to_string(event.note);
        const auto to = "@" + std::to_string(module);
        switch (event.type) {
        case EventType::note_on:
            add("on" + to + id + " p" + std::to_string(event.value) + " v" +
                std::to_string(event.velocity));
            break;
        case EventType::note_off:
            add("off" + to + id);
            break;
        case EventType::pitch:
            add("pitch" + to + id + " p" + std::to_string(event.value));
            break;
        case EventType::velocity:
            add("velocity" + to + id + " v" + std::to_string(event.velocity));
            break;
        case EventType::sample_offset:
            add("offset" + to + id + " " + std::to_string(event.value));
            break;
        case EventType::relative_offset:
            add("part" + to + id + " " + std::to_string(event.value));
            break;
        case EventType::stop:
            add("stop" + to);
            break;
        default:
            add("unexpected");
            break;
        }
    }
    void send_to_all(const modules::Event& event) noexcept override {
        add(event.type == EventType::stop ? "stop all" : "all off");
    }
    void automate(std::size_t module, std::uint8_t controller, std::uint16_t value, bool voice,
                  modules::NoteId note) noexcept override {
        add("ctl" + std::to_string(controller) + "@" + std::to_string(module) + "=" +
            std::to_string(value) + (voice ? " #" + std::to_string(note) : ""));
    }
    void change_flags(std::size_t module, std::uint32_t set,
                      std::uint32_t reset) noexcept override {
        add("flags@" + std::to_string(module) + " +" + std::to_string(set) + " -" +
            std::to_string(reset));
    }

    std::string take() { return std::exchange(text_, {}); }

private:
    void add(const std::string& text) { text_ += (text_.empty() ? "" : "; ") + text; }

    std::string text_;
};

core::Project song_with(core::Pattern pattern, std::int32_t ticks_per_line = 1) {
    core::Project song;
    song.modules = {make_output({1, 2}), make_generator(), make_generator()};
    song.ticks_per_line = ticks_per_line;
    place(song, std::move(pattern), 0);
    return song;
}

std::vector<std::string> play(core::Project song, int ticks, bool loop = false) {
    engine::Sequencer sequencer(std::make_shared<const core::Project>(std::move(song)));
    sequencer.set_loop(loop);
    sequencer.start();
    Recorder recorder;
    std::vector<std::string> result;
    for (int i = 0; i < ticks; ++i) {
        sequencer.tick(recorder);
        result.push_back(recorder.take());
    }
    return result;
}

using Ticks = std::vector<std::string>;

} // namespace

TEST_CASE("the sequencer tracks the note of each track") {
    auto pattern = make_pattern(2, 5);
    cell(pattern, 0, 0) = note(1, 1);
    cell(pattern, 1, 0) = note(2, 2, 65);
    cell(pattern, 0, 1) = note(3, 2);
    cell(pattern, 1, 2) = note(core::NoteEvent::note_off, -1);
    cell(pattern, 1, 3) = note(core::NoteEvent::note_off, -1); // Already released.
    cell(pattern, 1, 4).velocity = 11;                         // Still reaches the note.
    CHECK(play(song_with(pattern), 7) == Ticks{"on@1 #1 p30720 v256; on@2 #2 p30464 v128",
                                               "off@1 #1; on@2 #3 p30208 v256", "off@2 #2", "",
                                               "velocity@2 #2 v20", "off@2 #3; all off", ""});
}

TEST_CASE("the sequencer ignores notes for missing modules and the output") {
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 0) = note(10, 0);
    cell(pattern, 0, 1) = note(10, 7);
    cell(pattern, 0, 2) = note(10, -1);
    cell(pattern, 0, 3) = control(1, 5, 60000);
    CHECK(play(song_with(pattern), 4) == Ticks{"", "", "", ""});
}

TEST_CASE("the sequencer applies a module's tuning") {
    auto pattern = make_pattern(1, 2);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 1) = note(61, 2);
    auto song = song_with(pattern);
    song.modules[1]->finetune = -56;
    song.modules[1]->relative_note = 2;
    song.modules[2]->relative_note = -2147483647 - 1;
    CHECK(play(song, 2) == Ticks{"on@1 #1 p14904 v256", "off@1 #1; on@2 #2 p30720 v256"});
}

TEST_CASE("pitch slides") {
    SUBCASE("up and down, remembering the speed") {
        auto pattern = make_pattern(1, 4);
        cell(pattern, 0, 0) = note(61, 1);
        cell(pattern, 0, 1) = effect(0x01, 0x10);
        cell(pattern, 0, 2) = effect(0x02, 0);
        CHECK(play(song_with(pattern, 2), 7) ==
              Ticks{"on@1 #1 p15360 v256", "", "pitch@1 #1 p15296", "pitch@1 #1 p15232",
                    "pitch@1 #1 p15296", "pitch@1 #1 p15360", ""});
    }
    SUBCASE("to a note, without passing it") {
        auto pattern = make_pattern(1, 3);
        cell(pattern, 0, 0) = note(61, 1);
        cell(pattern, 0, 1) = note(62, 1, 65);
        cell(pattern, 0, 1).effect = 0x03;
        cell(pattern, 0, 1).value = 0x28;
        CHECK(play(song_with(pattern, 2), 4) == Ticks{"on@1 #1 p15360 v256", "",
                                                      "velocity@1 #1 v128; pitch@1 #1 p15200",
                                                      "pitch@1 #1 p15104"});
    }
}

TEST_CASE("an arpeggio cycles through three notes and returns") {
    auto pattern = make_pattern(1, 2);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 0).effect = 0x08;
    cell(pattern, 0, 0).value = 0x0402;
    CHECK(play(song_with(pattern, 4), 6) == Ticks{"on@1 #1 p15360 v256; pitch@1 #1 p15360",
                                                  "pitch@1 #1 p14336", "pitch@1 #1 p14848",
                                                  "pitch@1 #1 p15360", "pitch@1 #1 p15360", ""});
}

TEST_CASE("velocity slides stop at the limits") {
    auto pattern = make_pattern(1, 3);
    cell(pattern, 0, 0) = note(61, 1, 126);
    cell(pattern, 0, 1) = effect(0x0A, 0x0400);
    cell(pattern, 0, 2) = effect(0x0A, 0x04FF); // The second byte wins.
    CHECK(play(song_with(pattern, 2), 6) == Ticks{"on@1 #1 p15360 v250", "", "velocity@1 #1 v254",
                                                  "velocity@1 #1 v256", "velocity@1 #1 v1",
                                                  "velocity@1 #1 v0"});
}

TEST_CASE("controllers go to the module or to the track's note") {
    auto pattern = make_pattern(1, 5);
    cell(pattern, 0, 0) = control(3, 7);
    cell(pattern, 0, 1) = control(3, 7, 2);
    cell(pattern, 0, 2) = note(1, 1);
    cell(pattern, 0, 2).controller = 4;
    cell(pattern, 0, 3) = control(3, 8);
    cell(pattern, 0, 4) = effect(0x09, 2);
    CHECK(play(song_with(pattern), 5) == Ticks{"", "ctl3@2=7", "on@1 #1 p30720 v256; ctl4@1=0 #1",
                                               "ctl3@1=8 #1", "offset@1 #1 512"});
}

TEST_CASE("the tempo effect sets ticks per line or BPM") {
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 0) = effect(0x0F, 3);
    cell(pattern, 0, 1) = effect(0x0F, 150);
    cell(pattern, 0, 2) = effect(0x0F, 0);
    engine::Sequencer sequencer(std::make_shared<const core::Project>(song_with(pattern, 6)));
    Recorder recorder;
    sequencer.start();
    CHECK(sequencer.ticks_per_line() == 6);
    sequencer.tick(recorder);
    CHECK(sequencer.ticks_per_line() == 3);
    CHECK(sequencer.bpm() == 125);
    for (int i = 0; i < 3; ++i) {
        sequencer.tick(recorder);
    }
    CHECK(sequencer.line() == 1);
    CHECK(sequencer.bpm() == 150);
    for (int i = 0; i < 3; ++i) {
        sequencer.tick(recorder);
    }
    CHECK(sequencer.ticks_per_line() == 1);
    // 3 ticks at 125 BPM (882 frames), 3 at 150 (735), and two lines of 1 tick.
    CHECK(sequencer.song_frames(44100) == 3 * 882 + 3 * 735 + 2 * 735);
}

TEST_CASE("patterns and clones play at their own positions") {
    auto pattern = make_pattern(1, 2);
    cell(pattern, 0, 0) = note(1, 1);
    cell(pattern, 0, 1) = note(2, 1);
    auto song = song_with(std::move(pattern));
    place_clone(song, 0, 1);
    place_clone(song, 0, -1);
    place_clone(song, 0, 5);
    place_clone(song, 77, 0); // Has no source.
    const Ticks once{"on@1 #1 p30464 v256; on@1 #2 p30720 v256",
                     "off@1 #1; off@1 #2; on@1 #3 p30464 v256; on@1 #4 p30720 v256",
                     "off@1 #3; off@1 #4; on@1 #5 p30464 v256",
                     "off@1 #5",
                     "",
                     "on@1 #6 p30720 v256",
                     "off@1 #6; on@1 #7 p30464 v256"};
    auto ended = once;
    ended.emplace_back("off@1 #7; all off");
    CHECK(play(song, 8) == ended);

    auto looped = once;
    looped.emplace_back("off@1 #7; on@1 #8 p30464 v256; on@1 #9 p30720 v256");
    CHECK(play(song, 8, true) == looped);
}

TEST_CASE("a new pattern forgets the speed of slides, but not on a supertrack") {
    auto first = make_pattern(1, 2);
    cell(first, 0, 0) = note(61, 1);
    cell(first, 0, 1) = effect(0x01, 0x10);
    auto second = make_pattern(1, 2);
    cell(second, 0, 0) = note(61, 1);
    cell(second, 0, 1) = effect(0x01, 0);
    auto song = song_with(std::move(first));
    place(song, std::move(second), 2);
    CHECK(play(song, 4).back() == "pitch@1 #2 p14336"); // Four semitones per tick.
    song.flags = core::Project::flag_supertracks;
    CHECK(play(song, 4).back() == "pitch@1 #2 p15296");
}

TEST_CASE("note commands reach every module") {
    auto pattern = make_pattern(1, 3);
    cell(pattern, 0, 0).note = 129;
    cell(pattern, 0, 1).note = 130;
    cell(pattern, 0, 2).note = 200;
    CHECK(play(song_with(pattern), 3) == Ticks{"all off", "stop all", ""});
}

core::NoteEvent with_effect(core::NoteEvent event, int number, int value) {
    event.effect = static_cast<std::uint8_t>(number);
    event.value = static_cast<std::uint16_t>(value);
    return event;
}

core::NoteEvent set_pitch(int pitch, int module) {
    auto event = note(core::NoteEvent::set_pitch, module);
    event.value = static_cast<std::uint16_t>(pitch);
    return event;
}

core::NoteEvent for_previous(core::NoteEvent event) {
    event.note = core::NoteEvent::previous_track;
    return event;
}

// All of these were measured with SunVox 2.1.4.
TEST_CASE("set pitch plays a note of any pitch") {
    auto pattern = make_pattern(1, 8);
    cell(pattern, 0, 0) = set_pitch(15300, 1);
    cell(pattern, 0, 1) = with_effect(set_pitch(14000, 1), 0x03, 14000); // Slides there.
    cell(pattern, 0, 2) = set_pitch(12000, -1);                          // Needs a module.
    cell(pattern, 0, 2).velocity = 0x41;
    cell(pattern, 0, 3) = with_effect(set_pitch(12000, -1), 0x03, 12000); // Stays.
    cell(pattern, 0, 4) = effect(0x05, 0x100);
    cell(pattern, 0, 5) = set_pitch(0xFFFF, 1);
    cell(pattern, 0, 6) = with_effect(note(62, 1), 0x24, 0); // Transposes the other cell.
    cell(pattern, 0, 7) = set_pitch(12000, 9);
    auto song = song_with(pattern);
    CHECK(play(song, 8) == Ticks{"on@1 #1 p15300 v256", "pitch@1 #1 p14000", "velocity@1 #1 v128",
                                 "pitch@1 #1 p14000", "pitch@1 #1 p13744",
                                 "off@1 #1; on@1 #2 p30720 v256", "off@1 #2; on@1 #3 p15044 v256",
                                 ""});
    song.modules[1]->relative_note = 12;
    CHECK(play(song, 1) == Ticks{"on@1 #1 p12228 v256"});
}

TEST_CASE("previous track passes a cell on to the left") {
    auto pattern = make_pattern(3, 6);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 1, 0) = note(73, 2);
    cell(pattern, 1, 1) = for_previous(effect(0x05, 0x100));
    // The one in the middle passes on what comes from the right.
    cell(pattern, 1, 2) = for_previous(effect(0x05, 0x200));
    cell(pattern, 2, 2) = for_previous(effect(0x06, 0x100));
    cell(pattern, 2, 3) = for_previous(control(1, 0x1000, -1));
    cell(pattern, 0, 4) = for_previous(effect(0x05, 0x300)); // There is no track before.
    cell(pattern, 1, 4) = for_previous(effect(0x05, 0x300));
    cell(pattern, 1, 5) = for_previous(effect(0x1D, 0)); // Delays aren't passed on.
    cell(pattern, 1, 5).velocity = 0x41;
    cell(pattern, 2, 5) = for_previous(effect(0x50, 0));
    cell(pattern, 2, 5).velocity = 0x41;
    const auto ticks = play(song_with(pattern), 5);
    CHECK(ticks == Ticks{"on@1 #1 p15360 v256; on@2 #2 p12288 v256", "pitch@1 #1 p15104",
                         "pitch@1 #1 p14848; pitch@1 #1 p15616", "ctl1@2=4096 #2", ""});
}

TEST_CASE("one module can be stopped") {
    auto pattern = make_pattern(3, 4);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 1, 0) = note(61, 2);
    cell(pattern, 2, 1) = note(core::NoteEvent::stop_module, 1);
    cell(pattern, 0, 2) = effect(0x19, 1); // Its note is gone.
    cell(pattern, 1, 2) = note(core::NoteEvent::stop_module, -1);
    cell(pattern, 2, 2) = note(core::NoteEvent::stop_module, -1); // Nothing played there.
    CHECK(play(song_with(pattern, 2), 8) == Ticks{"on@1 #1 p15360 v256; on@2 #2 p15360 v256", "",
                                                  "stop@1", "", "stop@2", "", "", ""});
}

TEST_CASE("an empty song doesn't play") {
    engine::Sequencer sequencer(std::make_shared<const core::Project>());
    sequencer.start();
    CHECK_FALSE(sequencer.playing());
    CHECK(sequencer.song_frames(44100) == 0);
}

TEST_CASE("the sequencer limits what hostile songs can ask for") {
    SUBCASE("overlapping patterns") {
        auto song = song_with(make_pattern(1, 1));
        for (int i = 0; i < 300; ++i) {
            place_clone(song, 0, 0);
        }
        const engine::Sequencer sequencer(std::make_shared<const core::Project>(song));
        CHECK(sequencer.dropped_patterns() == 45);
        play(song, 3, true);
    }
    SUBCASE("tracks") {
        core::Pattern wide;
        wide.tracks = 1U << 19U;
        wide.lines = 1;
        auto song = song_with(wide);
        place_clone(song, 0, 5);
        place_clone(song, 0, 10);
        const engine::Sequencer sequencer(std::make_shared<const core::Project>(song));
        CHECK(sequencer.dropped_patterns() == 1);
    }
    SUBCASE("tempo and length") {
        auto pattern = make_pattern(1, 4);
        cell(pattern, 0, 0) = effect(0x0F, 0xFFFF);
        auto song = song_with(std::move(pattern));
        song.bpm = -5;
        song.ticks_per_line = 2147483647;
        song.patterns[0].x = 2147483647;
        const engine::Sequencer sequencer(std::make_shared<const core::Project>(song));
        CHECK(sequencer.bpm() == 1);
        CHECK(sequencer.ticks_per_line() == 255);
        CHECK(sequencer.song_frames(192000) > 1);
        CHECK(sequencer.song_lines() == std::int64_t{2147483647} + 4);
    }
}

TEST_CASE("tick lengths are rounded like the original's") {
    CHECK(engine::tick_length(44100, 125) == 882 * 256);
    CHECK(engine::tick_length(44100, 140) == 201600);
    CHECK(engine::tick_length(48000, 127) == 241889);
    CHECK(engine::tick_length(8000, 65535) == 256);
}

namespace {

/// Lines that the sequencer passes, with a tick each.
std::vector<std::int64_t> lines_of(core::Project song, int ticks) {
    engine::Sequencer sequencer(std::make_shared<const core::Project>(std::move(song)));
    Recorder recorder;
    sequencer.start();
    std::vector<std::int64_t> lines;
    for (int i = 0; i < ticks; ++i) {
        sequencer.tick(recorder);
        lines.push_back(sequencer.playing() ? sequencer.line() : -1);
    }
    return lines;
}

using Lines = std::vector<std::int64_t>;

} // namespace

TEST_CASE("vibrato goes down first, and the pitch stays where it ends") {
    auto pattern = make_pattern(1, 3);
    cell(pattern, 0, 0) = with_effect(note(61, 1), 0x04, 0x2040); // One period, one semitone.
    cell(pattern, 0, 1) = effect(0x04, 0);                        // The same again.
    CHECK(play(song_with(pattern, 4), 10) ==
          Ticks{"on@1 #1 p15360 v256; pitch@1 #1 p15360", "pitch@1 #1 p15616", "pitch@1 #1 p15360",
                "pitch@1 #1 p15106", "pitch@1 #1 p15360", "pitch@1 #1 p15616", "pitch@1 #1 p15360",
                "pitch@1 #1 p15106", "", ""});
}

TEST_CASE("pitch bends replace each other, but not slides") {
    auto pattern = make_pattern(1, 6);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 1) = effect(0x11, 0x10);
    cell(pattern, 0, 2) = effect(0x12, 0x20);
    cell(pattern, 0, 3) = effect(0x11, 0);
    cell(pattern, 0, 4) = effect(0x05, 0x100);
    cell(pattern, 0, 5) = effect(0x06, 0xFFFF);
    CHECK(play(song_with(pattern, 2), 12) ==
          Ticks{"on@1 #1 p15360 v256", "", "pitch@1 #1 p15296", "", "pitch@1 #1 p15424", "",
                "pitch@1 #1 p15296", "", "pitch@1 #1 p15040", "", "pitch@1 #1 p30720", ""});
}

TEST_CASE("a slide without a speed or a module number") {
    auto pattern = make_pattern(1, 6);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 1) = effect(0x01, 0); // The default: four semitones per tick.
    cell(pattern, 0, 2) = with_effect(note(90, -1), 0x03, 0x60); // Back to the note that played.
    cell(pattern, 0, 3) = effect(0x05, 0x200);
    cell(pattern, 0, 4) = effect(0x01, 0x20);
    cell(pattern, 0, 5) = with_effect(note(90, -1), 0x03, 0x4000); // With its bend. No speed.
    CHECK(play(song_with(pattern), 6) == Ticks{"on@1 #1 p15360 v256", "pitch@1 #1 p14336",
                                               "pitch@1 #1 p14720", "pitch@1 #1 p14208",
                                               "pitch@1 #1 p14080", "pitch@1 #1 p14080"});
}

TEST_CASE("a slide to a set pitch takes one line") {
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 1) = with_effect(set_pitch(14000, 1), 0x03, 14000); // Rounded down.
    cell(pattern, 0, 2) = with_effect(set_pitch(14000, 1), 0x03, 14000); // The rest.
    cell(pattern, 0, 3) = effect(0x02, 0);                               // As slow as that.
    CHECK(play(song_with(pattern, 3), 12) ==
          Ticks{"on@1 #1 p15360 v256", "", "", "pitch@1 #1 p14907", "pitch@1 #1 p14454",
                "pitch@1 #1 p14001", "pitch@1 #1 p14000", "pitch@1 #1 p14000", "pitch@1 #1 p14000",
                "pitch@1 #1 p14001", "pitch@1 #1 p14002", "pitch@1 #1 p14003"});
}

TEST_CASE("a slide can lead below the lowest note") {
    auto pattern = make_pattern(1, 5);
    cell(pattern, 0, 0) = note(1, 1);
    cell(pattern, 0, 1) = effect(0x02, 0x40);
    cell(pattern, 0, 2) = effect(0x01, 0x80);
    cell(pattern, 0, 3) = effect(0x12, 0x400); // Once: this one stops there.
    cell(pattern, 0, 4) = effect(0x01, 0x40);
    CHECK(play(song_with(pattern), 5) == Ticks{"on@1 #1 p30720 v256", "pitch@1 #1 p30720",
                                               "pitch@1 #1 p30464", "pitch@1 #1 p30720",
                                               "pitch@1 #1 p30464"});
}

TEST_CASE("a fine velocity slide happens once") {
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 3) = effect(0x1A, 0x0810); // Both ways, unlike 0A.
    cell(pattern, 0, 0) = note(61, 1, 65);
    cell(pattern, 0, 1) = effect(0x1A, 0x0400);
    cell(pattern, 0, 2) = effect(0x1A, 0x0008);
    CHECK(play(song_with(pattern, 2), 8) == Ticks{"on@1 #1 p15360 v128", "", "velocity@1 #1 v132",
                                                  "", "velocity@1 #1 v124", "",
                                                  "velocity@1 #1 v116", ""});
}

TEST_CASE("sample offsets can be relative") {
    auto pattern = make_pattern(1, 2);
    cell(pattern, 0, 0) = with_effect(note(61, 1), 0x07, 0x4000);
    cell(pattern, 0, 1) = effect(0x07, 0xFFFF);
    CHECK(play(song_with(pattern), 2) ==
          Ticks{"on@1 #1 p15360 v256; part@1 #1 16384", "part@1 #1 32768"});
}

TEST_CASE("effects change a module's flags and tuning") {
    auto pattern = make_pattern(1, 6);
    cell(pattern, 0, 0) = with_effect(core::NoteEvent{.module = 3}, 0x13, 0x0101);
    cell(pattern, 0, 1) = with_effect(core::NoteEvent{.module = 3}, 0x14, 0x0010);
    cell(pattern, 0, 2) = with_effect(core::NoteEvent{.module = 1}, 0x13, 0x0001); // The output.
    cell(pattern, 0, 3) = with_effect(note(61, 1), 0x15, 0x8201); // For the notes after it.
    cell(pattern, 0, 4) = with_effect(note(61, 1), 0x15, 0x0080);
    cell(pattern, 0, 5) = note(61, 1);
    CHECK(play(song_with(pattern), 6) ==
          Ticks{"flags@2 +16512 -0", "flags@2 +0 -256", "", "on@1 #1 p15360 v256",
                "off@1 #1; on@1 #2 p15104 v256", "off@1 #2; on@1 #3 p14848 v256"});
}

TEST_CASE("notes can be repeated, cut and silenced within a line") {
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 0) = with_effect(note(61, 1), 0x19, 2);
    cell(pattern, 0, 1) = effect(0x1C, 0x1001);
    cell(pattern, 0, 2) = effect(0x1C, 0x0002);
    cell(pattern, 0, 3) = effect(0x19, 1); // Nothing is held.
    CHECK(play(song_with(pattern, 5), 18) ==
          Ticks{"on@1 #1 p15360 v256", "", "off@1 #1; on@1 #2 p15360 v256", "",
                "off@1 #2; on@1 #3 p15360 v256", "", "velocity@1 #3 v0", "", "", "", "", "",
                "off@1 #3", "", "", "", "", ""});
}

TEST_CASE("cells can be delayed by ticks") {
    auto pattern = make_pattern(2, 3);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 1) = with_effect(note(62, 1), 0x1D, 2);
    cell(pattern, 1, 1) = with_effect(note(63, 1), 0x1D, 3); // Too late for this line.
    cell(pattern, 0, 2) = with_effect(note(128, -1), 0x1D, 1);
    CHECK(play(song_with(pattern, 3), 9) == Ticks{"on@1 #1 p15360 v256", "", "", "", "",
                                                  "off@1 #1; on@1 #2 p15104 v256", "", "off@1 #2",
                                                  ""});
}

TEST_CASE("cells can be delayed by parts of a line") {
    auto pattern = make_pattern(3, 1);
    cell(pattern, 0, 0) = with_effect(note(61, 1), 0x50, 0); // Half a line: tick 1, part 16.
    cell(pattern, 1, 0) = with_effect(note(62, 1), 0x41, 0); // Part 3.
    cell(pattern, 2, 0) = with_effect(note(63, 1), 0x40, 0);
    engine::Sequencer sequencer(std::make_shared<const core::Project>(song_with(pattern, 3)));
    Recorder recorder;
    sequencer.start();
    sequencer.tick(recorder);
    CHECK(recorder.take() == "on@1 #1 p14848 v256");
    CHECK(sequencer.next_delay() == 3);
    sequencer.play_delayed(recorder);
    CHECK(recorder.take() == "on@1 #2 p15104 v256");
    CHECK(sequencer.next_delay() == engine::Sequencer::tick_parts);
    sequencer.play_delayed(recorder);
    sequencer.tick(recorder);
    CHECK(recorder.take() == "");
    CHECK(sequencer.next_delay() == 16);
    sequencer.play_delayed(recorder);
    CHECK(recorder.take() == "on@1 #3 p15360 v256");
}

TEST_CASE("delays by parts of a line can round down to ticks") {
    // SunVox 2.1.4d did this with all 32 steps, at every speed from 1 to 31.
    for (const int speed : {1, 5, 6, 12, 31}) {
        for (int step = 0; step < 32; ++step) {
            auto pattern = make_pattern(1, 1);
            cell(pattern, 0, 0) = with_effect(note(61, 1), 0x40 + step, 0);
            auto song = song_with(pattern, speed);
            song.whole_tick_delays = true;
            engine::Sequencer sequencer(std::make_shared<const core::Project>(std::move(song)));
            Recorder recorder;
            sequencer.start();
            int found = -1;
            for (int tick = 0; tick < speed && found < 0; ++tick) {
                sequencer.tick(recorder);
                if (sequencer.next_delay() < engine::Sequencer::tick_parts) {
                    CHECK(sequencer.next_delay() == 0);
                    sequencer.play_delayed(recorder);
                }
                found = recorder.take().empty() ? -1 : tick;
            }
            CAPTURE(speed);
            CAPTURE(step);
            CHECK(found == speed * step / 32);
        }
    }
}

TEST_CASE("notes can be taken from elsewhere in the pattern") {
    auto pattern = make_pattern(2, 7);
    cell(pattern, 0, 0) = note(50, 1, 11);
    cell(pattern, 1, 0) = with_effect(core::NoteEvent{}, 0x26, 0); // Track 0.
    cell(pattern, 1, 1) = with_effect(note(63, 2, 21), 0x28, 0);   // Two semitones higher.
    cell(pattern, 0, 2) = with_effect(core::NoteEvent{}, 0x24, 0);
    cell(pattern, 0, 3) = with_effect(core::NoteEvent{}, 0x25, 0x0000);
    cell(pattern, 1, 4) = with_effect(core::NoteEvent{}, 0x29, 0x0101); // Empty.
    cell(pattern, 1, 5) = with_effect(note(61, 1), 0x24, 500);          // Doesn't exist.
    cell(pattern, 1, 6) = with_effect(core::NoteEvent{}, 0x27, 0x0101); // Itself: nothing.
    CHECK(play(song_with(pattern), 7) ==
          Ticks{"on@1 #1 p18176 v20; on@1 #2 p18176 v256", "off@1 #2; on@2 #3 p17664 v40",
                "off@1 #1; on@1 #4 p18176 v256", "off@1 #4; on@1 #5 p18176 v256", "", "", ""});
}

TEST_CASE("cells without a note have a probability too") {
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 1) = with_effect(core::NoteEvent{.velocity = 33}, 0x20, 0);
    cell(pattern, 0, 2) = with_effect(note(core::NoteEvent::note_off, -1), 0x20, 0);
    cell(pattern, 0, 3) = effect(0x21, 0x8000);
    const auto ticks = play(song_with(pattern), 4);
    CHECK(ticks[1] == "");
    CHECK(ticks[2] == "");
    CHECK(ticks[3].starts_with("velocity@1 #1 v"));
}

TEST_CASE("random effects stay within their range and depend on the seed") {
    constexpr std::uint32_t lines = 400;
    auto pattern = make_pattern(5, lines);
    for (std::uint32_t line = 0; line < lines; ++line) {
        cell(pattern, 0, line) = with_effect(note(61, 1), 0x20, 0x2000);
        cell(pattern, 1, line) = with_effect(control(1, 0, 1), 0x22, 100);
        cell(pattern, 2, line) = with_effect(control(2, 0, 1), 0x23, 0xFF80); // Either order.
        cell(pattern, 3, line) = with_effect(note(61, 1), 0x20, 0);           // Never.
        cell(pattern, 4, line) = with_effect(note(61, 2), 0x21, 0x8000);      // Always.
    }
    const auto listen = [&](std::uint32_t seed) {
        engine::Sequencer sequencer(std::make_shared<const core::Project>(song_with(pattern)),
                                    seed);
        struct Counter final : engine::SequencerSink {
            void send(std::size_t module, const modules::Event& event) noexcept override {
                if (event.type == EventType::note_on) {
                    ++notes[module];
                    CHECK(event.velocity >= 0);
                    CHECK(event.velocity <= modules::max_velocity);
                    velocities += module == 2 ? event.velocity : 0;
                }
            }
            void send_to_all(const modules::Event& /*event*/) noexcept override {}
            void automate(std::size_t /*module*/, std::uint8_t controller, std::uint16_t value,
                          bool /*voice*/, modules::NoteId /*note*/) noexcept override {
                CHECK(value >= (controller == 1 ? 0 : 0x4000));
                CHECK(value <= (controller == 1 ? 100 : 0x8000));
                values += value;
            }
            void change_flags(std::size_t /*module*/, std::uint32_t /*set*/,
                              std::uint32_t /*reset*/) noexcept override {}
            std::array<int, 3> notes{};
            int velocities = 0;
            std::int64_t values = 0;
        } counter;
        sequencer.start();
        for (std::uint32_t i = 0; i < lines; ++i) {
            sequencer.tick(counter);
        }
        CHECK(counter.notes[1] > 60); // 100 expected.
        CHECK(counter.notes[1] < 140);
        CHECK(counter.notes[2] == lines);
        CHECK(counter.velocities / static_cast<int>(lines) > 100);
        CHECK(counter.velocities / static_cast<int>(lines) < 156);
        return counter.values;
    };
    CHECK(listen(1) == listen(1));
    CHECK(listen(1) != listen(2));
}

TEST_CASE("jumps and stops change the order of the lines") {
    auto pattern = make_pattern(2, 8);
    SUBCASE("to a line of the song") {
        cell(pattern, 0, 1) = effect(0x31, 6);
        CHECK(lines_of(song_with(pattern), 5) == Lines{0, 1, 6, 7, -1});
    }
    SUBCASE("relative to the pattern") {
        cell(pattern, 0, 1) = effect(0x32, 1);
        cell(pattern, 1, 1) = effect(0x31, 4);
        cell(pattern, 0, 5) = effect(0x32, 2);
        cell(pattern, 1, 5) = effect(0x31, 1);
        auto song = song_with(pattern);
        song.patterns[0].x = 2;
        CHECK(lines_of(song, 9) == Lines{0, 1, 2, 3, 6, 7, 1, 2, 3});
    }
    SUBCASE("relative to the next line") {
        cell(pattern, 0, 1) = effect(0x32, 3);
        cell(pattern, 1, 1) = effect(0x31, 2);
        cell(pattern, 0, 5) = effect(0x32, 4);
        cell(pattern, 1, 5) = effect(0x31, 100);
        CHECK(lines_of(song_with(pattern), 7) == Lines{0, 1, 4, 5, 0, 1, 4});
    }
    SUBCASE("past the end") {
        cell(pattern, 0, 1) = effect(0x31, 0xFFFF);
        CHECK(lines_of(song_with(pattern), 3) == Lines{0, 1, -1});
    }
    SUBCASE("a stop") {
        cell(pattern, 0, 2) = effect(0x30, 0);
        CHECK(lines_of(song_with(pattern), 4) == Lines{0, 1, -1, -1});
    }
}

TEST_CASE("a jump ends all notes, and effects no longer reach them") {
    auto first = make_pattern(1, 4);
    cell(first, 0, 1) = note(61, 1);
    auto second = make_pattern(1, 2);
    cell(second, 0, 0) = note(63, 2);
    auto third = make_pattern(1, 1);
    cell(third, 0, 0) = effect(0x31, 0);
    auto song = song_with(std::move(first));
    place(song, std::move(second), 2);
    place(song, std::move(third), 2);
    CHECK(play(song, 5) == Ticks{"", "on@1 #1 p15360 v256", "on@2 #2 p14848 v256",
                                 "off@1 #1; off@2 #2", "on@1 #3 p15360 v256"});

    auto pattern = make_pattern(2, 8);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 0, 1) = effect(0x01, 0x10);
    cell(pattern, 1, 2) = effect(0x31, 5);
    cell(pattern, 0, 5) = effect(0x05, 0x100);
    cell(pattern, 0, 5).velocity = 33;
    cell(pattern, 0, 6) = note(61, 1);
    cell(pattern, 0, 7) = effect(0x01, 0); // The speed is forgotten.
    pattern.appearance = core::Pattern::flag_keep_notes;
    song = song_with(pattern);
    for (const bool supertracks : {false, true}) {
        song.flags = supertracks ? core::Project::flag_supertracks : 0;
        CHECK(play(song, 6) == Ticks{"on@1 #1 p15360 v256", "pitch@1 #1 p15296", "", "off@1 #1",
                                     "on@1 #2 p15360 v256", "pitch@1 #2 p14336"});
    }
}

TEST_CASE("a jump to the next line changes nothing") {
    auto pattern = make_pattern(2, 4);
    cell(pattern, 0, 0) = note(61, 1);
    cell(pattern, 1, 1) = effect(0x31, 2);
    cell(pattern, 0, 2) = effect(0x01, 0x10);
    CHECK(play(song_with(pattern), 4) == Ticks{"on@1 #1 p15360 v256", "", "pitch@1 #1 p15296", ""});
}

TEST_CASE("the song's length follows jumps, stops and BPM") {
    constexpr std::uint64_t line = 882; // At 125 BPM, with one tick.
    auto pattern = make_pattern(2, 8);
    const auto length = [&] {
        const engine::Sequencer sequencer(
            std::make_shared<const core::Project>(song_with(pattern)));
        const auto result = sequencer.song_length(44100);
        return std::pair(result.frames, result.repeats);
    };
    SUBCASE("a jump forwards") {
        cell(pattern, 0, 1) = effect(0x31, 6);
        CHECK(length() == std::pair(4 * line, false));
    }
    SUBCASE("a jump back repeats, whatever the tempo was at first") {
        cell(pattern, 0, 0) = effect(0x1F, 250);
        cell(pattern, 0, 5) = effect(0x31, 0);
        CHECK(length() == std::pair(6 * line / 2, true));
    }
    SUBCASE("an intro is played once") {
        cell(pattern, 0, 5) = effect(0x31, 3);
        CHECK(length() == std::pair(6 * line, true));
    }
    SUBCASE("lines that were jumped over are played later") {
        cell(pattern, 0, 1) = effect(0x31, 6); // 0, 1, 6, 7, then 3 to 7.
        cell(pattern, 0, 7) = effect(0x31, 3);
        CHECK(length() == std::pair(9 * line, true));
    }
    SUBCASE("a jump on every line") {
        for (std::uint32_t i = 0; i < 8; ++i) {
            cell(pattern, 0, i) = effect(0x31, static_cast<int>(i));
        }
        CHECK(length() == std::pair(line, true));
    }
    SUBCASE("a stop") {
        cell(pattern, 0, 5) = effect(0x30, 0);
        CHECK(length() == std::pair(5 * line, false));
    }
    SUBCASE("a time grid isn't a tempo") {
        cell(pattern, 0, 0) = effect(0x0F, 0xF004);
        cell(pattern, 0, 1) = effect(0x0F, 0xF110);
        CHECK(length() == std::pair(8 * line, false));
    }
}

TEST_CASE("slides can leave out the first tick") {
    auto pattern = make_pattern(2, 2);
    cell(pattern, 1, 0) = effect(0x34, 0x0300);
    cell(pattern, 0, 0) = with_effect(note(61, 1), 0x01, 0x10);
    cell(pattern, 1, 1) = effect(0x34, 0x0001); // Velocity slides still do.
    cell(pattern, 0, 1) = effect(0x0A, 0x0001);
    CHECK(play(song_with(pattern, 2), 4) ==
          Ticks{"on@1 #1 p15360 v256", "pitch@1 #1 p15296", "", "velocity@1 #1 v255"});
}

TEST_CASE("an edit of a delayed or tuned song keeps what is due") {
    auto pattern = make_pattern(1, 4);
    cell(pattern, 0, 0) = with_effect(core::NoteEvent{.module = 2}, 0x15, 0x8100);
    cell(pattern, 0, 1) = with_effect(note(61, 1), 0x50, 0);
    auto song = song_with(pattern, 3);
    engine::Sequencer first(std::make_shared<const core::Project>(song));
    Recorder recorder;
    first.start();
    for (int i = 0; i < 4; ++i) {
        first.tick(recorder);
    }
    song.name = "Renamed";
    engine::Sequencer second(std::make_shared<const core::Project>(song));
    second.continue_from(first, recorder);
    CHECK(second.next_delay() == engine::Sequencer::tick_parts);
    second.tick(recorder);
    CHECK(second.next_delay() == 16);
    song.modules[1]->relative_note = 3;
    engine::Sequencer third(std::make_shared<const core::Project>(song));
    third.continue_from(second, recorder);
    CHECK(third.next_delay() == 16);
    CHECK(second.pitch_of(1, {.note = 61}) == 15360 - 256);
    third.play_delayed(recorder);
    CHECK(recorder.take() == "on@1 #1 p14592 v256");

    song.patterns[0].x = 100; // Nothing may be left of the line.
    engine::Sequencer fourth(std::make_shared<const core::Project>(song));
    fourth.continue_from(second, recorder);
    CHECK(fourth.next_delay() == engine::Sequencer::tick_parts);
}

namespace {

/// A pattern of one track with these cells, one per line.
core::Pattern column(const std::vector<core::NoteEvent>& cells, bool keeps_notes = false) {
    auto pattern = make_pattern(1, static_cast<std::uint32_t>(cells.size()));
    pattern.events = cells;
    pattern.appearance = keeps_notes ? core::Pattern::flag_keep_notes : 0;
    return pattern;
}

core::Project shared_tracks(int ticks_per_line = 1) {
    core::Project song;
    song.modules = {make_output({1, 2}), make_generator(), make_generator()};
    song.ticks_per_line = ticks_per_line;
    song.flags = core::Project::flag_supertracks;
    return song;
}

const core::NoteEvent empty_cell;
const core::NoteEvent off = note(core::NoteEvent::note_off, -1);

} // namespace

TEST_CASE("patterns on a supertrack share their notes") {
    auto song = shared_tracks();
    place_in_row(song, column({note(1, 1), empty_cell, empty_cell, empty_cell}), 0, 0);
    place_in_row(song, column({effect(0x01, 0x10), off}), 1, 0);
    SUBCASE("on the same one") {
        CHECK(play(song, 4) == Ticks{"on@1 #1 p30720 v256", "pitch@1 #1 p30656", "off@1 #1", ""});
    }
    SUBCASE("not on another") {
        song.patterns[1].y = 32;
        CHECK(play(song, 5) == Ticks{"on@1 #1 p30720 v256", "", "", "", "off@1 #1; all off"});
    }
    SUBCASE("not in classic mode") {
        song.flags = 0;
        CHECK(play(song, 5) == Ticks{"on@1 #1 p30720 v256", "", "", "", "off@1 #1; all off"});
    }
}

TEST_CASE("a pattern ends the notes that it began, unless it keeps them") {
    auto song = shared_tracks();
    bool keeps = false;
    SUBCASE("ends") {}
    SUBCASE("keeps") { keeps = true; }
    place_in_row(song, column({note(1, 1), empty_cell}, keeps), 0, 0);
    place_in_row(song, column({empty_cell, empty_cell, empty_cell, off, empty_cell}), 1, 0);
    CHECK(play(song, 6) == (keeps ? Ticks{"on@1 #1 p30720 v256", "", "", "", "off@1 #1", ""}
                                  : Ticks{"on@1 #1 p30720 v256", "", "off@1 #1", "", "", ""}));
    song.flags = 0; // The option belongs to supertracks.
    CHECK(play(song, 3)[2] == "off@1 #1");
}

TEST_CASE("a pattern ends the note that replaced its own") {
    auto song = shared_tracks();
    const auto cut = effect(0x1C, 0);
    std::vector<core::NoteEvent> first{note(1, 1), empty_cell, empty_cell};
    std::vector<core::NoteEvent> second{empty_cell, note(2, 2), empty_cell, empty_cell};
    std::string at_end = "off@2 #2";
    std::string at_last = "all off";
    SUBCASE("unless it had none") { first[0] = {}; }
    SUBCASE("unless it ended its own before") { first[1] = off; }
    SUBCASE("unless it cut its own before") { first[1] = cut; }
    SUBCASE("even if the other one ended its own") { second[0] = off; }
    SUBCASE("even if the two overlap") { second[0] = note(3, 1); }
    const bool still_owns = first[0].note != 0 && first[1].note == 0 && first[1].effect == 0;
    if (!still_owns) {
        at_end = "";
        at_last = "off@2 #2; all off";
    }
    place_in_row(song, column(first), 0, 0);
    place_in_row(song, column(second), 1, 0);
    const auto ticks = play(song, 6);
    CHECK(ticks[2].find("on@2 #") != std::string::npos);
    const auto number = second[0].note == 3 ? "3" : first[0].note == 0 ? "1" : "2";
    const auto renamed = [&](std::string text) {
        if (const auto place = text.find('#'); place != std::string::npos) {
            text.replace(place + 1, 1, number);
        }
        return text;
    };
    CHECK(ticks[3] == renamed(at_end));
    CHECK(ticks[5] == renamed(at_last));
}

TEST_CASE("kept notes end with the song, also when it repeats") {
    auto song = shared_tracks();
    place_in_row(song, column({note(1, 1)}, true), 0, 0);
    place_in_row(song, column({empty_cell, empty_cell}), 0, 1);
    CHECK(play(song, 3) == Ticks{"on@1 #1 p30720 v256", "", "off@1 #1; all off"});
    CHECK(play(song, 3, true) == Ticks{"on@1 #1 p30720 v256", "", "off@1 #1; on@1 #2 p30720 v256"});
}

TEST_CASE("a kept note goes back to its pitch after an arpeggio") {
    auto song = shared_tracks(3);
    auto first = note(13, 1);
    first.effect = 0x08;
    first.value = 0x0102;
    place_in_row(song, column({first}, true), 0, 0);
    place_in_row(song, column({empty_cell, empty_cell, empty_cell}), 0, 1);
    const auto ticks = play(song, 6);
    CHECK(ticks[2] == "pitch@1 #1 p27136");
    CHECK(ticks[3] == "pitch@1 #1 p27648");
    CHECK(ticks[4] == "");
}

TEST_CASE("delayed cells of overlapping patterns all play") {
    auto song = shared_tracks(4);
    auto first = note(1, 1);
    first.effect = 0x1D;
    first.value = 1;
    auto second = note(2, 2);
    second.effect = 0x1D;
    second.value = 3;
    place_in_row(song, column({first}), 0, 0);
    place_in_row(song, column({second}), 0, 0);
    CHECK(play(song, 4) == Ticks{"", "on@1 #1 p30720 v256", "", "off@1 #1; on@2 #2 p30464 v256"});
}

TEST_CASE("rows beyond the first and the last supertrack share these") {
    const auto shares = [](int one, int other) {
        auto song = shared_tracks();
        place_in_row(song, column({note(1, 1), empty_cell, empty_cell}), 0, one);
        place_in_row(song, column({effect(0x01, 0x10)}), 1, other);
        return play(song, 2)[1] == "pitch@1 #1 p30656";
    };
    CHECK(shares(-5, 0));
    CHECK_FALSE(shares(0, 1));
    CHECK_FALSE(shares(62, 63));
    CHECK(shares(63, 64));
    CHECK(shares(100, 5000));
}

TEST_CASE("an edit keeps the notes of supertracks that still have their pattern") {
    auto song = shared_tracks();
    const auto cells = std::vector<core::NoteEvent>{note(1, 1), empty_cell};
    place_in_row(song, column(cells, true), 0, 0);
    place_in_row(song, column(std::vector<core::NoteEvent>(8)), 0, 1);
    const auto edited = [&](int ticks, auto change) {
        engine::Sequencer before(std::make_shared<const core::Project>(song));
        Recorder recorder;
        before.start();
        for (int i = 0; i < ticks; ++i) {
            before.tick(recorder);
        }
        recorder.take();
        auto next = song;
        change(next);
        engine::Sequencer after(std::make_shared<const core::Project>(next));
        after.continue_from(before, recorder);
        auto text = recorder.take();
        while (after.playing()) {
            after.tick(recorder);
        }
        return text + " | " + recorder.take();
    };
    const auto pattern_of = [](core::Project& next) -> core::Pattern& {
        return std::get<core::Pattern>(next.patterns[0].content);
    };
    for (const int ticks : {1, 4}) { // While the pattern plays, and after its end.
        CAPTURE(ticks);
        CHECK(edited(ticks, [](auto&) {}) == " | off@1 #1; all off");
        CHECK(edited(ticks, [](auto& next) {
                  place_in_row(next, column({empty_cell}), 0, -3); // Moves all the others.
                  std::swap(next.patterns[1], next.patterns[2]);
              }) == " | off@1 #1; all off");
        CHECK(edited(ticks, [](auto& next) { next.patterns[0] = {}; }) == "off@1 #1 | all off");
        CHECK(edited(ticks, [](auto& next) { next.patterns[0].y = 32; }) == "off@1 #1 | all off");
        CHECK(edited(ticks, [](auto& next) { next.flags = 0; }) == "off@1 #1 | all off");
    }
    const auto without = [&](core::Project& next) { pattern_of(next).appearance = 0; };
    CHECK(edited(1, without) == " | off@1 #1; all off");
    CHECK(edited(4, without) == "off@1 #1 | all off");
}

TEST_CASE("muted patterns are silent, and solo ones play alone") {
    using core::PatternSlot;
    constexpr auto mute = PatternSlot::flag_mute;
    constexpr auto solo = PatternSlot::flag_solo;
    // As measured with SunVox 2.1.4d: a pattern on each of three lines, and which of them play.
    struct Case {
        std::array<std::uint32_t, 3> flags;
        std::string played;
    };
    const std::vector<Case> cases{{{0, 0, 0}, "123"},        {{mute, 0, 0}, "23"},
                                  {{solo, 0, 0}, "1"},       {{solo, solo, 0}, "12"},
                                  {{mute | solo, 0, 0}, ""}, {{mute | solo, solo, 0}, "2"},
                                  {{0, mute, solo}, "3"},    {{mute, mute, mute}, ""}};
    for (const bool supertracks : {false, true}) {
        for (const auto& [flags, played] : cases) {
            core::Project song = song_with(make_pattern(1, 3));
            song.patterns.clear();
            song.flags = supertracks ? core::Project::flag_supertracks : 0;
            for (std::uint32_t i = 0; i < 3; ++i) {
                auto pattern = make_pattern(1, 3);
                cell(pattern, 0, i) = note(60, 1);
                place(song, std::move(pattern), 0);
                song.patterns.back().y = static_cast<std::int32_t>(i) * 32;
                song.patterns.back().flags = flags[i];
            }
            const auto ticks = play(song, 4);
            std::string heard;
            for (std::size_t i = 0; i < 3; ++i) {
                if (ticks[i].find("on@1") != std::string::npos) {
                    heard += std::to_string(i + 1);
                }
            }
            CAPTURE(supertracks);
            CHECK(heard == played);
            CHECK(ticks[3].find("all off") != std::string::npos); // It lasts as long as ever.
        }
    }

    auto song = song_with(make_pattern(1, 8));
    auto fast = make_pattern(1, 16);
    cell(fast, 0, 0) = effect(0x0F, 12);
    place(song, fast, 0);
    song.patterns.back().flags = mute;
    const engine::Sequencer sequencer(std::make_shared<const core::Project>(song));
    CHECK(sequencer.song_lines() == 16);
    const auto length = sequencer.song_length(48000).frames;
    song.patterns.back().flags = 0;
    const engine::Sequencer slower(std::make_shared<const core::Project>(song));
    CHECK(slower.song_length(48000).frames > length * 11); // Its effects are ignored too.
}

TEST_CASE("a song repeats from its restart line") {
    auto pattern = make_pattern(1, 4);
    for (std::uint32_t i = 0; i < 4; ++i) {
        cell(pattern, 0, i) = note(60 + static_cast<int>(i), 1);
    }
    auto song = song_with(pattern);
    const auto lines = [&](std::int32_t restart) {
        song.restart_line = restart;
        engine::Sequencer sequencer(std::make_shared<const core::Project>(song));
        sequencer.set_loop(true);
        sequencer.start();
        Recorder recorder;
        std::string result;
        for (int i = 0; i < 8; ++i) {
            sequencer.tick(recorder);
            result += std::to_string(sequencer.line());
        }
        return result;
    };
    CHECK(lines(0) == "01230123");
    CHECK(lines(2) == "01232323");
    CHECK(lines(3) == "01233333");
    CHECK(lines(4) == "01230123"); // Outside of the song.
    CHECK(lines(-4) == "01230123");
}

TEST_CASE("one pattern plays alone and another one follows it") {
    core::Project song = song_with(make_pattern(1, 3));
    song.patterns.clear();
    for (const std::int32_t start : {-10, 2, 3}) {
        auto pattern = make_pattern(1, 3);
        cell(pattern, 0, 0) = note(60, 1);
        cell(pattern, 0, 2).effect = start == 3 ? 0x31 : 0; // Jumps out, to the first line.
        place(song, std::move(pattern), start);
    }
    song.patterns[1].flags = core::PatternSlot::flag_mute;
    engine::Sequencer sequencer(std::make_shared<const core::Project>(song));
    Recorder recorder;
    const auto lines = [&](int ticks) {
        std::vector<std::int64_t> result;
        for (int i = 0; i < ticks; ++i) {
            sequencer.tick(recorder);
            result.push_back(sequencer.line());
        }
        return result;
    };
    sequencer.start_pattern(0); // Before the song begins, where nothing plays otherwise.
    CHECK(sequencer.first_line() == -10);
    CHECK(lines(5) == Lines{-10, -9, -8, -10, -9});
    CHECK(recorder.take() == "on@1 #1 p15616 v256; off@1 #1; on@1 #2 p15616 v256");
    sequencer.set_next_pattern(1); // Muted, but chosen.
    CHECK(lines(3) == Lines{-8, 2, 3});
    CHECK(recorder.take() == "off@1 #2; on@1 #3 p15616 v256");
    sequencer.set_next_pattern(2);
    CHECK(lines(6) == Lines{4, 3, 4, 5, 3, 4});
    sequencer.set_next_pattern(99);
    CHECK(lines(3) == Lines{5, 3, 4});
    CHECK(sequencer.pattern_alone() == 2);

    // An edit moves it, and then takes it away.
    auto moved = song;
    moved.patterns[2].x = 100;
    engine::Sequencer second(std::make_shared<const core::Project>(moved));
    second.continue_from(sequencer, recorder);
    static_cast<void>(recorder.take());
    second.tick(recorder);
    CHECK(second.line() == 102);
    moved.patterns.resize(2);
    engine::Sequencer third(std::make_shared<const core::Project>(moved));
    third.continue_from(second, recorder);
    CHECK(recorder.take().find("off@1") != std::string::npos);
    third.tick(recorder);
    CHECK_FALSE(third.playing());

    sequencer.start_pattern(99);
    CHECK(sequencer.pattern_alone() == 2);
    sequencer.start();
    CHECK_FALSE(sequencer.pattern_alone());
    CHECK(lines(1) == Lines{0});
}

TEST_CASE("muting a pattern ends its notes, on supertracks too") {
    for (const bool supertracks : {false, true}) {
        auto pattern = make_pattern(1, 8);
        cell(pattern, 0, 0) = note(60, 1);
        pattern.appearance = core::Pattern::flag_keep_notes;
        auto song = song_with(pattern);
        song.flags = supertracks ? core::Project::flag_supertracks : 0;
        engine::Sequencer sequencer(std::make_shared<const core::Project>(song));
        Recorder recorder;
        sequencer.start();
        sequencer.tick(recorder);
        static_cast<void>(recorder.take());
        song.patterns[0].flags = core::PatternSlot::flag_mute;
        engine::Sequencer muted(std::make_shared<const core::Project>(song));
        muted.continue_from(sequencer, recorder);
        CHECK(recorder.take() == "off@1 #1");
        muted.tick(recorder);
        CHECK(muted.playing());
        CHECK(recorder.take().empty());
    }
}

namespace {

/// The notes of a track after a pattern was changed.
std::vector<int> notes_of(const engine::LivePatterns& live, std::size_t slot, std::uint32_t track,
                          std::uint32_t lines) {
    std::vector<int> result;
    for (std::uint32_t line = 0; line < lines; ++line) {
        result.push_back(live.event_at(slot, track, line).note);
    }
    return result;
}

/// Its second track holds the notes from `first` on. The first one has an effect that lets the
/// pattern change.
core::Pattern numbered(std::uint32_t lines, int first = 1, const char* name = "") {
    auto pattern = make_pattern(2, lines);
    pattern.name = name;
    cell(pattern, 0, 0) = effect(0x39, 0);
    for (std::uint32_t line = 0; line < lines; ++line) {
        cell(pattern, 1, line) = note(first + static_cast<int>(line), 1);
    }
    return pattern;
}

using Notes = std::vector<int>;

} // namespace

TEST_CASE("tracks can be moved and go on with their rhythm, as in SunVox") {
    // Measured with SunVox 2.1.4d.
    const auto after = [](std::uint32_t lines, auto change) {
        const auto song = song_with(numbered(lines));
        engine::LivePatterns live(song);
        change(live);
        return notes_of(live, 0, 1, lines);
    };
    const auto moved = [&](std::uint32_t by) {
        return after(8, [&](engine::LivePatterns& live) { live.rotate(0, 1, by); });
    };
    CHECK(moved(3) == Notes{6, 7, 8, 1, 2, 3, 4, 5});
    CHECK(moved(10) == Notes{7, 8, 1, 2, 3, 4, 5, 6});
    CHECK(moved(8) == Notes{1, 2, 3, 4, 5, 6, 7, 8});

    const auto rhythm = [&](std::uint32_t lines, std::uint32_t period) {
        return after(lines, [&](engine::LivePatterns& l) { l.continue_rhythm(0, 1, period); });
    };
    CHECK(rhythm(16, 3) == Notes{2, 3, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14});
    CHECK(rhythm(16, 5) == Notes{2, 3, 4, 5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
    CHECK(rhythm(16, 12) == Notes{5, 6, 7, 8, 9, 10, 11, 12, 1, 2, 3, 4, 5, 6, 7, 8});
    CHECK(rhythm(12, 8) == Notes{5, 6, 7, 8, 1, 2, 3, 4, 5, 6, 7, 8});
    CHECK(rhythm(5, 3) == Notes{3, 1, 2, 3, 4});
    for (const std::uint32_t period : {0U, 1U, 5U, 6U, 255U}) {
        CHECK(rhythm(5, period) == Notes{1, 2, 3, 4, 5});
    }
}

TEST_CASE("tracks can be copied between patterns by name") {
    auto song = song_with(numbered(4, 1, "0A"));
    place(song, numbered(6, 41, "0B"), 10);
    place(song, numbered(6, 61, "0B"), 20);
    place(song, numbered(6, 81, "0c"), 30);
    engine::LivePatterns live(song);
    CHECK(live.named(0x0A) == 0);
    CHECK(live.named(0x0B) == 1);  // The first one.
    CHECK_FALSE(live.named(0x0C)); // Only capital letters.
    CHECK_FALSE(live.named(0));
    live.copy_track(0, 1, 1);
    CHECK(notes_of(live, 1, 1, 6) == Notes{1, 2, 3, 4, 45, 46});
    live.copy_track(2, 0, 1);
    CHECK(notes_of(live, 0, 1, 4) == Notes{61, 62, 63, 64});
    live.copy_track(2, 0, 2); // No such track.
    live.copy_track(9, 0, 1);
    live.copy_track(0, 9, 1);
    CHECK(live.changed(0, 1));
    CHECK_FALSE(live.changed(0, 0));
    live.reset();
    CHECK(notes_of(live, 0, 1, 4) == Notes{1, 2, 3, 4});
    CHECK(notes_of(live, 1, 1, 6) == Notes{41, 42, 43, 44, 45, 46});
}

TEST_CASE("changes to patterns are limited by a budget") {
    const auto song = song_with(numbered(60000));
    engine::LivePatterns live(song);
    int moved = 0;
    for (int i = 0; i < 20; ++i) {
        const auto before = live.event_at(0, 1, 0);
        live.rotate(0, 1, 1);
        moved += live.event_at(0, 1, 0) == before ? 0 : 1;
    }
    CHECK(moved == 3); // The first change also copies the track.
    live.add_budget(60000);
    live.rotate(0, 1, 1);
    CHECK(live.event_at(0, 1, 4).note == 1);
}

TEST_CASE("songs without effects that change patterns aren't copied") {
    CHECK_FALSE(engine::LivePatterns(song_with(make_pattern(1, 4))).active());
    CHECK(engine::LivePatterns(song_with(numbered(4))).active());
}

TEST_CASE("a cell can be deleted before it is played") {
    auto pattern = make_pattern(4, 3);
    cell(pattern, 0, 0) = note(1, 1);
    cell(pattern, 1, 0) = effect(0x38, 0x02FF); // The track to the right doesn't play.
    cell(pattern, 2, 0) = note(2, 1);
    cell(pattern, 3, 0) = effect(0x38, 0x00FF); // That on the left has played already.
    cell(pattern, 0, 1) = with_effect(note(3, 1), 0x38, 0x00FF); // So has the cell itself.
    cell(pattern, 1, 1) = effect(0x38, 0x09FF);                  // No such track.
    const auto ticks = play(song_with(pattern), 6, true);
    CHECK(ticks[0] == "on@1 #1 p30720 v256");
    CHECK(ticks[1] == "off@1 #1; on@1 #2 p30208 v256");
    CHECK(ticks[3] == "off@1 #2"); // When the song repeats, all of them are gone.
    CHECK(ticks[4].empty());
}

TEST_CASE("a delayed cell is read when it is due") {
    auto pattern = make_pattern(4, 2);
    cell(pattern, 1, 0) = with_effect(note(1, 1), 0x1D, 1);
    cell(pattern, 2, 0) = with_effect(note(2, 1), 0x1D, 1);
    cell(pattern, 3, 0) = effect(0x38, 0x01FF);
    cell(pattern, 2, 1) = note(5, 1);
    auto song = song_with(pattern, 3);
    CHECK(play(song, 2) == Ticks{"", "on@1 #1 p30464 v256"});
    cell(std::get<core::Pattern>(song.patterns[0].content), 3, 0) = effect(0x39, 0x0201);
    CHECK(play(song, 2)[1] == "on@1 #1 p30720 v256; on@1 #2 p29696 v256");
}

TEST_CASE("random values can be written into any column") {
    const auto written = [](int low, int high, int column, int first = 0) {
        auto pattern = make_pattern(3, 6);
        cell(pattern, 0, static_cast<std::uint32_t>(first)).value = static_cast<std::uint16_t>(low);
        cell(pattern, 0, static_cast<std::uint32_t>(first) + 1).value =
            static_cast<std::uint16_t>(high);
        cell(pattern, 0, static_cast<std::uint32_t>(first) + 2).value =
            static_cast<std::uint16_t>(column);
        cell(pattern, 1, 0) = effect(0x3D, first << 8 | 2);
        cell(pattern, 2, 0) = note(5, 1);
        return play(song_with(pattern), 1)[0];
    };
    CHECK(written(9, 9, 0) == "on@1 #1 p28672 v256");
    CHECK(written(9, 9, 0, 3) == "on@1 #1 p28672 v256");
    CHECK(written(200, 200, 0) == "on@1 #1 p-1536 v256"); // The highest note.
    CHECK(written(64, 64, 1) == "on@1 #1 p29696 v128");
    CHECK(written(500, 500, 1) == "on@1 #1 p29696 v256");
    CHECK(written(2, 2, 2) == "on@2 #1 p29696 v256");
    CHECK(written(5, 5, 3) == "on@1 #1 p29696 v256; ctl5@1=0 #1");
    CHECK(written(7, 7, 8) == "on@1 #1 p29696 v256"); // No such column.
}

TEST_CASE("changes to patterns end with a new start, and survive edits elsewhere") {
    auto pattern = make_pattern(3, 2);
    cell(pattern, 0, 0) = effect(0x38, 0x01FF);
    cell(pattern, 1, 0) = note(1, 1);
    cell(pattern, 0, 1) = effect(0x39, 0x0201);
    cell(pattern, 2, 1) = note(2, 1);
    auto song = song_with(pattern);
    Recorder recorder;
    engine::Sequencer first(std::make_shared<const core::Project>(song));
    first.set_loop(true);
    first.start();
    first.tick(recorder);
    first.tick(recorder);
    CHECK(recorder.take().empty()); // One was deleted and the other one moved away.

    song.name = "Renamed";
    engine::Sequencer second(std::make_shared<const core::Project>(song));
    second.continue_from(first, recorder);
    second.tick(recorder);
    CHECK(recorder.take() == "on@1 #1 p30464 v256");

    // An edit of a track brings back what is written there.
    cell(std::get<core::Pattern>(song.patterns[0].content), 2, 0) = note(9, 2);
    second.tick(recorder);
    recorder.take();
    engine::Sequencer third(std::make_shared<const core::Project>(song));
    third.continue_from(second, recorder);
    third.tick(recorder);
    CHECK(recorder.take() == "off@1 #2; on@2 #3 p28672 v256");

    third.stop(recorder);
    recorder.take();
    third.start();
    third.tick(recorder);
    CHECK(recorder.take() == "on@2 #4 p28672 v256");
}

TEST_CASE("a clone plays what has become of its pattern") {
    auto pattern = make_pattern(2, 1);
    cell(pattern, 0, 0) = note(1, 1);
    cell(pattern, 1, 0) = effect(0x38, 0x00FF);
    auto song = song_with(pattern);
    place_clone(song, 0, 1);
    CHECK(play(song, 2) == Ticks{"on@1 #1 p30720 v256", "off@1 #1"});
}
