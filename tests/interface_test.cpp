// Runs the whole interface without a window, and uses it with simulated keys and mouse movements.

#include "app/app.h"
#include "app/help.h"
#include "app/layout.h"
#include "app/notices.h"
#include "core/edit.h"
#include "editor/adsr.h"
#include "editor/control_targets.h"
#include "editor/curves.h"
#include "editor/export.h"
#include "editor/instrument.h"
#include "editor/metamodule.h"
#include "editor/module_types.h"
#include "editor/vorbis_file.h"
#include "engine/engine.h"
#include "formats/file_io.h"
#include "formats/midi_file.h"
#include "formats/project_file.h"
#include "formats/wav_reader.h"
#include "formats/wav_writer.h"
#include "modules/fmx.h"
#include "tests/ogg_data.h"
#include "tests/song_writer.h"
#include "tests/temporary_folder.h"

#include <doctest/doctest.h>
#include <imgui.h>
#include <imgui_internal.h> // For the place of the focused widget.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <ostream> // doctest prints strings with it.
#include <random>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

using namespace tracker;
using app::Action;
using app::ChosenFile;
using app::FileKind;
using app::Panel;

namespace {

constexpr ImGuiKeyChord ctrl = ImGuiMod_Ctrl;
constexpr ImGuiKeyChord shift = ImGuiMod_Shift;
constexpr ImGuiKeyChord alt = ImGuiMod_Alt;

class FakePlatform final : public app::Platform {
public:
    void choose_file(FileKind kind, const std::filesystem::path& /*suggestion*/,
                     std::function<void(const ChosenFile&)> done) override {
        ++dialogs;
        last_kind = kind;
        done(answer);
    }
    void start_sound(engine::Player& new_player, app::MidiQueue& new_midi,
                     const app::SoundSettings& settings) override {
        filter = settings.midi;
        sound = settings;
        player = &new_player;
        midi = &new_midi;
    }
    void stop_sound() override { player = nullptr; }
    std::string poll_sound() override { return "test"; }
    std::vector<std::string> drivers() override { return {"First", "Second"}; }
    std::vector<std::string> outputs(const std::string& driver) override {
        return driver == "Second" ? std::vector<std::string>{"Three"}
                                  : std::vector<std::string>{"One", "Two"};
    }
    std::vector<std::string> inputs(const std::string& /*driver*/) override {
        return {"Line", "Microphone"};
    }
    std::vector<std::string> midi_inputs() override { return {"Keys", "Keys", "Pads"}; }
    std::vector<std::string> open_midi_inputs() override { return {"Keys"}; }
    void play_devices(const std::vector<std::string>& ports) override { played = ports; }
    std::vector<std::string> midi_outputs() override { return {"Synth", "Synth", "Drums"}; }
    /// As a device would.
    void receive(const char* port, const engine::MidiMessage& message) {
        if (const auto used = filter.filter(port, message)) {
            static_cast<void>(player->send_midi(*used));
            static_cast<void>(midi->push(*used));
        }
    }
    ImGuiKey key_at(ImGuiKey key) const override {
        return !german             ? key
               : key == ImGuiKey_Y ? ImGuiKey_Z
               : key == ImGuiKey_Z ? ImGuiKey_Y
                                   : key;
    }

    bool german = false; ///< Y and Z have changed places.

    ChosenFile answer;
    FileKind last_kind = FileKind::open_song;
    int dialogs = 0;
    engine::Player* player = nullptr;
    app::MidiQueue* midi = nullptr;
    editor::MidiSettings filter;
    std::vector<std::string> played; ///< MIDI devices.
    app::SoundSettings sound;
};

struct Context {
    Context() {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.DisplaySize = {1280, 800};
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        // Like the real renderer, which can also draw more than 65536 corners at once.
        io.BackendFlags |=
            ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
        io.ConfigMacOSXBehaviors = false; // The same shortcuts everywhere.
    }
    ~Context() {
        for (auto* texture : ImGui::GetPlatformIO().Textures) {
            texture->SetTexID(ImTextureID_Invalid);
            texture->SetStatus(ImTextureStatus_Destroyed);
        }
        ImGui::DestroyContext();
    }
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
};

class Interface {
public:
    explicit Interface(const std::filesystem::path& folder,
                       app::KeyPreset keys = app::KeyPreset::alternative)
        : app(platform, folder) {
        app.set_shortcuts(keys);
        frames(3);
    }

    void frame() {
        ImGui::GetIO().DeltaTime = 1.0F / 60.0F;
        app.apply_style(1.0F);
        ImGui::NewFrame();
        app.frame();
        ImGui::Render();
        for (auto* texture : ImGui::GetPlatformIO().Textures) {
            if (texture->Status == ImTextureStatus_WantDestroy) {
                texture->SetTexID(ImTextureID_Invalid);
                texture->SetStatus(ImTextureStatus_Destroyed);
            } else if (texture->Status != ImTextureStatus_Destroyed) {
                texture->SetTexID(1);
                texture->SetStatus(ImTextureStatus_OK);
            }
        }
        std::vector<float> left(800);
        std::vector<float> right(800);
        platform.player->render(left, right);
        for (const float value : left) {
            loudest = std::max(loudest, std::fabs(value));
        }
    }
    void frames(int count) {
        for (int i = 0; i < count; ++i) {
            frame();
        }
    }

    static void key(ImGuiKeyChord chord, bool down) {
        auto& io = ImGui::GetIO();
        for (const auto modifier : {ctrl, shift, alt}) {
            if ((chord & modifier) != 0) {
                io.AddKeyEvent(static_cast<ImGuiKey>(modifier), down);
            }
        }
        io.AddKeyEvent(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_), down);
    }
    void press(ImGuiKeyChord chord) {
        key(chord, true);
        frame();
        key(chord, false);
        frames(3); // Focus and dialogs need some.
    }
    void press(std::initializer_list<ImGuiKeyChord> chords) {
        for (const auto chord : chords) {
            press(chord);
        }
    }
    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
    }

    static void hold(ImGuiKeyChord modifiers, bool down) {
        for (const auto modifier : {ctrl, shift, alt}) {
            if ((modifiers & modifier) != 0) {
                ImGui::GetIO().AddKeyEvent(static_cast<ImGuiKey>(modifier), down);
            }
        }
    }
    /// Longer than a double click may take.
    void pause() { frames(25); }
    void double_click(ImVec2 place) {
        click(place);
        press_button(place, 0, ImGuiMouseButton_Left);
    }
    void click(ImVec2 place, ImGuiKeyChord modifiers = 0, int button = ImGuiMouseButton_Left) {
        pause();
        press_button(place, modifiers, button);
    }
    void press_button(ImVec2 place, ImGuiKeyChord modifiers, int button) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(place.x, place.y);
        hold(modifiers, true);
        frames(2);
        io.AddMouseButtonEvent(button, true);
        frames(2);
        io.AddMouseButtonEvent(button, false);
        frames(2);
        hold(modifiers, false);
        frames(2);
    }
    void drag(ImVec2 from, ImVec2 to, ImGuiKeyChord modifiers = 0,
              int button = ImGuiMouseButton_Left) {
        pause();
        hold(modifiers, true);
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(from.x, from.y);
        frames(2);
        io.AddMouseButtonEvent(button, true);
        frames(2);
        io.AddMousePosEvent((from.x + to.x) / 2, (from.y + to.y) / 2);
        frame();
        io.AddMousePosEvent(to.x, to.y);
        frames(2);
        io.AddMouseButtonEvent(button, false);
        frames(2);
        hold(modifiers, false);
        frames(2);
    }

    app::Session& session() { return app.session(); }
    [[nodiscard]] app::Area contents(Panel panel) {
        return session().contents[static_cast<std::size_t>(panel)];
    }
    [[nodiscard]] const app::Arrangement& layout() const { return app.settings().layout; }
    const core::Project& song() { return app.session().project(); }
    /// A cell of the pattern under the cursor.
    core::NoteEvent cell(std::uint32_t track, std::uint32_t line) {
        return session().pattern()->event_at(track, line);
    }

    const Context context;
    FakePlatform platform;
    app::App app;
    float loudest = 0.0F;
};

core::NoteEvent note(int number) {
    core::NoteEvent event;
    event.note = static_cast<std::uint8_t>(number);
    event.module = 2; // Slot 1, plus one.
    return event;
}

} // namespace

TEST_CASE("a song is written, saved, opened again and exported with the keyboard alone") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path / "settings");
    CHECK(ui.session().focused == Panel::pattern);

    ui.press({ImGuiKey_Z, ImGuiKey_C, ImGuiKey_G, ImGuiKey_Q, ImGuiKey_1});
    CHECK(ui.cell(0, 0) == note(49));
    CHECK(ui.cell(0, 1) == note(53));
    CHECK(ui.cell(0, 2) == note(55));
    CHECK(ui.cell(0, 3) == note(61));
    CHECK(ui.cell(0, 4).note == core::NoteEvent::note_off);
    CHECK(ui.loudest > 0.01F); // They can be heard while they are typed.

    // A controller change on the next track.
    ui.press({ImGuiKey_Tab, ImGuiKey_RightArrow, ImGuiKey_RightArrow, ImGuiKey_1,
              ImGuiKey_RightArrow, ImGuiKey_1, ImGuiKey_RightArrow, ImGuiKey_RightArrow, ImGuiKey_4,
              ImGuiKey_0, ImGuiKey_0, ImGuiKey_0});
    CHECK(ui.cell(1, 5) == core::NoteEvent{0, 0, 2, 1, 0, 0x4000});

    // The same pattern once more, and an instrument.
    ui.press({ImGuiKey_F3, ctrl | ImGuiKey_D});
    CHECK(ui.session().focused == Panel::timeline);
    CHECK(core::song_end(ui.song()) == 64);
    ui.press({ImGuiKey_F4, ImGuiKey_Insert, ImGuiKey_DownArrow, ImGuiKey_Enter});
    REQUIRE(ui.song().modules.size() == 3);
    CHECK(core::connected(ui.song(), 2, 0));
    CHECK(ui.session().module == 2);
    CHECK(ui.session().focused == Panel::modules);

    // Its first controller, below the name and the row with "Mute" and "Solo".
    const auto before = *ui.song().modules[2];
    ui.press(ImGuiKey_F7);
    CHECK(ui.session().focused == Panel::controllers);
    ui.press({ImGuiKey_DownArrow, ImGuiKey_DownArrow});
    for (int i = 0; i < 3 && ui.song().modules[2]->controllers == before.controllers; ++i) {
        ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space});
    }
    CHECK(ui.song().modules[2]->controllers != before.controllers);
    CHECK(ui.song().modules[2]->flags == before.flags);

    const auto song = ui.song();
    const auto file = folder.path / "song.tracker";
    ui.platform.answer.path = folder.path / "song"; // Without an extension.
    CHECK(ui.app.window_title() == "Untitled *");
    ui.press(ctrl | ImGuiKey_S);
    CHECK(ui.platform.last_kind == FileKind::save_song);
    CHECK(std::filesystem::exists(file));
    CHECK(ui.app.window_title() == "song.tracker");

    ui.press(ctrl | ImGuiKey_N);
    CHECK((ui.song() == editor::make_project()));
    ui.platform.answer.path = file;
    ui.press(ctrl | ImGuiKey_O);
    CHECK((ui.song() == song));

    ui.platform.answer.path = folder.path / "song.wav";
    ui.press(ctrl | ImGuiKey_E);
    ui.press(ImGuiKey_Enter);
    CHECK(ui.platform.last_kind == FileKind::export_wav);
    for (int i = 0; i < 5000 && !std::filesystem::exists(folder.path / "song.wav"); ++i) {
        ui.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto wav = formats::read_wav(formats::read_file(folder.path / "song.wav").bytes);
    REQUIRE(wav.value);
    CHECK(std::ranges::any_of(wav.value->values, [](float value) { return value > 0.01F; }));
}

TEST_CASE("blocks of a pattern are edited with the keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ImGuiKey_Z, ImGuiKey_X, ImGuiKey_Home, shift | ImGuiKey_DownArrow});
    REQUIRE(ui.session().selection);
    CHECK((*ui.session().selection == core::Block{0, 0, 1, 2}));
    ui.press({ctrl | ImGuiKey_C, alt | ImGuiKey_UpArrow, alt | shift | ImGuiKey_UpArrow});
    CHECK(ui.cell(0, 0) == note(62));
    CHECK(ui.cell(0, 1) == note(64));
    ui.press({ImGuiKey_Escape, ImGuiKey_Tab, ctrl | ImGuiKey_V});
    CHECK(ui.session().focused == Panel::pattern); // Escape doesn't leave the pattern.
    CHECK(ui.cell(1, 1) == note(49));
    CHECK(ui.cell(1, 2) == note(51));
    ui.press({ctrl | ImGuiKey_A, ImGuiKey_Delete});
    CHECK(ui.cell(0, 0) == core::NoteEvent{});
    ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_Z});
    CHECK(ui.cell(0, 0) == note(62));
    CHECK(ui.cell(1, 1) == core::NoteEvent{});
    ui.press(ctrl | ImGuiKey_Y);
    CHECK(ui.cell(1, 1) == note(49));
    while (ui.session().document().modified()) {
        ui.press(ctrl | ImGuiKey_Z);
    }
    CHECK((ui.song() == editor::make_project()));
}

TEST_CASE("every tool of the pattern is undone in one step and stays inside the block") {
    for (const auto preset : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        const tests::TemporaryFolder folder;
        Interface ui(folder.path, preset);
        ui.session().edit("Prepare", [](core::Project& next) {
            auto& pattern = *core::pattern_for_slot(next, 0);
            for (std::uint32_t line = 0; line < pattern.lines; ++line) {
                for (std::uint32_t track = 0; track < pattern.tracks; ++track) {
                    if (line % 5 != 3) {
                        *core::cell(pattern, track,
                                    line) = {static_cast<std::uint8_t>(40 + line + track),
                                             static_cast<std::uint8_t>(20 + line),
                                             2,
                                             1,
                                             0,
                                             static_cast<std::uint16_t>(line * line * 16)};
                    }
                }
            }
        });
        const auto prepared = ui.song();
        const core::Block block{1, 4, 2, 9};
        using Keys = std::vector<ImGuiKeyChord>;
        struct Tool {
            Action action;
            Keys keys; ///< In its window.
        };
        const std::vector<Tool> tools{
            {Action::transpose, {ImGuiKey_Enter}},
            {Action::interpolate, {}},
            {Action::interpolate_velocity, {}},
            {Action::interpolator, {ImGuiKey_Enter}},
            {Action::interpolator, {ImGuiKey_2}}, // The envelope.
            {Action::shift_up, {}},
            {Action::shift_down, {}},
            {Action::shift_lines, {ImGuiKey_1}},
            {Action::place_evenly, {}},
            {Action::reverse_block, {}},
            {Action::set_effect, {ImGuiKey_1}},
            {Action::transpose_up, {}},
            {Action::cut, {}},
        };
        for (const auto& tool : tools) {
            CAPTURE(app::info(tool.action).id);
            ui.session().cursor = {1, 4, editor::Field::note};
            ui.session().selection = block;
            ui.press(app::info(tool.action).chords(preset)[0]);
            for (const auto key : tool.keys) {
                ui.press(key);
            }
            if (!tool.keys.empty()) {
                CHECK_FALSE((ui.song() == prepared));
                ui.press(ImGuiKey_Escape);
            }
            CHECK_FALSE((ui.song() == prepared));
            const auto& before = *prepared.pattern_for_slot(0);
            for (std::uint32_t line = 0; line < before.lines; ++line) {
                for (std::uint32_t track = 0; track < before.tracks; ++track) {
                    if (!block.contains(track, line)) {
                        CHECK(ui.cell(track, line) == before.event_at(track, line));
                    }
                }
            }
            ui.press(ctrl | ImGuiKey_Z);
            CHECK((ui.song() == prepared));
        }
        // Those for the whole pattern.
        for (const auto action : {Action::shrink_pattern, Action::expand_pattern,
                                  Action::slice_pattern, Action::clear_pattern}) {
            CAPTURE(app::info(action).id);
            ui.session().cursor = {1, 4, editor::Field::note};
            ui.press(app::info(action).chords(preset)[0]);
            CHECK_FALSE((ui.song() == prepared));
            ui.press(ctrl | ImGuiKey_Z);
            CHECK((ui.song() == prepared));
        }
    }
}

TEST_CASE("columns of a selection are used alone") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    ui.press({ImGuiKey_Z, ImGuiKey_X, ImGuiKey_Home, shift | ImGuiKey_DownArrow});
    ui.press({ctrl | shift | ImGuiKey_C, ctrl | ImGuiKey_X});
    CHECK(ui.cell(0, 0) == core::NoteEvent{.module = 2});
    CHECK(ui.cell(0, 1) == core::NoteEvent{.module = 2});
    ui.press({ImGuiKey_Tab, ctrl | ImGuiKey_V});
    CHECK(ui.cell(1, 1) == core::NoteEvent{.note = 49});
    ui.press({shift | ImGuiKey_UpArrow, ImGuiKey_Delete}); // Whole cells again.
    CHECK(ui.cell(1, 1) == core::NoteEvent{});
    ui.press({ctrl | ImGuiKey_T});
    CHECK((ui.session().selection == core::Block{1, 0, 1, ui.session().pattern()->lines}));
}

TEST_CASE("note commands are typed") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    ui.press({ImGuiKey_Z, ImGuiKey_Home, ImGuiKey_K, ImGuiKey_K, shift | ImGuiKey_K,
              ctrl | shift | ImGuiKey_K});
    using core::NoteEvent;
    CHECK(ui.cell(0, 0) == NoteEvent{NoteEvent::set_pitch, 0, 2, 0, 0, core::pitch_value(49)});
    CHECK(ui.cell(0, 1) == NoteEvent{NoteEvent::set_pitch, 0, 2, 0, 0, core::pitch_value(49)});
    CHECK(ui.cell(0, 2) == NoteEvent{.note = NoteEvent::previous_track});
    CHECK(ui.cell(0, 3) == NoteEvent{.note = NoteEvent::stop_module, .module = 2});
}

TEST_CASE("the look of the pattern can be changed and is kept") {
    const tests::TemporaryFolder folder;
    {
        Interface ui(folder.path, app::KeyPreset::sunvox);
        ui.press({ImGuiKey_RightArrow, ImGuiKey_RightArrow, ImGuiKey_RightArrow});
        CHECK((ui.session().cursor.field == editor::Field::controller));
        ui.press(
            {alt | shift | ImGuiKey_C, alt | shift | ImGuiKey_X, alt | shift | ImGuiKey_Equal});
        CHECK((ui.session().cursor.field == editor::Field::module));
        ui.press(ImGuiKey_RightArrow); // To the next track.
        CHECK(ui.session().cursor.track == 1);
        CHECK((ui.session().cursor.field == editor::Field::note));
        ui.press(ImGuiKey_LeftArrow);
        CHECK((ui.session().cursor.field == editor::Field::module));
        ui.press({ctrl | ImGuiKey_Equal, ctrl | ImGuiKey_Equal, ctrl | ImGuiKey_Minus});
        CHECK(ui.session().step == 2);
    }
    Interface again(folder.path);
    CHECK((again.session().look == app::PatternLook{110, false, true}));
}

TEST_CASE("the mouse draws into the pattern") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    const auto place = ui.contents(Panel::pattern).position;
    const float width = ImGui::GetFontSize() / 2;
    const float height = ImGui::GetTextLineHeightWithSpacing();
    const auto at = [&](float column, float line) {
        return ImVec2{place.x + (6 + column) * width, place.y + (line + 1.5F) * height};
    };
    const auto draw = [&](app::DrawTool tool, ImVec2 from, ImVec2 to) {
        ui.session().draw_tool = tool;
        ui.drag(from, to);
        CHECK_FALSE(ui.session().selection);
    };
    ui.press(alt | ImGuiKey_D); // The window opens and closes.
    ui.press(ImGuiKey_Escape);
    const auto before = ui.song();
    draw(app::DrawTool::note_off, at(1, 0), at(1, 4));
    for (std::uint32_t line = 0; line < 5; ++line) {
        CHECK(ui.cell(0, line).note == core::NoteEvent::note_off);
    }
    CHECK(ui.cell(0, 5) == core::NoteEvent{});
    draw(app::DrawTool::value_levels, at(0, 0), at(200, 4)); // Far to the right: the highest.
    CHECK(ui.cell(0, 0).value < 0x1000);
    CHECK(ui.cell(0, 2).value > ui.cell(0, 1).value);
    CHECK(ui.cell(0, 4).value == 0x8000);
    CHECK(ui.cell(1, 4) == core::NoteEvent{});
    draw(app::DrawTool::velocity_levels, at(0, 1), at(200, 3));
    CHECK(ui.cell(0, 3).velocity == 129);
    draw(app::DrawTool::erase_column, at(1, 1), at(1, 2));
    CHECK(ui.cell(0, 1).note == 0);
    CHECK(ui.cell(0, 1).velocity != 0);
    draw(app::DrawTool::erase_cells, at(1, 0), at(1, 9));
    CHECK(ui.cell(0, 4) == core::NoteEvent{});
    CHECK((ui.song() == before));
    for (int i = 0; i < 5; ++i) {
        CHECK(ui.session().document().modified());
        ui.press(ctrl | ImGuiKey_Z); // A step for each stroke.
    }
    CHECK((ui.song() == before));
    CHECK_FALSE(ui.session().document().modified());

    ui.press(ImGuiKey_Escape); // Leaves the tool, and not the program.
    CHECK((ui.session().draw_tool == app::DrawTool::none));
    ui.drag(at(1, 0), at(1, 4));
    CHECK(ui.session().selection);
}

TEST_CASE("the icon of a pattern is changed by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    ui.press(alt | ImGuiKey_Enter);
    const auto before = ui.session().pattern()->icon;
    for (int i = 0; i < 12; ++i) { // Past the fields, into the 16 rows of the icon.
        ui.press(ImGuiKey_DownArrow);
    }
    ui.press(ImGuiKey_Space);
    CHECK((ui.session().pattern()->icon != before));
    REQUIRE(ui.session().pattern()->icon);
    ui.press({ImGuiKey_Space, ImGuiKey_Escape});
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
}

TEST_CASE("nothing is written while writing is off") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ctrl | ImGuiKey_R, ImGuiKey_Z, ImGuiKey_1, ImGuiKey_RightArrow, ImGuiKey_5});
    CHECK_FALSE(ui.session().document().modified());
    CHECK(ui.loudest > 0.01F);
}

TEST_CASE("a held key plays until it is released") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    Interface::key(ImGuiKey_Q, true);
    ui.frames(60);
    CHECK(ui.session().held().size() == 1);
    CHECK(ui.cell(0, 1).note == 0); // Repeats of the key don't write.
    Interface::key(ImGuiKey_Q, false);
    ui.frames(2);
    CHECK(ui.session().held().empty());
}

TEST_CASE("modules are connected, muted and deleted with the keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ImGuiKey_F4, ImGuiKey_C, ImGuiKey_RightArrow, ImGuiKey_Enter}); // To the output.
    CHECK_FALSE(core::connected(ui.song(), 1, 0));
    CHECK(ui.session().module == 1);
    ui.press({ImGuiKey_C, ImGuiKey_RightArrow, ImGuiKey_Enter, ImGuiKey_M});
    CHECK(core::connected(ui.song(), 1, 0));
    CHECK((ui.song().modules[1]->flags & core::Module::flag_mute) != 0);
    ui.press(ImGuiKey_Delete);
    CHECK_FALSE(ui.song().modules[1]);
    ui.press(ImGuiKey_Delete); // The output stays.
    CHECK(ui.song().modules[0]);
}

TEST_CASE("a module moves a controller of another one, connected with the keyboard") {
    for (const auto keys : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        const tests::TemporaryFolder folder;
        Interface ui(folder.path, keys);
        std::size_t sender = 0;
        REQUIRE(ui.session().edit("Add a Velocity2Ctl", [&](core::Project& next) {
            auto module = editor::make_module(*editor::find_module_type("Velocity2Ctl"));
            module.x = next.modules[1]->x;
            module.y = next.modules[1]->y + 100;
            sender = core::add_module(next, std::move(module)).value_or(0);
            return sender != 0;
        }));
        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        const auto connect = ui.app.settings().shortcuts[Action::connect_controller][0];

        ui.press(connect); // The Generator sends no values.
        CHECK(ui.session().message.find("send values") != std::string::npos);
        ui.session().message.clear();

        const auto link = [&] { // To the first controller with this in its name.
            ui.session().select_module(sender);
            ui.press({connect, ImGuiKey_UpArrow, ImGuiKey_Enter});
            ui.frames(3);
            REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
            ui.type("pan");
            ui.press(ImGuiKey_Enter);
            ui.frames(3);
            CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
            CHECK(ui.session().module == sender);
        };
        const auto before = ui.song();
        link();
        CHECK(core::connected(ui.song(), sender, 1, 3));
        CHECK_FALSE(core::connected(ui.song(), sender, 1));
        CHECK(ui.session().message.empty());
        link(); // Again to take it away.
        CHECK_FALSE(core::connected(ui.song(), sender, 1, 3));
        ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_Z});
        CHECK((ui.song() == before));
    }
}

TEST_CASE("the menu of a controller says what moves it") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    REQUIRE(ui.session().edit("Add a Velocity2Ctl", [](core::Project& next) {
        return core::add_module(next,
                                editor::make_module(*editor::find_module_type("Velocity2Ctl")))
            .has_value();
    }));
    // Below the name and the row with "Mute": the volume.
    ui.press({ImGuiKey_F7, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow});
    const auto toggle = [&] { // Below "MIDI controller...". "Reset" is passed over.
        ui.app.perform(Action::open_panel_menu);
        ui.frames(3);
        ui.press({ImGuiKey_Home, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow,
                  ImGuiKey_DownArrow, ImGuiKey_RightArrow});
        ui.frames(3);
        ui.press(ImGuiKey_Enter);
        ui.frames(3);
    };
    toggle();
    CHECK(core::connected(ui.song(), 2, 1, 1));
    toggle();
    CHECK_FALSE(core::connected(ui.song(), 2, 1, 1));
}

TEST_CASE("modules are found, silenced and automated with the keyboard") {
    for (const auto keys : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        const tests::TemporaryFolder folder;
        Interface ui(folder.path, keys);
        const auto flags = [&](std::size_t slot) { return ui.song().modules[slot]->flags; };
        // By name, and the second time with several matches.
        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        ui.press(ImGuiKey_Insert);
        ui.type("everb");
        ui.press(ImGuiKey_Enter);
        REQUIRE(ui.song().modules.size() == 3);
        CHECK(ui.song().modules[2]->type == "Reverb");
        CHECK(ui.session().focused == Panel::modules);
        const auto chord = [&](Action action) { return ui.app.settings().shortcuts[action][0]; };
        ui.press(chord(Action::find_module));
        ui.type("gener");
        ui.press(ImGuiKey_Enter);
        CHECK(ui.session().module == 1);
        CHECK(ui.session().focused == Panel::modules);
        ui.press(chord(Action::find_module));
        ui.type("nothing");
        ui.press(ImGuiKey_Enter);
        CHECK(ui.session().module == 1);
        CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
        ui.press(ImGuiKey_Escape);
        CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));

        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        ui.press(chord(Action::bypass_module));
        CHECK((flags(1) & core::Module::flag_bypass) != 0);
        ui.press({chord(Action::mute_module), chord(Action::next_module)});
        CHECK(ui.session().module == 2);
        ui.press({chord(Action::solo_module), chord(Action::unmute_modules)});
        CHECK((flags(1) & core::Module::flag_mute) == 0);
        CHECK((flags(2) & core::Module::flag_solo) == 0);

        // From the pattern too, where it writes no note.
        ui.app.perform(Action::focus_pattern);
        ui.frames(3);
        const auto before = ui.song();
        ui.press(chord(Action::next_synth));
        CHECK(ui.session().module == 1);
        ui.press(chord(Action::previous_module));
        CHECK(ui.session().module == 0);
        ui.press(chord(Action::previous_synth));
        CHECK(ui.session().module == 1);
        CHECK((ui.song() == before));

        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        ui.press(chord(Action::randomize_module));
        const auto random = ui.song();
        CHECK(random.modules[1]->controllers != before.modules[1]->controllers);
        ui.press(chord(Action::randomize_module)); // Others each time.
        CHECK(ui.song().modules[1]->controllers != random.modules[1]->controllers);
        ui.press({ctrl | ImGuiKey_Z, chord(Action::write_controllers)});
        CHECK(ui.cell(0, 0).module == 2);
        CHECK(ui.cell(0, 0).controller == 1);
        CHECK(ui.cell(3, 0).controller == 4);
        CHECK(ui.cell(0, 1).controller == 5);
        ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_Z});
        CHECK((ui.song() == before));
    }
}

TEST_CASE("a controller is typed, reset, randomized and written from its menu") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.session().random_seed = 1; // Two equal values in a row would be a single step.
    const auto volume = [&] { return ui.song().modules[1]->controllers[0]; };
    const auto initial = volume();
    // Below the name and the row with "Mute".
    ui.press({ImGuiKey_F7, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow});
    const auto choose = [&](int item) {
        ui.app.perform(Action::open_panel_menu);
        ui.frames(3);
        REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
        ui.press(ImGuiKey_Home);
        for (int i = 0; i < item; ++i) {
            ui.press(ImGuiKey_DownArrow);
        }
        ui.press(ImGuiKey_Enter);
    };
    choose(0);
    ui.type("200");
    ui.press(ImGuiKey_Enter);
    CHECK(volume() == 200);
    choose(3); // 200 of 256 is 0x6400 of 0x8000.
    CHECK(ui.cell(0, 0) == core::NoteEvent{0, 0, 2, 1, 0, 0x6400});
    choose(1);
    CHECK(volume() == initial);
    const auto before = ui.song();
    choose(1); // The arrow keys pass over "Reset", which has nothing to do.
    CHECK(volume() != initial);
    choose(2);
    ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_Z});
    CHECK((ui.song() == before)); // One step each.
}

TEST_CASE("controllers are used with the mouse") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto area = ui.contents(Panel::controllers);
    const auto line = ImGui::GetFrameHeightWithSpacing();
    // The first bar, below two rows.
    const ImVec2 place{area.position.x + area.size.x * 0.5F, area.position.y + line * 2.5F};
    const auto before = ui.song();
    const auto volume = [&] { return ui.song().modules[1]->controllers[0]; };

    ui.drag(place, {place.x + 40, place.y});
    CHECK(volume() != before.modules[1]->controllers[0]);
    CHECK(ui.cell(0, 0) == core::NoteEvent{});
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((ui.song() == before));

    // With Shift, the last value goes into the pattern too, all in one step.
    ui.drag(place, {place.x + 40, place.y}, shift);
    CHECK(ui.cell(0, 0) ==
          core::NoteEvent{0, 0, 2, 1, 0, static_cast<std::uint16_t>(volume() * 128)});
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((ui.song() == before));

    // A cell that is in use stays as it is, and the user is told.
    REQUIRE(ui.session().edit("Prepare", [](core::Project& next) {
        core::cell(*core::pattern_for_slot(next, 0), 0, 0)->effect = 0x11;
    }));
    ui.click(place, shift);
    CHECK(ui.cell(0, 0) == core::NoteEvent{0, 0, 0, 0, 0x11, 0});
    CHECK_FALSE(ui.session().message.empty());

    ui.click(place, 0, ImGuiMouseButton_Right);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
}

TEST_CASE("unsaved changes are never lost without a question") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ImGuiKey_Z, ctrl | ImGuiKey_Q});
    CHECK_FALSE(ui.app.finished());
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(ui.app.finished());
    CHECK(ui.cell(0, 0) == note(49));

    ui.press({ctrl | ImGuiKey_Q, ImGuiKey_Enter}); // Save, but choose no file.
    CHECK(ui.platform.dialogs == 1);
    CHECK_FALSE(ui.app.finished());

    ui.platform.answer.path = folder.path / "song.tracker";
    ui.press({ctrl | ImGuiKey_Q, ImGuiKey_Enter});
    CHECK(ui.app.finished());
    CHECK(std::filesystem::exists(folder.path / "song.tracker"));
}

TEST_CASE("a path can be typed if there is no file dialog") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press(ImGuiKey_Z);
    ui.platform.answer.error = "no portal";
    ui.press(ctrl | ImGuiKey_S);
    ui.press(ctrl | ImGuiKey_A);
    ui.type(editor::to_utf8(folder.path / "typed.tracker").c_str());
    ui.press(ImGuiKey_Enter);
    CHECK(std::filesystem::exists(folder.path / "typed.tracker"));
}

TEST_CASE("a song can be saved while a name is typed") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ImGuiKey_F7, ImGuiKey_DownArrow, ImGuiKey_Enter});
    REQUIRE(ImGui::GetIO().WantTextInput);
    ui.type("z");
    CHECK(ui.song().modules[1]->name == "z");
    ui.press(ImGuiKey_Z); // For the text, not the pattern.
    CHECK(ui.cell(0, 0).note == 0);
    ui.platform.answer.path = folder.path / "song.tracker";
    ui.press(ctrl | ImGuiKey_S);
    CHECK(std::filesystem::exists(folder.path / "song.tracker"));
}

TEST_CASE("files that can't be opened change nothing") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press(ImGuiKey_Z);
    const auto file = folder.path / "bad.tracker";
    std::ofstream(file) << "nonsense";
    ui.app.open(file);
    ui.frames(3);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK(ui.cell(0, 0) == note(49));
    ui.press(ImGuiKey_Enter);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
}

TEST_CASE("random input does no harm") {
    const tests::TemporaryFolder folder;
    auto keys_used = app::KeyPreset::alternative;
    SUBCASE("alternative") {}
    SUBCASE("SunVox") { keys_used = app::KeyPreset::sunvox; }
    Interface ui(folder.path, keys_used);
    std::mt19937 random(11);
    const auto below = [&](int limit) {
        return static_cast<int>(random() % static_cast<unsigned>(limit));
    };
    auto& io = ImGui::GetIO();
    // Without the keys that ask the platform, which gives no files here.
    std::vector<ImGuiKeyChord> keys;
    for (int key = ImGuiKey_Tab; key <= ImGuiKey_F12; ++key) {
        if (key < ImGuiKey_LeftCtrl || key > ImGuiKey_RightSuper) {
            keys.push_back(key);
        }
    }
    for (int i = 0; i < 2500; ++i) {
        if (below(3) == 0) {
            io.AddMousePosEvent(static_cast<float>(below(1280)), static_cast<float>(below(800)));
        }
        if (below(4) == 0) {
            io.AddMouseButtonEvent(below(3), below(2) == 0);
        }
        if (below(30) == 0) {
            io.AddMouseWheelEvent(0, static_cast<float>(below(5) - 2));
        }
        const auto key = keys[static_cast<std::size_t>(below(static_cast<int>(keys.size())))];
        constexpr std::array<ImGuiKeyChord, 6> modifiers{0, 0, 0, ctrl, shift, alt};
        const auto chord = key | modifiers[static_cast<std::size_t>(below(6))];
        Interface::key(chord, true);
        ui.frame();
        Interface::key(chord, false);
        ui.frame();
        if (ui.platform.player->issues().size() > 10) {
            FAIL("the engine complains");
        }
    }
    CHECK(ui.song().has_module(0));
    while (ui.session().document().history().undo()) {
    }
    CHECK(ui.session().document().history().project()->has_module(0));
}

TEST_CASE("a pattern is moved with the mouse in one step") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    auto& io = ImGui::GetIO();
    const auto area = ui.contents(Panel::timeline);
    const float y = area.position.y + ImGui::GetFontSize() * 2.5F; // Below the ruler.
    io.AddMousePosEvent(60, y);
    ui.frames(2);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ui.frames(2);
    for (int i = 0; i < 20; ++i) {
        io.AddMousePosEvent(60.0F + static_cast<float>(i) * 10, y);
        ui.frame();
    }
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    ui.frames(2);
    CHECK(ui.song().patterns[0].x > 8);
    CHECK(ui.song().patterns[0].x % 4 == 0);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(ui.song().patterns[0].x == 0);
}

TEST_CASE("every layout is reached by keyboard and shows its panels at any text size") {
    using app::LayoutPreset;
    constexpr std::array all{Panel::pattern, Panel::timeline, Panel::modules, Panel::controllers};
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    for (const auto scale_key : {ImGuiKey_None, ImGuiKey_Equal, ImGuiKey_Minus}) {
        for (int i = 0; i < 40 && scale_key != ImGuiKey_None; ++i) {
            ui.press(ctrl | scale_key);
        }
        CAPTURE(ui.app.settings().scale);
        for (int i = 0; i < static_cast<int>(LayoutPreset::count); ++i) {
            CAPTURE(i);
            const auto preset = static_cast<LayoutPreset>(i);
            ui.press(ctrl | (ImGuiKey_1 + i));
            CHECK((app::preset_of(ui.layout()) == preset));
            CHECK(ui.layout().shows(ui.session().focused));
            for (const auto panel : all) {
                CAPTURE(static_cast<int>(panel));
                const auto size = ui.contents(panel).size;
                if (ui.layout().shows(panel)) {
                    CHECK(size.y >= ImGui::GetTextLineHeightWithSpacing() * 2);
                    CHECK(size.x >= ImGui::GetFontSize() * 6);
                } else {
                    CHECK(size.y == 0);
                }
            }
        }
        // In a circle, forwards and backwards.
        ui.press(ctrl | ImGuiKey_PageDown);
        CHECK((app::preset_of(ui.layout()) == LayoutPreset::all));
        ui.press(ctrl | ImGuiKey_PageUp);
        CHECK((app::preset_of(ui.layout()) == LayoutPreset::modules));
    }
    // Going to a hidden panel shows it.
    ui.press(ImGuiKey_F3);
    CHECK(ui.session().focused == Panel::timeline);
    CHECK(ui.layout().shows(Panel::modules));
    CHECK_FALSE(ui.layout().shows(Panel::pattern));
    ui.press(ImGuiKey_F2);
    CHECK(ui.session().focused == Panel::pattern);
    ui.press(ImGuiKey_F7);
    CHECK(ui.session().focused == Panel::controllers);
    CHECK(ui.layout().shows_all());
}

TEST_CASE("dividers hide panels, and the arrangement returns after a restart") {
    const tests::TemporaryFolder folder;
    app::Arrangement layout;
    {
        Interface ui(folder.path);
        const auto upper = [&] { // The empty middle of the toolbar.
            return ImVec2{640, ui.contents(Panel::controllers).position.y -
                                   ImGui::GetFrameHeightWithSpacing() * 1.7F};
        };
        const auto before = ui.layout();
        ui.drag(upper(), {640, upper().y});
        CHECK((ui.layout() == before));
        ui.drag(upper(), {640, upper().y + 60});
        CHECK(ui.layout().pattern > before.pattern);
        CHECK(ui.layout().timeline == before.timeline);
        CHECK(ui.session().focused == Panel::pattern); // It isn't lost.

        // The bar between the controllers and the modules.
        const auto modules = ui.contents(Panel::modules).position;
        const float bar = modules.x - ImGui::GetFontSize() * 0.5F;
        ui.drag({bar, modules.y}, {bar + 100, modules.y});
        CHECK(ui.layout().controllers > before.controllers);
        const auto full = ui.layout();
        ui.drag({bar + 100, modules.y}, {3, modules.y});
        CHECK_FALSE(ui.layout().shows(Panel::controllers));

        ui.drag(upper().y > 0 ? upper() : ImVec2(), {640, 0});
        CHECK((ui.app.settings().full_layout == full));
        layout = ui.layout();
    }
    Interface ui(folder.path);
    CHECK((ui.layout() == layout));
    CHECK(ui.layout().shows(ui.session().focused));
}

TEST_CASE("menus open by keyboard and by mouse") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto open = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); };
    ui.press(ImGuiKey_F10);
    REQUIRE(open());
    ui.press({ImGuiKey_UpArrow, ImGuiKey_Enter}); // Around to the last entry, "Quit".
    CHECK(ui.app.finished());

    const auto patterns = ui.song().patterns.size();
    ui.press({ImGuiKey_F3, shift | ImGuiKey_F10});
    REQUIRE(open());
    ui.press(ImGuiKey_Enter); // "New pattern" is the first one.
    CHECK_FALSE(open());
    CHECK(ui.song().patterns.size() == patterns + 1);
    CHECK(ui.session().focused == Panel::timeline);

    // The button for the main menu is at the upper left.
    auto& io = ImGui::GetIO();
    const float inside = ImGui::GetFrameHeight();
    io.AddMousePosEvent(inside, inside);
    ui.frames(2);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ui.frames(2);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    ui.frames(3);
    CHECK(open());
}

TEST_CASE("the space is shared between the panels") {
    using app::Arrangement;
    const auto sum = [](const auto& sizes) { return sizes[0] + sizes[1] + sizes[2]; };
    for (const float total : {0.5F, 37.0F, 100.0F, 641.0F, 3000.0F}) {
        for (const std::array<std::int32_t, 3> shares :
             {std::array{400, 370, 230}, std::array{1, 998, 1}, std::array{0, 999, 1},
              std::array{0, 0, 1000}, std::array{500, 0, 500}}) {
            const auto sizes = app::distribute(shares, total, 50);
            CHECK(sum(sizes) == doctest::Approx(total));
            for (std::size_t i = 0; i < shares.size(); ++i) {
                CHECK(
                    (shares[i] == 0 ? sizes[i] == 0 : sizes[i] >= std::min(50.0F, total / 3 - 2)));
            }
        }
    }
    CHECK(sum(app::distribute({0, 0, 0}, 100, 10)) == 0);

    CHECK(app::snap_divider(-5, 500, 100) == 0);
    CHECK(app::snap_divider(60, 500, 100) == 100);
    CHECK(app::snap_divider(250, 500, 100) == 250);
    CHECK(app::snap_divider(430, 500, 100) == 400);
    CHECK(app::snap_divider(480, 500, 100) == 500);
    CHECK(app::snap_divider(60, 150, 100) == 0);
    CHECK(app::snap_divider(90, 150, 100) == 150);
    CHECK(app::divider_share(0, 500, 770) == 0);
    CHECK(app::divider_share(0.01F, 500, 770) == 1);
    CHECK(app::divider_share(499.9F, 500, 770) == 769);
    CHECK(app::divider_share(500, 500, 770) == 770);

    // Whatever is hidden, every panel can be shown, and nothing else is hidden by that but what
    // has no room.
    const Arrangement full;
    for (const Arrangement start :
         {Arrangement{0, 1000, 0}, Arrangement{1000, 0, 1000}, Arrangement{1, 999, 1000},
          Arrangement{999, 1, 0}, Arrangement{0, 0, 1000}, Arrangement{0, 0, 0}}) {
        for (const auto panel :
             {Panel::pattern, Panel::timeline, Panel::modules, Panel::controllers}) {
            auto layout = start;
            layout.reveal(panel, full);
            CHECK(layout.valid());
            CHECK(layout.shows(panel));
        }
    }
}

TEST_CASE("supertracks are turned on by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto keeps = [&] {
        return (ui.session().pattern()->appearance & core::Pattern::flag_keep_notes) != 0;
    };
    ui.press(ImGuiKey_F3);
    ui.press(ctrl | ImGuiKey_H); // Only with supertracks.
    CHECK_FALSE(keeps());
    ui.press(ctrl | ImGuiKey_T);
    CHECK(ui.song().has_supertracks());
    ui.press(ctrl | ImGuiKey_H);
    CHECK(keeps());
    ui.press(ctrl | ImGuiKey_H);
    CHECK_FALSE(keeps());
    ui.press(ctrl | ImGuiKey_Z);
    ui.press(ctrl | ImGuiKey_Z);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK_FALSE(ui.song().has_supertracks());
}

TEST_CASE("an instrument is built, automated and turned into a MetaModule by keyboard") {
    const tests::TemporaryFolder folder;
    for (const auto keys : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        Interface ui(folder.path / "settings", keys);
        const auto chord = [&](Action action) { return ui.app.settings().shortcuts[action][0]; };
        const auto add = [&](const char* name) {
            ui.press({chord(Action::focus_modules), ImGuiKey_Insert});
            ui.type(name);
            ui.press(ImGuiKey_Enter);
        };
        // An FM that leads through an Echo, instead of the instrument that was there.
        ui.press({chord(Action::focus_modules), ImGuiKey_Delete});
        add("FM");
        const auto synth = ui.session().module;
        add("Echo");
        const auto echo = ui.session().module;
        REQUIRE(synth != echo);
        REQUIRE(ui.song().modules[synth]->type == "FM");
        REQUIRE(ui.song().modules[echo]->type == "Echo");
        ui.session().edit("Link them", [&](core::Project& next) {
            return core::disconnect(next, synth, 0) && core::connect(next, synth, echo);
        });

        // A note, and the controllers of the Echo in the lines after it.
        ui.session().random_seed = 1; // Some others make the Echo almost silent.
        ui.press({chord(Action::previous_module), chord(Action::focus_pattern), ImGuiKey_Z});
        REQUIRE(ui.session().module == synth);
        CHECK(ui.cell(0, 0).module == synth + 1);
        ui.press({chord(Action::next_module), chord(Action::focus_modules),
                  chord(Action::randomize_module), chord(Action::write_controllers)});
        CHECK(ui.cell(0, 1).module == echo + 1);
        CHECK(ui.cell(0, 1).controller == 1);

        const auto play = [](const core::Project& song) {
            engine::Engine engine(std::make_shared<const core::Project>(song), {});
            engine.start();
            std::vector<float> left(60000);
            std::vector<float> right(left.size());
            engine.render(left, right);
            left.insert(left.end(), right.begin(), right.end());
            return left;
        };
        const auto before = play(ui.song());
        CHECK(std::ranges::any_of(before, [](float value) { return std::fabs(value) > 0.01F; }));
        ui.press({chord(Action::select_all), chord(Action::make_metamodule)});
        CHECK(ui.session().message.empty());
        const auto made = ui.session().module;
        REQUIRE(ui.song().modules[made]->type == "MetaModule");
        const auto after = play(ui.song());
        float difference = 0.0F;
        for (std::size_t i = 0; i < after.size(); ++i) {
            difference = std::max(difference, std::fabs(after[i] - before[i]));
        }
        CHECK(difference < 1e-6F);

        // Saved, and added to another song.
        const auto module = *ui.song().modules[made];
        ui.platform.answer.path = folder.path / "instrument"; // Without an extension.
        ui.press(chord(Action::save_module));
        CHECK(ui.platform.last_kind == FileKind::save_module);
        CHECK(std::filesystem::exists(folder.path / "instrument.trackermodule"));
        ui.platform.answer.path = folder.path / "instrument.trackermodule";
        ui.press(chord(Action::load_module));
        CHECK(ui.platform.last_kind == FileKind::open_module);
        const auto added = ui.session().module;
        REQUIRE(added != made);
        CHECK(ui.song().modules[added]->data == module.data);
        CHECK(ui.song().modules[added]->controllers == module.controllers);
        CHECK(core::connected(ui.song(), added, 0));
    }
}

TEST_CASE("the output can't be saved as a module, nor a song be added as one") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press(ImGuiKey_F4);
    ui.session().select_module(0);
    ui.app.perform(Action::save_module);
    CHECK(ui.platform.dialogs == 0);
    CHECK_FALSE(ui.session().message.empty());
    const auto before = ui.song();
    ui.platform.answer.path = folder.path / "song.tracker";
    ui.app.perform(Action::save_song);
    ui.app.perform(Action::load_module);
    ui.frames(3);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)); // It says why.
    CHECK((ui.song() == before));
}

TEST_CASE("a MIDI controller is assigned and changes the song") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto& module = [&]() -> const core::Module& { return *ui.song().modules[1]; };
    const auto send = [&](std::uint8_t channel, std::uint8_t number, std::uint8_t value) {
        const engine::MidiMessage message{
            {static_cast<std::uint8_t>(0xB0U | channel), number, value}, 3};
        static_cast<void>(ui.platform.player->send_midi(message));
        static_cast<void>(ui.platform.midi->push(message));
        ui.frames(2);
    };
    // Below the name and the row with "Mute".
    ui.press({ImGuiKey_F7, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow});
    const auto before = ui.song();
    const auto initial = module().controllers[0];
    send(2, 74, 10); // Nothing is assigned yet.
    ui.pause();
    CHECK((ui.song() == before));

    const auto open = [&] { // The fifth item. "Reset" is passed over if there is nothing to do.
        ui.app.perform(Action::open_panel_menu);
        ui.frames(3);
        ui.press(ImGuiKey_Home);
        for (int i = 0; i < 5 && !ui.session().show_midi; ++i) {
            if (i == (module().controllers[0] == initial ? 3 : 4)) {
                ui.press(ImGuiKey_Enter);
                break;
            }
            ui.press(ImGuiKey_DownArrow);
        }
        REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    };
    open();
    CHECK(module().midi_controls.empty()); // What came before the window opened doesn't count.
    send(2, 74, 0);
    REQUIRE(module().midi_controls.size() == 1);
    CHECK((module().midi_controls[0] == core::MidiControl{1, 3, 74, 0, 0x8000}));
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));

    // The song follows once the controller rests, in one step.
    const auto assigned = ui.song();
    send(2, 74, 127);
    send(2, 74, 0);
    send(2, 74, 127);
    CHECK((ui.song() == assigned));
    CHECK(ui.session().midi_value(1, 1) == 0x8000);
    ui.pause();
    CHECK_FALSE(ui.session().midi_value(1, 1));
    CHECK(module().controllers[0] == 256);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((ui.song() == assigned));
    // Nothing is lost if the song is saved or undone before that.
    send(2, 74, 127);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((ui.song() == assigned));
    send(2, 74, 127);
    ui.platform.answer.path = folder.path / "song.tracker";
    ui.press(ctrl | ImGuiKey_S);
    const auto saved = formats::read_song(formats::read_file(folder.path / "song.tracker").bytes);
    REQUIRE(saved.value);
    CHECK(saved.value->modules[1]->controllers[0] == 256);

    // Without a device: the check box, which has the focus after "Close" or before it.
    open();
    for (int i = 0; i < 8 && !module().midi_controls.empty(); ++i) {
        ui.press(ImGuiKey_UpArrow);
        ui.press(ImGuiKey_Home);
        ui.press(ImGuiKey_Space);
    }
    CHECK(module().midi_controls.empty());
}

TEST_CASE("notes from MIDI are written into the pattern") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    static_cast<void>(ui.platform.midi->push({{0x90, 60, 100}, 3}));
    static_cast<void>(ui.platform.midi->push({{0x90, 60, 0}, 3})); // The end of the note.
    ui.frames(2);
    auto expected = note(61);
    expected.velocity = 101;
    CHECK(ui.cell(0, 0) == expected);
    CHECK(ui.cell(0, 1).note == 0);
}

TEST_CASE("MIDI devices are chosen by keyboard, and their notes changed") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto midi = [&]() -> const editor::MidiSettings& { return ui.app.settings().sound.midi; };
    ui.platform.receive("Keys", {{0x90, 60, 100}, 3}); // Held while the settings change.
    ui.frames(2);
    CHECK(ui.cell(0, 0).note == 61);
    ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter, ImGuiKey_UpArrow});
    for (int i = 0; i < 6; ++i) { // To "MIDI".
        ui.press({ImGuiKey_RightArrow, ImGuiKey_Space});
    }
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space});
    REQUIRE_FALSE(midi().every_device);
    CHECK(midi().devices[0].port == "Keys"); // What is there, and each name once.
    CHECK(midi().devices[1].port == "Pads");
    CHECK(midi().devices[2].port.empty());
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_Home, ImGuiKey_Enter});
    CHECK(midi().devices[0].port.empty());
    ui.press({ImGuiKey_RightArrow, ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_DownArrow,
              ImGuiKey_DownArrow, ImGuiKey_Enter});
    CHECK(midi().devices[1].channel == 2);
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK((app::load_settings(folder.path / "settings.json").sound.midi == midi()));
    CHECK((ui.platform.filter == midi()));

    ui.frames(60);
    ui.loudest = 0.0F;
    ui.frames(10);
    CHECK(ui.loudest < 0.001F); // The held note has ended.
    ui.press(ImGuiKey_F2);
    ui.platform.receive("Keys", {{0x91, 62, 100}, 3});
    ui.platform.receive("Pads", {{0x90, 63, 100}, 3});
    ui.platform.receive("Pads", {{0x91, 64, 100}, 3});
    ui.frames(2);
    CHECK(ui.cell(0, 1).note == 65);
    CHECK(ui.cell(0, 2).note == 0);
}

TEST_CASE("another device starts the song and ends a recording") {
    const tests::TemporaryFolder folder;
    app::Settings settings;
    settings.sound.midi.sync_port = "Pads";
    REQUIRE(app::save_settings(settings, folder.path / "settings.json").empty());
    Interface ui(folder.path);
    ui.platform.receive("Keys", {{0xFA, 0, 0}, 1}); // Not the chosen one.
    ui.frames(3);
    CHECK_FALSE(ui.session().status().playing);
    ui.platform.receive("Pads", {{0xFA, 0, 0}, 1});
    ui.frames(3);
    CHECK(ui.session().status().playing);
    ui.platform.receive("Pads", {{0xFC, 0, 0}, 1});
    ui.frames(3);
    CHECK_FALSE(ui.session().status().playing);

    ui.session().toggle_recording();
    ui.frames(3);
    REQUIRE(ui.session().recording());
    ui.platform.receive("Pads", {{0xFC, 0, 0}, 1});
    ui.frames(3);
    CHECK_FALSE(ui.session().recording());
    CHECK_FALSE(ui.session().status().playing);

    // The song decides whether that is possible.
    ui.press(ctrl | ImGuiKey_P);
    REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    for (int i = 0; i < 12 && (ui.song().sync & core::Project::sync_transport) != 0; ++i) {
        ui.press(ImGuiKey_DownArrow);
        if (i >= 5) {
            ui.press(ImGuiKey_Space);
        }
    }
    CHECK(ui.song().sync == 8);
    ui.press(ImGuiKey_Escape);
    ui.platform.receive("Pads", {{0xFA, 0, 0}, 1});
    ui.frames(3);
    CHECK_FALSE(ui.session().status().playing);
}

TEST_CASE("a module plays a MIDI channel while another one is selected") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    using When = core::MidiNotes::When;
    ui.session().edit("Test", [](core::Project& next) {
        next.modules.push_back(next.modules[1]);
        return core::connect(next, next.modules.size() - 1, 0);
    });
    const auto other = ui.song().modules.size() - 1;
    ui.session().select_module(other);
    const auto before = ui.song();
    ui.session().show_module_properties = true;
    ui.frames(4);
    REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    // The dialog begins with the name, and these settings come near its end.
    const auto notes = [&] { return ui.song().modules[other]->midi_notes; };
    for (int i = 0; i < 20 && notes().when == When::selected; ++i) {
        ui.press(ImGuiKey_DownArrow);
        if (ImGui::GetIO().WantTextInput) {
            continue;
        }
        ui.press({ImGuiKey_Space, ImGuiKey_Home, ImGuiKey_DownArrow, ImGuiKey_Enter});
        if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
            break;
        }
    }
    CHECK(notes().when == When::always);
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_Home, ImGuiKey_DownArrow,
              ImGuiKey_DownArrow, ImGuiKey_Enter});
    CHECK(notes().channel == 2);
    // The device that it plays follows.
    const auto output = [&] { return ui.song().modules[other]->midi_output; };
    CHECK(ui.platform.played.empty());
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_Home, ImGuiKey_DownArrow,
              ImGuiKey_DownArrow, ImGuiKey_Enter});
    CHECK(output().port == "Drums"); // Each name is there once.
    CHECK(ui.platform.played == std::vector<std::string>{"Drums"});
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    ui.session().edit("Test", [&](core::Project& next) { next.modules[other]->midi_output = {}; });
    CHECK(ui.platform.played.empty());

    ui.session().select_module(1);
    ui.session().focus_request = Panel::pattern;
    ui.frames(3);
    ui.platform.receive("Keys", {{0x90, 60, 100}, 3});
    ui.platform.receive("Keys", {{0x91, 62, 100}, 3}); // Both play it; the selected one writes.
    ui.frames(2);
    CHECK(ui.cell(0, 0).module == 2);
    CHECK(ui.cell(0, 1).module == 2);
    ui.session().edit("Test", [](core::Project& next) { next.modules[1]->midi_notes.channel = 1; });
    ui.platform.receive("Keys", {{0x91, 64, 100}, 3});
    ui.platform.receive("Keys", {{0x92, 65, 100}, 3}); // Nobody plays this one.
    ui.frames(2);
    CHECK(ui.cell(0, 2).note == 65);
    CHECK(ui.cell(0, 2).module == other + 1);
    CHECK(ui.cell(0, 3).note == 0);
}

TEST_CASE("sound from outside is only recorded for a song with an Input module") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto add_input = [&] {
        ui.session().edit("Add", [](core::Project& next) {
            next.modules.emplace_back(tests::make_synth("Input"));
        });
        ui.frames(2);
    };
    add_input();
    CHECK_FALSE(ui.platform.sound.listen); // Off until the user turns it on.
    auto sound = ui.app.settings().sound;
    sound.listen = true;
    sound.input = "Line";
    ui.session().set_sound(sound);
    CHECK(ui.platform.sound.listen);
    CHECK(ui.platform.sound.input == "Line");
    ui.session().undo();
    ui.frames(2);
    CHECK_FALSE(ui.platform.sound.listen);
    ui.session().redo();
    ui.frames(2);
    CHECK(ui.platform.sound.listen);
    REQUIRE(ui.platform.player != nullptr);
}

TEST_CASE("a Sampler records what it gets, in one step for undo") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    auto& session = ui.session();
    session.edit("Add", [](core::Project& next) {
        next = tests::make_song({tests::make_output({2}), tests::make_generator({}),
                                 editor::make_module(*editor::find_module_type("Sampler"))});
    });
    session.select_module(2);
    ui.frames(2);
    session.toggle_sound_recording();
    CHECK(session.message.starts_with("Connect another module"));
    session.edit("Connect", [](core::Project& next) { next.modules[2]->inputs = {1}; });
    ui.frames(2);
    const auto before = ui.song();
    const auto sample = [&] { return editor::read_sample(*session.project().modules[2], 0); };

    // Silence changes nothing.
    session.toggle_sound_recording();
    ui.frames(3);
    REQUIRE(session.sound_take(2) != nullptr);
    CHECK(session.sound_take(2)->values.empty());
    session.toggle_sound_recording();
    ui.frames(3);
    CHECK(session.sound_take(2) == nullptr);
    CHECK((ui.song() == before));
    CHECK(session.message.starts_with("Nothing was recorded"));

    session.toggle_sound_recording();
    session.select_module(1);
    session.press(61);
    ui.frames(10);
    session.release(61);
    session.select_module(2);
    session.toggle_sound_recording();
    ui.frames(3);
    CHECK(session.message.starts_with("Recorded 0."));
    REQUIRE(sample());
    CHECK(sample()->frames() > 6000);
    CHECK(sample()->frames() < 10000);
    session.undo();
    CHECK((ui.song() == before));
    session.redo();
    CHECK(sample());
    session.undo();
    ui.frames(2);

    // What needs the whole song ends a recording first. The rest of it is ignored.
    session.toggle_sound_recording();
    session.select_module(1);
    session.press(61);
    ui.frames(10);
    session.settle();
    CHECK(session.sound_take(2) == nullptr);
    REQUIRE(sample());
    const auto frames = sample()->frames();
    ui.frames(5);
    CHECK(sample()->frames() == frames);
}

TEST_CASE("the driver, the rate and the log are found in the settings") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto sound = [&]() -> const app::SoundSettings& { return ui.app.settings().sound; };
    CHECK(ui.platform.sound.sample_rate == 48000);
    ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter, ImGuiKey_UpArrow});
    for (int i = 0; i < 4; ++i) { // To "Sound".
        ui.press({ImGuiKey_RightArrow, ImGuiKey_Space});
    }
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_End, ImGuiKey_Enter});
    CHECK(sound().driver == "Second");
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_End, ImGuiKey_Enter});
    CHECK(sound().output == "Three"); // The list is that of the driver.
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_End, ImGuiKey_Enter});
    CHECK(sound().sample_rate == 96000);
    CHECK((ui.platform.sound == sound()));
    CHECK_FALSE(sound().listen);
    ui.press(
        {ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_End, ImGuiKey_Enter});
    CHECK(sound().listen);
    CHECK(sound().input == "Microphone");
    CHECK_FALSE(ui.platform.sound.listen); // Nothing in the song wants it.
    CHECK(ui.session().project() == ui.song());
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK((app::load_settings(folder.path / "settings.json").sound == sound()));

    // A recording isn't lost when the rate changes, and the new player plays.
    ui.press(ImGuiKey_F2); // Away from the dialog's last key.
    ui.session().toggle_recording();
    ui.frames(3);
    ui.platform.receive("Keys", {{0x90, 60, 100}, 3});
    ui.frames(3);
    const auto patterns = ui.song().patterns.size();
    auto other = sound();
    other.set_sample_rate(44100);
    ui.session().set_sound(other);
    CHECK_FALSE(ui.session().recording());
    CHECK(ui.song().patterns.size() == patterns + 1);
    CHECK_FALSE(ui.session().status().playing);
    ui.loudest = 0.0F;
    ui.platform.receive("Keys", {{0x90, 60, 100}, 3});
    ui.frames(5);
    CHECK(ui.loudest > 0.001F);

    const auto logged = [&](const char* text) {
        return std::ranges::count_if(ui.app.log(), [&](const std::string& line) {
            return line.find(text) != std::string::npos;
        });
    };
    CHECK(logged("Sound: test") == 1);
    CHECK(logged("Recorded 1 notes") == 1);
    for (int i = 0; i < 600; ++i) {
        ui.session().message = std::format("Line {}", i);
        ui.frame();
    }
    CHECK(ui.app.log().size() == 500);
    CHECK(logged("Line 599") == 1);
}

TEST_CASE("the size of the window is kept, but not that of a maximized one") {
    const tests::TemporaryFolder folder;
    {
        Interface ui(folder.path);
        ui.app.keep_window(1000, 700, false);
        ui.app.keep_window(1920, 1080, true);
    }
    const auto window = app::load_settings(folder.path / "settings.json").window;
    CHECK(window.width == 1000);
    CHECK(window.height == 700);
    CHECK(window.maximized);
}

TEST_CASE("help and the notices are shown by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press(ctrl | ImGuiKey_F1);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK(ui.session().focused == Panel::pattern);
    ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter});
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    ui.press(ImGuiKey_1);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));

    CHECK(app::licence_text().starts_with("BSD 3-Clause License"));
    CHECK(app::third_party_text().find("Alex Zolotov") != std::string_view::npos);
    CHECK(app::third_party_text().ends_with(".\n"));
    for (const auto preset : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        app::Shortcuts shortcuts(preset);
        for (const auto& topic : app::help_topics()) {
            const auto shown = app::help_text(topic.text, shortcuts);
            CAPTURE(shown);
            CHECK(shown.find('[') == std::string::npos); // Every action exists.
        }
        shortcuts.set(Action::undo, 0, 0);
        CHECK(app::help_text("[undo], [none], [", shortcuts) == "\"Undo\" in the menus, [none], [");
    }
}

TEST_CASE("the modules of a song are exported one by one") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path / "settings");
    ui.press(ImGuiKey_Z);
    const auto files = editor::export_files(ui.song(), folder.path / "song.wav", true);
    REQUIRE(files.size() == 1);
    ui.platform.answer.path = folder.path / "song.wav";
    ui.press({ctrl | ImGuiKey_E, ImGuiKey_UpArrow, ImGuiKey_Space, ImGuiKey_1});
    for (int i = 0; i < 5000 && !std::filesystem::exists(files[0].path); ++i) {
        ui.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(std::filesystem::exists(files[0].path));
    CHECK_FALSE(std::filesystem::exists(folder.path / "song.wav"));
}

TEST_CASE("the interface works at every text size") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    for (int i = 0; i < 40; ++i) {
        ui.press(ctrl | ImGuiKey_Equal);
    }
    CHECK(ui.app.settings().scale == app::Settings::max_scale);
    ui.press(ImGuiKey_Z);
    CHECK(ui.cell(0, 0) == note(49));
    for (int i = 0; i < 40; ++i) {
        ui.press(ctrl | ImGuiKey_Minus);
    }
    CHECK(ui.app.settings().scale == app::Settings::min_scale);
    ImGui::GetIO().DisplaySize = {60, 40}; // Smaller than any panel.
    ui.frames(5);
}

TEST_CASE("the targets of a MultiCtl can be chosen by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ImGui::GetIO().DisplaySize = {2560, 1600}; // So that the buttons are in one row.
    REQUIRE(ui.session().edit("Add a MultiCtl", [](core::Project& next) {
        const auto slot =
            core::add_module(next, editor::make_module(*editor::find_module_type("MultiCtl")));
        return slot && core::connect(next, *slot, 1);
    }));
    ui.session().select_module(2);
    ui.press(ImGuiKey_F7);
    // Down to the end of the panel, and up again over the curve with its two bars.
    const auto target = [&] { return editor::read_targets(*ui.song().modules[2])[0]; };
    for (int i = 0; i < 30; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    for (int i = 0; i < 5; ++i) {
        ui.press(ImGuiKey_LeftArrow);
    }
    ui.press({ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_UpArrow});
    ui.press({ImGuiKey_Space, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Space});
    CHECK(target().controller == 2);
    ui.press({ImGuiKey_RightArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space});
    CHECK(target().min > 0);
    CHECK(target().max == 0x8000);
}

TEST_CASE("curves are drawn with the mouse and by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ImGui::GetIO().DisplaySize = {2560, 2400}; // So that nothing has to scroll.
    for (const char* type : {"MultiSynth", "WaveShaper", "MultiCtl", "Analog generator", "FMX"}) {
        REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
            return core::add_module(next, editor::make_module(*editor::find_module_type(type)))
                .has_value();
        }));
    }
    const auto curve = [&](std::size_t slot, std::size_t number = 0) {
        const auto& module = *ui.song().modules[slot];
        return editor::read_curve(module, editor::curves_of(module.type)[number]);
    };
    // Every one of them can be shown.
    for (const std::size_t slot : {4U, 5U, 6U, 2U, 3U}) {
        ui.session().select_module(slot);
        ui.frames(3);
    }

    // Down to the row of buttons, and to its first one.
    const auto original = curve(3);
    ui.press(ImGuiKey_F7);
    for (int i = 0; i < 20; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    for (int i = 0; i < 5; ++i) {
        ui.press(ImGuiKey_LeftArrow);
    }
    // A line from point 0 to a later one, which gets another value.
    ui.press({ImGuiKey_Space, ImGuiKey_UpArrow, ImGuiKey_UpArrow});
    ui.press({ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_RightArrow, ImGuiKey_Space});
    const auto& context = *ImGui::GetCurrentContext();
    auto& window = *context.NavWindow;
    const auto point_bar = ImGui::WindowRectRelToAbs(&window, window.NavRectRel[0]);
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_RightArrow,
              ImGuiKey_RightArrow, ImGuiKey_Space});
    const auto typed = curve(3);
    const auto point =
        static_cast<std::size_t>(std::ranges::mismatch(typed, original).in1 - typed.begin());
    REQUIRE(point > 1);
    REQUIRE(point < typed.size());
    CHECK(typed[point] > original[point]);
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space});
    const auto drawn = curve(3);
    CHECK(drawn[0] == original[0]);
    CHECK(drawn[1] > original[1]);
    CHECK(drawn[point] == typed[point]);
    CHECK(drawn[point + 1] == original[point + 1]);
    ui.press(ctrl | ImGuiKey_Z); // The line is a step of its own.
    CHECK(curve(3) == typed);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(curve(3) == original);

    // A stroke with the mouse leaves no gaps, and is one step.
    const float height = context.FontSize * 8;
    const float bottom = point_bar.Min.y - context.Style.ItemSpacing.y;
    const float left = window.Pos.x + context.Style.WindowPadding.x;
    ui.drag({left + 60, bottom - height / 4}, {left + 400, bottom - height / 4});
    const auto stroke = curve(3);
    const auto level = std::ranges::count_if(
        stroke, [](auto value) { return std::abs(value - 65535 / 4) < 1500; });
    CHECK(level > 40);
    CHECK(stroke.front() == original.front());
    CHECK(stroke.back() == original.back());
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(curve(3) == original);

    // The scale of a MultiSynth, without C# and with it again.
    ui.session().select_module(2);
    ui.press({ImGuiKey_F4, ImGuiKey_F7});
    for (int i = 0; i < 40; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    for (int i = 0; i < 5; ++i) {
        ui.press(ImGuiKey_LeftArrow);
    }
    // Over the buttons and bars to the list of curves.
    ui.press({ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Space,
              ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Space});
    for (int i = 0; i < 6; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    for (int i = 0; i < 14; ++i) {
        ui.press(ImGuiKey_LeftArrow);
    }
    ui.press({ImGuiKey_RightArrow, ImGuiKey_Space});
    CHECK(editor::scale_of_curve(editor::curves_of("MultiSynth")[2], curve(2, 2)) == 0xFFD);
    ui.press(ImGuiKey_Space);
    CHECK(editor::scale_of_curve(editor::curves_of("MultiSynth")[2], curve(2, 2)) == 0xFFF);
}

TEST_CASE("the envelopes of a Sampler are changed with the mouse and by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ImGui::GetIO().DisplaySize = {2560, 2400}; // So that nothing has to scroll.
    REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
        return core::add_module(next, editor::make_module(*editor::find_module_type("Sampler")))
            .has_value();
    }));
    ui.session().select_module(2);
    const auto envelope = [&] {
        return editor::read_envelope(*ui.song().modules[2], editor::EnvelopeKind::volume);
    };
    const auto original = envelope();
    REQUIRE(original.points.size() == 2);

    // Down to the end of the panel, then up over the eight bars of the instrument to the buttons.
    ui.press(ImGuiKey_F7);
    for (int i = 0; i < 60; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    for (int i = 0; i < 8; ++i) {
        ui.press(ImGuiKey_UpArrow);
    }
    for (int i = 0; i < 5; ++i) {
        ui.press(ImGuiKey_LeftArrow);
    }
    ui.press(ImGuiKey_Space); // Add a point.
    REQUIRE(envelope().points.size() == 3);
    CHECK((envelope().points[1] == editor::EnvelopePoint{4, 32}));
    ui.press({ImGuiKey_RightArrow, ImGuiKey_RightArrow, ImGuiKey_Space}); // Sustain here.
    CHECK(envelope().sustain == 1);
    ui.press({ImGuiKey_RightArrow, ImGuiKey_Space}); // Loop from here.
    CHECK(envelope().looped);
    CHECK(envelope().loop_start == 1);
    CHECK(envelope().loop_end == 1);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK_FALSE(envelope().looped);
    for (int i = 0; i < 5; ++i) {
        ui.press(ImGuiKey_LeftArrow);
    }
    // The bars for its level and tick.
    ui.press({ImGuiKey_UpArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space});
    CHECK(envelope().points[1].level > 32);
    ui.press({ImGuiKey_UpArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space});
    CHECK(envelope().points[1].tick > 4);
    ui.press(ImGuiKey_UpArrow);

    // The mouse: the picture is above the bar for the point.
    const auto& context = *ImGui::GetCurrentContext();
    auto& window = *context.NavWindow;
    const auto bar = ImGui::WindowRectRelToAbs(&window, window.NavRectRel[0]);
    const float unit = context.FontSize;
    const float bottom = bar.Min.y - context.Style.ItemSpacing.y - unit * 0.4F;
    const float left = window.Pos.x + context.Style.WindowPadding.x + unit * 0.4F;
    const float right = window.InnerRect.Max.x - context.Style.WindowPadding.x - unit * 0.4F;
    const auto place = [&](float tick, float level) { // 32 ticks are shown.
        return ImVec2{left + (right - left) * tick / 32, bottom - (8 - 0.8F) * unit * level / 64};
    };
    const auto before = envelope();
    ui.click(place(24, 32)); // A single click adds nothing.
    CHECK((envelope() == before));
    ui.double_click(place(24, 32));
    REQUIRE(envelope().points.size() == 4);
    CHECK(std::abs(envelope().points[3].tick - 24) <= 1);
    CHECK(std::abs(envelope().points[3].level - 32) <= 2);
    const auto added = envelope();
    ui.drag(place(24, 32), place(16, 64));
    CHECK(std::abs(envelope().points[3].tick - 16) <= 1);
    CHECK(envelope().points[3].level >= 62);
    ui.press(ctrl | ImGuiKey_Z); // One step.
    CHECK((envelope() == added));
    ui.double_click(place(24, 32));
    CHECK((envelope() == before));
}

TEST_CASE("the effect inside a Sampler is chosen, changed, saved and loaded") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path / "settings");
    ImGui::GetIO().DisplaySize = {2560, 4000}; // So that nothing has to scroll.
    REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
        return core::add_module(next, editor::make_module(*editor::find_module_type("Sampler")))
            .has_value();
    }));
    ui.session().select_module(2);
    const auto effect = [&] { return editor::read_effect(*ui.song().modules[2]); };
    const auto envelope = [&](editor::EnvelopeKind kind) {
        return editor::read_envelope(*ui.song().modules[2], kind);
    };
    // The panel's IDs belong to the module.
    const auto activate = [&](std::initializer_list<const char*> path) {
        ui.press(ImGuiKey_F7);
        constexpr int slot = 2;
        auto id = ImHashData(&slot, sizeof slot, ImGui::GetCurrentContext()->NavWindow->ID);
        for (const char* name : path) {
            id = ImHashStr(name, 0, id);
        }
        ImGui::ActivateItemByID(id);
        ui.frames(3);
    };

    activate({"effect", "##type"});
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space}); // The first one after "none".
    REQUIRE(effect());
    const auto first = effect()->type;
    CHECK(editor::uses_effect(*ui.song().modules[2]));
    ui.press(ctrl | ImGuiKey_Z);
    CHECK_FALSE(effect());
    ui.press(ctrl | ImGuiKey_Y);
    REQUIRE(effect());
    CHECK(effect()->type == first);
    CHECK(first == "Amplifier");

    const auto before = *effect();
    activate({"effect", "Load a module..."}); // Nothing is chosen.
    CHECK(ui.platform.last_kind == FileKind::open_module);
    CHECK((*effect() == before));
    ui.platform.answer.path = folder.path / "effect";
    activate({"effect", "Save it as..."});
    CHECK(ui.platform.last_kind == FileKind::save_module);
    CHECK(ui.session().message.empty());
    CHECK(std::filesystem::exists(folder.path / "effect.trackermodule"));
    constexpr int controller = 0;
    const auto slider = [&] {
        constexpr int slot = 2;
        const auto panel = ImHashStr(
            "effect", 0, ImHashData(&slot, sizeof slot, ImGui::GetCurrentContext()->NavWindow->ID));
        return ImHashStr("##value", 0, ImHashData(&controller, sizeof controller, panel));
    };
    ImGui::ActivateItemByID(slider());
    ui.frames(3);
    ui.press({ImGuiKey_RightArrow, ImGuiKey_Space});
    CHECK_FALSE((*effect() == before));
    CHECK(effect()->type == first);
    ui.platform.answer.path = folder.path / "effect.trackermodule";
    activate({"effect", "Load a module..."});
    CHECK((*effect() == before));

    // The list of envelopes has those of the effect at its end.
    activate({"instrument", "envelopes", "##which"});
    ui.press({ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Space});
    activate({"instrument", "envelopes", "##moves"});
    ui.press({ImGuiKey_DownArrow, ImGuiKey_Space});
    CHECK(envelope(editor::EnvelopeKind::effect_1).controller == 1);

    activate({"effect", "##type"});
    ui.press({ImGuiKey_UpArrow, ImGuiKey_Space});
    CHECK_FALSE(effect());
    CHECK_FALSE(envelope(editor::EnvelopeKind::effect_1).on);

    // A module that makes its own sound is refused.
    const auto generator =
        formats::write_module(editor::make_module(*editor::find_module_type("Generator")));
    REQUIRE(formats::replace_file(ui.platform.answer.path, generator.bytes).empty());
    activate({"effect", "Load a module..."});
    CHECK_FALSE(effect());
    CHECK(ui.session().message == "Only a module that changes sound can be the effect");
}

TEST_CASE("the envelopes of ADSR and FMX are drawn and changed with the mouse") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ImGui::GetIO().DisplaySize = {2560, 4000}; // So that nothing has to scroll.
    for (const char* type : {"ADSR", "FMX"}) {
        REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
            return core::add_module(next, editor::make_module(*editor::find_module_type(type)))
                .has_value();
        }));
    }
    const auto envelope = [&](std::size_t number = 0) {
        const auto& module = *ui.song().modules[ui.session().module];
        const auto& controllers = editor::find_module_type(module.type)->controllers;
        editor::AdsrEnvelope result;
        for (std::size_t i = 0; i < editor::adsr_settings; ++i) {
            result.values[i] = editor::controller_value(
                module, controllers[editor::adsr_controller(module.type, number, i)]);
        }
        return result;
    };
    // The picture is above the widget that has the focus.
    const auto place_above = [&](editor::AdsrPoint point) {
        const auto& context = *ImGui::GetCurrentContext();
        auto& window = *context.NavWindow;
        const auto bar = ImGui::WindowRectRelToAbs(&window, window.NavRectRel[0]);
        const float unit = context.FontSize;
        const float bottom = bar.Min.y - context.Style.ItemSpacing.y - unit * 0.4F;
        const float left = window.Pos.x + context.Style.WindowPadding.x + unit * 0.4F;
        const float right = window.InnerRect.Max.x - context.Style.WindowPadding.x - unit * 0.4F;
        const float shown = 375 * 1.25F; // Three times 100 ms, and a quarter for the note.
        return ImVec2{left + (right - left) * point.time / shown,
                      bottom - (5 - 0.8F) * unit * point.level};
    };
    const auto to_first_bar = [&](int down) {
        ui.press({ImGuiKey_F4, ImGuiKey_F7});
        for (int i = 0; i < 160; ++i) {
            ui.press(ImGuiKey_UpArrow);
        }
        for (int i = 0; i < down; ++i) {
            ui.press(ImGuiKey_DownArrow);
        }
    };
    using editor::AdsrSetting;

    ui.session().select_module(2);
    to_first_bar(2); // Over the name and the switches.
    const auto attack = place_above({100, 1.0F});
    const auto decay = place_above({200, 0.5F});
    const auto release = place_above({375, 0.0F});
    const auto decay_to = place_above({250, 0.75F});
    const auto release_to = place_above({425, 0.0F});
    const auto original = envelope();
    ui.click(attack);                           // A click alone changes nothing.
    ui.drag(place_above({30, 0.9F}), decay_to); // Nor does a movement beside the points.
    CHECK(envelope() == original);
    ui.drag(decay, decay_to);
    CHECK(std::abs(envelope()[AdsrSetting::decay] - 150) <= 2);
    CHECK(std::abs(envelope()[AdsrSetting::sustain_level] - 24576) <= 300);
    CHECK(envelope()[AdsrSetting::attack] == 100);
    CHECK(envelope()[AdsrSetting::release] == 100);
    ui.press(ctrl | ImGuiKey_Z); // One step.
    CHECK(envelope() == original);
    ui.drag(release, release_to);
    CHECK(std::abs(envelope()[AdsrSetting::release] - 150) <= 2);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(envelope() == original);
    ui.drag(attack, place_above({-20, 0.0F}));
    CHECK(envelope()[AdsrSetting::attack] == 0);

    // An FMX has one for each operator, which is chosen above the picture.
    ui.session().select_module(3);
    to_first_bar(2);
    ui.press({ImGuiKey_Space, ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_DownArrow});
    const auto from = place_above({100, 1.0F});
    const auto to = place_above({50, 1.0F});
    ui.drag(from, to);
    CHECK(envelope(0) == original);
    CHECK(std::abs(envelope(1)[AdsrSetting::attack] - 50) <= 2);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(envelope(1) == original);
    // It also follows the controllers: here, to the volume of operator 3.
    to_first_bar(3 + modules::Fmx::op_volume + 2);
    ui.drag(from, to);
    CHECK(envelope(1) == original);
    CHECK(std::abs(envelope(2)[AdsrSetting::attack] - 50) <= 2);
}

TEST_CASE("the picture of a sample is zoomed with the mouse and by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ImGui::GetIO().DisplaySize = {2560, 2400}; // So that nothing has to scroll.
    constexpr std::size_t length = 8000;
    REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
        auto module = editor::make_module(*editor::find_module_type("Sampler"));
        editor::Sample sample;
        for (std::size_t i = 0; i < length; ++i) {
            sample.values.push_back(static_cast<float>(i) / length);
        }
        sample.format = editor::SampleFormat::float32;
        REQUIRE(editor::write_sample(module, 0, sample));
        return core::add_module(next, std::move(module)).has_value();
    }));
    ui.session().select_module(2);
    const auto sample = [&] { return *editor::read_sample(*ui.song().modules[2], 0); };
    const auto& context = *ImGui::GetCurrentContext();
    /// Goes down until the first widget of a row has the focus.
    const auto go_to = [&](const char* row) {
        ui.press(ImGuiKey_F7);
        for (int i = 0; i < 40; ++i) {
            ui.press(ImGuiKey_UpArrow);
        }
        constexpr int slot = 2; // The panel's IDs belong to the module.
        const auto id = ImHashStr(row, 0, ImHashData(&slot, sizeof slot, context.NavWindow->ID));
        for (int i = 0; i < 40; ++i) {
            if (context.NavId == id) {
                break;
            }
            ui.press(ImGuiKey_DownArrow);
            REQUIRE(i < 39);
        }
    };
    go_to("Zoom in");
    auto& window = *context.NavWindow;
    const auto button = ImGui::WindowRectRelToAbs(&window, window.NavRectRel[0]);
    const float y = button.Min.y - context.Style.ItemSpacing.y - context.FontSize * 3;
    const float left = window.WorkRect.Min.x;
    const float width = window.WorkRect.GetWidth();
    const auto place = [&](float part) { return ImVec2{left + width * part, y}; };
    const auto wheel = [&](ImVec2 at, float steps, ImGuiKeyChord modifier) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(at.x, at.y - 1); // After keys, the mouse only counts once it moves.
        ui.frames(2);
        io.AddMousePosEvent(at.x, at.y);
        Interface::hold(modifier, true);
        ui.frames(2);
        io.AddMouseWheelEvent(0.0F, steps);
        ui.frames(2);
        Interface::hold(modifier, false);
        ui.frames(2);
    };
    /// Which frames are left if the selection is cropped. Restores the sample.
    const auto selected = [&] {
        go_to("Crop");
        ui.press(ImGuiKey_Space);
        const auto cropped = sample();
        ui.press(ctrl | ImGuiKey_Z);
        REQUIRE(sample().frames() == length);
        return std::pair{std::lround(cropped.values.front() * length), cropped.frames()};
    };
    const auto near = [](auto value, double expected, double tolerance) {
        return std::abs(static_cast<double>(value) - expected) <= tolerance;
    };

    // A quarter is shown, from the middle on.
    wheel(place(0.0F), 4.0F, ctrl);
    wheel(place(0.5F), -16.0F, shift);
    ui.drag(place(0.25F), place(0.75F));
    const auto [first, count] = selected();
    CHECK(near(first, 4500, 20));
    CHECK(near(count, 1000, 20));

    // Cropping showed everything again. The wheel alone doesn't zoom.
    wheel(place(0.5F), 4.0F, 0);
    ui.drag(place(0.25F), place(0.75F));
    CHECK(near(selected().second, 4000, 60));

    // By keyboard: zoom in twice around the middle, then go to the beginning.
    go_to("Zoom in");
    ui.press({ImGuiKey_Space, ImGuiKey_Space});
    ui.drag(place(0.0F), place(1.0F));
    const auto [middle, quarter] = selected();
    CHECK(near(middle, 3000, 20));
    CHECK(near(quarter, 2000, 20));
}

TEST_CASE("a Vorbis player loads a file") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path / "settings");
    ImGui::GetIO().DisplaySize = {2560, 2400}; // So that nothing has to scroll.
    REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
        return core::add_module(next,
                                editor::make_module(*editor::find_module_type("Vorbis player")))
            .has_value();
    }));
    ui.session().select_module(2);
    const auto load = [&](const std::vector<std::byte>& bytes) {
        ui.platform.answer.path = folder.path / "sound";
        REQUIRE(formats::replace_file(ui.platform.answer.path, bytes).empty());
        ui.press(ImGuiKey_F7);
        constexpr int slot = 2; // The panel's IDs belong to the module.
        ImGui::ActivateItemByID(
            ImHashStr("Load an OGG file...", 0,
                      ImHashData(&slot, sizeof slot, ImGui::GetCurrentContext()->NavWindow->ID)));
        const int dialogs = ui.platform.dialogs;
        ui.frames(3);
        REQUIRE(ui.platform.dialogs == dialogs + 1);
        CHECK(ui.platform.last_kind == FileKind::open_ogg);
    };
    const auto file = tests::read_test_file("tones.ogg");
    load(file);
    CHECK(std::ranges::equal(editor::vorbis_file(*ui.song().modules[2]), file));
    load(std::vector<std::byte>(10));
    CHECK(ui.session().message == "this isn't an OGG file");
    CHECK(std::ranges::equal(editor::vorbis_file(*ui.song().modules[2]), file));
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(editor::vorbis_file(*ui.song().modules[2]).empty());
}

TEST_CASE("the notes of a sample are chosen by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ImGui::GetIO().DisplaySize = {2560, 2400};
    REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
        auto module = editor::make_module(*editor::find_module_type("Sampler"));
        editor::Sample sample;
        sample.values.assign(100, 0.5F);
        for (std::size_t i = 0; i < 2; ++i) {
            REQUIRE(editor::write_sample(module, i, sample));
        }
        REQUIRE(editor::use_for_all_notes(module, 1));
        return core::add_module(next, std::move(module)).has_value();
    }));
    ui.session().select_module(2);
    const auto go_to_button = [&] {
        ui.press(ImGuiKey_F7);
        for (int i = 0; i < 70; ++i) {
            ui.press(ImGuiKey_DownArrow);
        }
        // Over the instrument, the envelopes' buttons and bars, their switches and their list.
        for (int i = 0; i < 8 + 3 + 2 + 1 + 1; ++i) {
            ui.press(ImGuiKey_UpArrow);
        }
        ui.press(ImGuiKey_UpArrow);
    };
    go_to_button();
    // Above it, the bar for the last note goes down.
    ui.press({ImGuiKey_UpArrow, ImGuiKey_Space, ImGuiKey_LeftArrow, ImGuiKey_Space,
              ImGuiKey_DownArrow, ImGuiKey_Space});
    auto samples = editor::samples_of_notes(*ui.song().modules[2]);
    CHECK(samples.front() == 0);
    CHECK(samples.back() == 1);

    // The same with the mouse, on the picture above the bar for the first note.
    ui.press({ImGuiKey_UpArrow, ImGuiKey_UpArrow});
    const auto& context = *ImGui::GetCurrentContext();
    auto& window = *context.NavWindow;
    const auto bar = ImGui::WindowRectRelToAbs(&window, window.NavRectRel[0]);
    const float y = bar.Min.y - context.Style.ItemSpacing.y - context.FontSize;
    const float left = window.Pos.x + context.Style.WindowPadding.x;
    const float width = (window.InnerRect.Max.x - context.Style.WindowPadding.x - left) / 96;
    REQUIRE(ui.session().edit("All", [&](core::Project& next) {
        return editor::use_for_all_notes(*next.modules[2], 1);
    }));
    ui.drag({left + width * 50.5F, y}, {left + width * 20.5F, y}); // Backwards.
    go_to_button();
    ui.press(ImGuiKey_Space);
    samples = editor::samples_of_notes(*ui.song().modules[2]);
    CHECK(std::ranges::count(samples, 0) == 31);
    CHECK(samples[20] == 0);
    CHECK(samples[50] == 0);
}

TEST_CASE("a Sampler loads sounds and whole instruments") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path / "settings");
    ImGui::GetIO().DisplaySize = {2560, 2400}; // So that nothing has to scroll.
    REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
        return core::add_module(next, editor::make_module(*editor::find_module_type("Sampler")))
            .has_value();
    }));
    ui.session().select_module(2);
    const auto count = [&] { return editor::sample_count(*ui.song().modules[2]); };
    const auto load = [&](const char* name, const std::vector<std::byte>& bytes) {
        ui.platform.answer.path = folder.path / name;
        REQUIRE(formats::replace_file(ui.platform.answer.path, bytes).empty());
        ui.press(ImGuiKey_F7);
        constexpr int slot = 2; // The panel's IDs belong to the module.
        ImGui::ActivateItemByID(
            ImHashStr("Load a sound file...", 0,
                      ImHashData(&slot, sizeof slot, ImGui::GetCurrentContext()->NavWindow->ID)));
        const int dialogs = ui.platform.dialogs;
        ui.frames(3);
        REQUIRE(ui.platform.dialogs == dialogs + 1);
        CHECK(ui.platform.last_kind == FileKind::open_sound);
    };
    std::ostringstream wav;
    const std::array<float, 2> sound{0.5F, -0.5F};
    formats::write_wav_header(wav, 44100, sound.size());
    formats::write_wav_samples(wav, sound, sound);
    const auto text = wav.str();
    const auto file = std::as_bytes(std::span(text));
    load("sound", {file.begin(), file.end()});
    load("sound", {file.begin(), file.end()});
    CHECK(count() == 2);

    std::vector<std::byte> xi(298 + 40 + 4);
    const std::string_view signature = "Extended Instrument: ";
    std::ranges::copy(std::as_bytes(std::span(signature)), xi.begin());
    xi[296] = std::byte{1};
    xi[298] = std::byte{4};
    xi[298 + 14] = std::byte{0x10};
    xi[298 + 40] = std::byte{7};
    load("instrument", xi);
    CHECK(count() == 1);
    CHECK(editor::read_sample(*ui.song().modules[2], 0)->values.front() == 7 / 32768.0F);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(count() == 2);

    xi.resize(100);
    load("instrument", xi);
    CHECK(count() == 2);
    CHECK(ui.session().message == "the XI instrument ends too early");

    // Anything else is raw data, whose format the user has to know.
    const auto open = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); };
    const std::vector<std::byte> raw(10, std::byte{0x40});
    load("raw", raw);
    REQUIRE(open());
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(open());
    CHECK(count() == 2);
    load("raw", raw);
    REQUIRE(open());
    ui.press(ImGuiKey_Enter);
    CHECK_FALSE(open());
    REQUIRE(count() == 3);
    const auto sample = editor::read_sample(*ui.song().modules[2], 2);
    CHECK(sample->values == std::vector<float>(5, 0x4040 / 32768.0F));
    CHECK(sample->format == editor::SampleFormat::int16);

    // The dialog remembers the format. The first field chooses the size of the values.
    load("raw", raw);
    ui.press({ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_UpArrow,
              ImGuiKey_UpArrow, ImGuiKey_UpArrow});
    ui.press({ImGuiKey_Enter, ImGuiKey_UpArrow, ImGuiKey_Enter});
    ui.press(ImGuiKey_1);
    REQUIRE(count() == 4);
    CHECK(editor::read_sample(*ui.song().modules[2], 3)->frames() == 10);
    load("raw", raw);
    ui.press(ImGuiKey_1);
    CHECK(editor::read_sample(*ui.song().modules[2], 4)->frames() == 10);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(count() == 4);

    load("raw", {});
    CHECK_FALSE(open());
    CHECK(ui.session().message == "the file is empty");
}

TEST_CASE("the harmonics of a SpectraVoice are changed with the mouse and by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ImGui::GetIO().DisplaySize = {2560, 2400}; // So that nothing has to scroll.
    REQUIRE(ui.session().edit("Add", [&](core::Project& next) {
        return core::add_module(next,
                                editor::make_module(*editor::find_module_type("SpectraVoice")))
            .has_value();
    }));
    ui.session().select_module(2);
    const auto harmonics = [&] { return editor::read_harmonics(*ui.song().modules[2]); };
    const auto original = harmonics();
    REQUIRE((original[0] == editor::Harmonic{1098, 255, 3, 0}));

    // Down to the end of the table, then up to its first row.
    ui.press(ImGuiKey_F7);
    for (int i = 0; i < 40; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    for (int i = 0; i < 15; ++i) {
        ui.press(ImGuiKey_UpArrow);
    }
    for (int i = 0; i < 4; ++i) {
        ui.press(ImGuiKey_LeftArrow);
    }
    ui.press({ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space});
    CHECK(harmonics()[0].frequency > 1098);
    CHECK(harmonics()[0].volume == 255);
    ui.press({ImGuiKey_RightArrow, ImGuiKey_Space, ImGuiKey_LeftArrow, ImGuiKey_Space});
    CHECK(harmonics()[0].volume < 255);
    ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_Z});
    REQUIRE((harmonics() == original));

    // The mouse: the picture is above the header of the table.
    const auto& context = *ImGui::GetCurrentContext();
    auto& window = *context.NavWindow;
    const auto field = ImGui::WindowRectRelToAbs(&window, window.NavRectRel[0]);
    const auto& style = context.Style;
    const float unit = context.FontSize;
    const float header = unit + style.CellPadding.y * 2;
    const float bottom =
        field.Min.y - style.CellPadding.y - header - style.ItemSpacing.y - unit * 0.4F;
    const float left = window.WorkRect.Min.x + unit * 0.4F;
    const float right = window.WorkRect.Max.x - unit * 0.4F;
    const auto place = [&](double frequency, float volume) {
        const auto x = static_cast<float>(editor::place_of_frequency(frequency));
        return ImVec2{left + (right - left) * x, bottom - (8 - 0.8F) * unit * volume / 255};
    };
    ui.click(place(5000, 128)); // A single click adds nothing.
    CHECK((harmonics() == original));
    ui.double_click(place(5000, 128));
    const auto added = harmonics();
    CHECK(added[0] == original[0]);
    CHECK(std::abs(added[1].frequency - 5000) < 100);
    CHECK(std::abs(added[1].volume - 128) <= 4);
    CHECK(added[1].width == 3);

    ui.drag(place(5000, 128), place(300, 64));
    CHECK(std::abs(harmonics()[1].frequency - 300) < 10);
    CHECK(std::abs(harmonics()[1].volume - 64) <= 4);
    ui.press(ctrl | ImGuiKey_Z); // One step.
    CHECK((harmonics() == added));

    ui.click(place(5000, 128), shift); // Nothing without a movement.
    CHECK((harmonics() == added));
    ui.drag(place(5000, 128), place(5538, 128), shift);
    CHECK(std::abs(harmonics()[1].width - 99) < 20);
    CHECK(harmonics()[1].frequency == added[1].frequency);
    CHECK(harmonics()[1].volume == added[1].volume);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((harmonics() == added));

    ui.double_click(place(5000, 128));
    CHECK(harmonics()[1].volume == 0);
    CHECK(harmonics()[0] == original[0]);
    ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_Z});
    CHECK((harmonics() == original));
}

TEST_CASE("a MetaModule gets a song and a controller by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path / "settings");
    REQUIRE(ui.session().edit("Add a MetaModule", [](core::Project& next) {
        const auto slot =
            core::add_module(next, editor::make_module(*editor::find_module_type("MetaModule")));
        return slot && core::connect(next, *slot, 0);
    }));
    auto song = editor::make_project();
    song.name = "Inside";
    song.bpm = 77;
    // Names from files must not be taken as labels or formats.
    song.modules[1]->name = "%s##x";
    editor::Document document;
    document.history().commit(song, "Change");
    REQUIRE(document.save(folder.path / "inside.tracker") == "");
    ui.platform.answer.path = folder.path / "inside.tracker";

    ui.session().select_module(2);
    ui.press(ImGuiKey_F7);
    const auto name = [&] {
        const auto inside = editor::read_song_inside(*ui.song().modules[2]);
        return inside ? inside->name : "";
    };
    // The last item adds a controller, and the buttons for the song are above it.
    for (int i = 0; i < 40; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    ui.press(ImGuiKey_Space);
    REQUIRE(editor::read_user_controllers(*ui.song().modules[2]).size() == 1);
    CHECK(ui.song().modules[2]->controllers.size() == 6);
    // Over the table with that controller and its header to the row with the buttons.
    ui.press({ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_LeftArrow,
              ImGuiKey_LeftArrow, ImGuiKey_Space});
    REQUIRE(ui.platform.dialogs == 1);
    CHECK(ui.platform.last_kind == FileKind::open_song);
    CHECK(name() == "Inside");
    CHECK(ui.song().modules[2]->controllers[3] == 77);
    CHECK(ui.session().message.empty());
    ui.frames(3);
}

TEST_CASE("songs inside each other are edited in place, with one history") {
    const tests::TemporaryFolder folder;
    auto keys = app::KeyPreset::alternative;
    SUBCASE("alternative") {}
    SUBCASE("SunVox") { keys = app::KeyPreset::sunvox; }
    Interface ui(folder.path / "settings", keys);
    const auto chord = [&](Action action) { return ui.app.settings().shortcuts[action][0]; };
    const auto add = [&] {
        REQUIRE(ui.session().edit("Add a MetaModule", [](core::Project& next) {
            const auto slot = core::add_module(
                next, editor::make_module(*editor::find_module_type("MetaModule")));
            return slot && core::connect(next, *slot, 0);
        }));
        ui.session().select_module(2);
    };
    const auto& root = [&]() -> const core::Project& { return ui.session().document().project(); };
    add();
    const auto original = root();
    ui.app.perform(Action::focus_modules);
    ui.frames(3);
    // The Generator has no song inside.
    ui.session().select_module(1);
    ui.press(chord(Action::open_song_inside));
    CHECK(ui.session().depth() == 0);
    CHECK_FALSE(ui.session().message.empty());

    ui.session().select_module(2);
    ui.press(chord(Action::open_song_inside));
    REQUIRE(ui.session().depth() == 1);
    CHECK(ui.app.window_title() == "Untitled * > 02 MetaModule");
    CHECK((root() == original)); // Looking changes nothing.
    add();
    ui.press(chord(Action::open_song_inside));
    REQUIRE(ui.session().depth() == 2);
    CHECK(ui.session().place() == "02 MetaModule > 02 MetaModule");

    // Two deep, a note by keyboard. It can be heard.
    ui.app.perform(Action::focus_pattern);
    ui.frames(3);
    ui.loudest = 0.0F;
    ui.press(ImGuiKey_Z);
    CHECK(ui.cell(0, 0) == note(49));
    CHECK(ui.loudest > 0.01F);
    const auto deepest = [&] {
        const auto middle = editor::read_song_inside(*root().modules[2]);
        REQUIRE(middle);
        REQUIRE(middle->has_module(2));
        return editor::read_song_inside(*middle->modules[2]);
    };
    REQUIRE(deepest());
    CHECK(deepest()->pattern_for_slot(0)->event_at(0, 0) == note(49));

    // The way back, to the modules that it went through.
    ui.press(chord(Action::close_song_inside));
    CHECK(ui.session().depth() == 1);
    CHECK(ui.session().module == 2);
    ui.press({chord(Action::close_song_inside), chord(Action::close_song_inside)});
    CHECK(ui.session().depth() == 0);
    CHECK((ui.song() == root()));
    CHECK(ui.cell(0, 0) == core::NoteEvent{});

    // One history: the note first, then the module that it was in.
    const auto changed = root();
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(deepest()->pattern_for_slot(0)->event_at(0, 0) == core::NoteEvent{});
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((root() == original));
    ui.press({ctrl | ImGuiKey_Y, ctrl | ImGuiKey_Y});
    CHECK((root() == changed));

    // The same from the inside. The song that is shown goes away with its module.
    const auto open = [&] {
        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        ui.session().select_module(2);
        ui.press(chord(Action::open_song_inside));
    };
    open();
    open();
    REQUIRE(ui.session().depth() == 2);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(ui.session().depth() == 2);
    CHECK(ui.cell(0, 0) == core::NoteEvent{});
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(ui.session().depth() == 1);
    CHECK_FALSE(ui.song().has_module(2));
    ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_Z});
    CHECK(ui.session().depth() == 0);
    CHECK_FALSE(ui.song().has_module(2));
    ui.press({ctrl | ImGuiKey_Y, ctrl | ImGuiKey_Y, ctrl | ImGuiKey_Y});
    CHECK((root() == changed));

    // What is saved is the whole song, wherever the user is.
    open();
    ui.platform.answer.path = folder.path / "song.tracker";
    ui.press(ctrl | ImGuiKey_S);
    const auto saved = formats::read_song(formats::read_file(folder.path / "song.tracker").bytes);
    REQUIRE(saved.value);
    CHECK((*saved.value == changed));
    ui.platform.answer.path = folder.path / "song.tracker";
    ui.press(ctrl | ImGuiKey_O);
    CHECK(ui.session().depth() == 0);
}

TEST_CASE("the song inside a module is opened and left with the mouse") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    REQUIRE(ui.session().edit("Add a MetaModule", [](core::Project& next) {
        return core::add_module(next, editor::make_module(*editor::find_module_type("MetaModule")))
            .has_value();
    }));
    ui.session().open_inside(2);
    ui.frames(3);
    REQUIRE(ui.session().depth() == 1);
    // One step for a slider that moves, although the whole module is written each time.
    const auto before = ui.session().document().history().version();
    for (int bpm = 60; bpm < 70; ++bpm) {
        ui.session().edit("Change the tempo", [&](core::Project& next) { next.bpm = bpm; }, "bpm");
        ui.frame();
    }
    CHECK(ui.session().document().project().modules[2]->controllers[3] == 69);
    ui.session().undo();
    ui.frame();
    CHECK(ui.session().document().history().version() == before);

    // "Back" is in the header, which is right above the modules.
    const auto area = ui.contents(Panel::modules);
    for (float x = 0; x < area.size.x && ui.session().depth() > 0; x += 15) {
        ui.click({area.position.x + x, area.position.y - ImGui::GetFrameHeight() / 2 - 4});
    }
    CHECK(ui.session().depth() == 0);
}

TEST_CASE("a leftover of a crash can be opened") {
    const tests::TemporaryFolder folder;
    auto project = editor::make_project();
    project.name = "Lost";
    editor::Document document;
    document.history().commit(project, "Rename");
    std::filesystem::create_directories(folder.path / "autosave");
    REQUIRE(document.save(folder.path / "autosave" / "1.autosave") == "");
    Interface ui(folder.path);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    ui.press(ImGuiKey_Enter);
    CHECK(ui.song().name == "Lost");
    CHECK(ui.session().document().modified());
}

namespace {

/// Saves settings for the next start.
void prepare_settings(const std::filesystem::path& folder, const app::FileSettings& files,
                      const std::filesystem::path& last = {}) {
    app::Settings settings;
    settings.files = files;
    if (!last.empty()) {
        settings.add_recent(last);
    }
    REQUIRE(app::save_settings(settings, folder / "settings.json") == "");
}

/// A song in a file, with a name and a generator that plays one note.
void save_song(const std::filesystem::path& file, const char* name) {
    auto project = editor::make_project();
    project.name = name;
    std::get<core::Pattern>(project.patterns[0].content).events[0] = note(70);
    editor::Document document;
    document.history().commit(project, "Write");
    REQUIRE(document.save(file) == "");
}

std::string name_in(const std::filesystem::path& file) {
    editor::Document document;
    const auto result = document.open(file);
    return result.error.empty() ? document.project().name : "error: " + result.error;
}

} // namespace

TEST_CASE("the program begins with the last song, the template or an empty song") {
    const tests::TemporaryFolder folder;
    const auto last = folder.path / "last.tracker";
    save_song(last, "Last");
    const auto begin = [&](const char* expected, bool popup = false) {
        Interface ui(folder.path);
        ui.app.start();
        ui.frames(3);
        CHECK(ui.song().name == expected);
        CHECK_FALSE(ui.session().document().modified());
        CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) == popup);
        return ui.session().document().path();
    };
    prepare_settings(folder.path, {}, last);
    CHECK(begin("").empty());
    save_song(folder.path / "template.tracker", "Pattern");
    CHECK(begin("Pattern").empty()); // Saving asks for a file, and leaves the template alone.
    prepare_settings(folder.path, {.reopen = true}, last);
    CHECK(begin("Last") == last);
    std::filesystem::remove(last);
    begin("", true); // It says so.
}

TEST_CASE("a new song begins with the template or empty") {
    const tests::TemporaryFolder folder;
    save_song(folder.path / "template.tracker", "Pattern");
    Interface ui(folder.path);
    ui.press({ctrl | ImGuiKey_N, ImGuiKey_Enter});
    CHECK(ui.song().name == "Pattern");
    CHECK(ui.app.window_title() == "Untitled");
    ui.press({ctrl | ImGuiKey_N, ImGuiKey_Escape});
    CHECK(ui.song().name == "Pattern");
    ui.press({ctrl | ImGuiKey_N, ImGuiKey_2});
    CHECK((ui.song() == editor::make_project()));

    std::ofstream(folder.path / "template.tracker") << "nonsense";
    ui.press({ctrl | ImGuiKey_N, ImGuiKey_1});
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK((ui.song() == editor::make_project()));
}

TEST_CASE("songs are backed up by shortcut and before they are replaced") {
    const tests::TemporaryFolder folder;
    const auto file = folder.path / "song.tracker";
    save_song(file, "First");
    prepare_settings(folder.path / "settings", {.keep_previous = true});
    Interface ui(folder.path / "settings");
    ui.press({ImGuiKey_Z, ctrl | ImGuiKey_B}); // The song has no file yet.
    CHECK(name_in(folder.path / "settings" / "backup.tracker").empty());
    CHECK(ui.session().document().modified());

    ui.app.open(file);
    ui.session().edit("Rename", [](core::Project& next) { next.name = "Second"; });
    ui.press(ctrl | ImGuiKey_B);
    CHECK(name_in(folder.path / "song.backup.tracker") == "Second");
    CHECK(ui.session().document().modified());
    CHECK(ui.session().document().path() == file);
    CHECK(name_in(file) == "First");
    ui.press(ctrl | ImGuiKey_S);
    CHECK(name_in(file) == "Second");
    CHECK(name_in(folder.path / "song.previous.tracker") == "First");
}

TEST_CASE("a song is merged into the open one in one step") {
    const tests::TemporaryFolder folder;
    const auto file = folder.path / "other.tracker";
    save_song(file, "Other");
    Interface ui(folder.path);
    ui.press(ImGuiKey_Z);
    const auto before = ui.song();
    ui.session().timeline_cursor = 8;
    ui.platform.answer.path = file;
    ui.press(ctrl | shift | ImGuiKey_O);
    CHECK(ui.platform.last_kind == FileKind::open_song);
    REQUIRE(ui.song().patterns.size() == 2);
    CHECK(ui.song().patterns[1].x == 8);
    CHECK(ui.session().pattern_slot == 1);
    CHECK(ui.session().module == 2);
    CHECK(ui.cell(0, 0) == core::NoteEvent{70, 0, 3, 0, 0, 0});
    CHECK(ui.song().name.empty());
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((ui.song() == before));

    std::ofstream(file) << "nonsense";
    ui.press(ctrl | shift | ImGuiKey_O);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK((ui.song() == before));
}

TEST_CASE("a song is exported as a MIDI file, which can be opened") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press(ImGuiKey_Z);
    ui.platform.answer.path = folder.path / "song";
    ui.press(alt | shift | ImGuiKey_O);
    CHECK(ui.platform.last_kind == FileKind::export_midi);
    CHECK(ui.session().message == "Exported song.mid");
    const auto exported = formats::read_midi(formats::read_file(folder.path / "song.mid").bytes);
    REQUIRE(exported.value.has_value());
    REQUIRE(exported.value->tracks.size() == 1);
    CHECK(exported.value->tracks[0].events.size() == 2);

    ui.app.open(folder.path / "song.mid");
    ui.frame();
    CHECK(ui.session().document().path().empty()); // It can't be saved there.
    CHECK(ui.session().document().title() == "song");
    REQUIRE(ui.song().modules.size() == 2);
    CHECK(ui.song().modules[1]->name == "Generator");
    CHECK(ui.cell(0, 0).module == 2);
}

TEST_CASE("the pages of the settings are used by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    // The last item of the main menu is "Quit", and the one before it the settings.
    ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter});
    REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    ui.press(ImGuiKey_Space); // It begins with the first setting.
    CHECK(ui.app.settings().files.reopen);
    ui.press(ImGuiKey_UpArrow);   // To the tabs.
    for (int i = 0; i < 5; ++i) { // To "Recording".
        ui.press({ImGuiKey_RightArrow, ImGuiKey_Space});
    }
    for (int i = 0; i < 4 && !ui.app.settings().record.metronome; ++i) {
        ui.press({ImGuiKey_DownArrow, ImGuiKey_Space});
    }
    CHECK(ui.app.settings().record.metronome);
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    const auto stored = app::load_settings(folder.path / "settings.json");
    CHECK(stored.files.reopen);
    CHECK(stored.record.metronome);
}

TEST_CASE("themes can be read") {
    // The contrast of two colours as WCAG 2 defines it, from 1 to 21.
    const auto brightness = [](app::PackedColor color) {
        const auto linear = [&](unsigned bits) {
            const double value = ((color >> bits) & 0xFFU) / 255.0;
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(0) + 0.7152 * linear(8) + 0.0722 * linear(16);
    };
    const auto contrast = [&](app::PackedColor a, app::PackedColor b) {
        const std::array values{brightness(a), brightness(b)};
        return (std::ranges::max(values) + 0.05) / (std::ranges::min(values) + 0.05);
    };
    for (std::size_t i = 0; i < app::theme_count; ++i) {
        const auto base = static_cast<app::ThemeBase>(i);
        CAPTURE(app::info(base).id);
        const auto& theme = app::original(base);
        const double least = base == app::ThemeBase::contrast ? 7.0 : 4.5;
        for (const auto ground :
             {theme.window, theme.panel, theme.popup, theme.field, theme.button, theme.background,
              theme.toolbar, theme.pattern, theme.same_pattern, theme.controller_groups[0],
              theme.controller_groups[1], theme.controller_groups[2], theme.controller_groups[3],
              theme.output, theme.synth, theme.other_module, theme.unknown_module}) {
            CAPTURE(app::color_text(ground));
            CHECK(contrast(theme.text, ground) >= least);
        }
        for (const auto ground : {theme.background, theme.stripe, theme.beat}) {
            for (const auto ink : {theme.note, theme.velocity, theme.module, theme.controller,
                                   theme.effect, theme.value}) {
                CAPTURE(app::color_text(ink));
                CHECK(contrast(ink, ground) >= least);
            }
        }
        CHECK(contrast(theme.cursor, theme.toolbar) >= least); // Messages.
        CHECK(contrast(theme.dim, theme.background) >= 3.0);
        CHECK(contrast(theme.key_text, theme.white_key) >= least);
    }
}

TEST_CASE("themes are written and read again") {
    std::set<std::string_view> ids;
    auto theme = app::original(app::ThemeBase::light);
    app::PackedColor next = app::rgb(1, 2, 3, 4);
    for (const auto& color : app::theme_colors()) {
        CHECK(ids.insert(color.id).second);
        CHECK(app::parse_color(app::color_text(next)) == next);
        color.set(theme, next);
        CHECK(color.get(theme) == (color.translucent ? next : next | 0xFF000000U));
        next += app::rgb(5, 3, 1, 1);
    }
    const auto text = app::write_theme(app::ThemeBase::light, theme);
    const auto copy = app::read_theme(text);
    REQUIRE(copy.theme);
    CHECK((copy.base == app::ThemeBase::light));
    CHECK((*copy.theme == theme));

    for (std::size_t length = 0; length + 2 < text.size(); ++length) {
        CHECK_FALSE(app::read_theme(std::string_view(text).substr(0, length)).theme);
    }
    for (const char* const wrong :
         {"", "[]", "{}", "{\"format\": \"tracker-project\", \"version\": 1}",
          "{\"format\": \"tracker-theme\"}", "{\"format\": \"tracker-theme\", \"version\": 2}"}) {
        const auto result = app::read_theme(wrong);
        CHECK_FALSE(result.theme);
        CHECK_FALSE(result.error.empty());
    }
    // What can't be understood is left as it was.
    const auto odd = app::read_theme(
        "{\"format\": \"tracker-theme\", \"version\": 1, \"base\": \"contrast\", \"colors\": "
        "{\"text\": \"#12345\", \"grid\": 7, \"none\": \"#000000\", \"beat\": \"#01020300\"}}");
    REQUIRE(odd.theme);
    auto expected = app::original(app::ThemeBase::contrast);
    expected.beat = app::rgb(1, 2, 3); // Always opaque.
    CHECK((*odd.theme == expected));
    for (const char* const wrong :
         {"", "#", "123456", "#12345", "#1234567", "#12345G", "#-12345", "#+1234567", "# 123456"}) {
        CHECK_FALSE(app::parse_color(wrong));
    }
}

TEST_CASE("themes are chosen, changed, saved and opened") {
    const tests::TemporaryFolder folder;
    const auto file = folder.path / "mine.trackertheme";
    {
        Interface ui(folder.path);
        const auto open_page = [&] {
            ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter});
            REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
            ui.press(ImGuiKey_UpArrow);
            ui.press({ImGuiKey_RightArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space,
                      ImGuiKey_DownArrow});
        };
        open_page();
        const auto far_left = [&] {
            for (int i = 0; i < 6; ++i) {
                ui.press(ImGuiKey_LeftArrow);
            }
        };
        far_left();
        ui.press({ImGuiKey_RightArrow, ImGuiKey_Space});
        CHECK((ui.app.settings().theme.base == app::ThemeBase::light));
        CHECK((ui.session().theme == app::original(app::ThemeBase::light)));
        // The first field below is the red of the text.
        ui.press(ImGuiKey_DownArrow);
        far_left();
        ui.press({ImGuiKey_Enter, ctrl | ImGuiKey_A});
        ui.type("99");
        ui.press(ImGuiKey_Enter);
        CHECK((ui.session().theme.text & 0xFFU) == 99);
        ui.press(ImGuiKey_Escape);
        CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
        const auto stored = app::load_settings(folder.path / "settings.json");
        CHECK((stored.theme == ui.app.settings().theme));
    }
    Interface ui(folder.path);
    CHECK((ui.session().theme.text & 0xFFU) == 99);
    CHECK((ui.app.settings().theme.themes[0] == app::original(app::ThemeBase::dark)));
    // Another theme with the same change comes from a file.
    auto theme = app::original(app::ThemeBase::contrast);
    theme.text = app::rgb(9, 8, 7);
    {
        std::ofstream out(file, std::ios::binary);
        out << app::write_theme(app::ThemeBase::contrast, theme);
    }
    ui.platform.answer.path = file;
    ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter, ImGuiKey_UpArrow});
    ui.press({ImGuiKey_RightArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space,
              ImGuiKey_DownArrow});
    // The buttons follow the three themes and "Reset".
    for (int i = 0; i < 6 && ui.platform.dialogs == 0; ++i) {
        ui.press(ImGuiKey_RightArrow);
        if (i >= 2) {
            ui.press(ImGuiKey_Enter);
        }
    }
    CHECK(ui.platform.dialogs == 1);
    CHECK((ui.platform.last_kind == FileKind::open_theme ||
           ui.platform.last_kind == FileKind::save_theme));
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK((ui.session().theme == ui.app.settings().theme.current()));
    if (ui.platform.last_kind == FileKind::open_theme) {
        CHECK((ui.session().theme == theme));
    }
}

TEST_CASE("toolbars are read from text") {
    const Context context;
    using app::ToolbarElement;
    const auto toolbar = app::parse_toolbar(
        " PLAY ,vol,, song.new/New song,>, shift+ctrl+o/Open , cpu,<,space,x/,/y,"
        "ctrl+nothing");
    REQUIRE(toolbar.items.size() == 7);
    CHECK((toolbar.items[0] ==
           app::ToolbarItem{ToolbarElement::action, Action::play_from_cursor, 0, "", false}));
    CHECK((toolbar.items[1].element == ToolbarElement::volume));
    CHECK((toolbar.items[2] ==
           app::ToolbarItem{ToolbarElement::action, Action::new_song, 0, "New song", false}));
    CHECK((toolbar.items[3] == app::ToolbarItem{ToolbarElement::chord, Action::count,
                                                ctrl | shift | ImGuiKey_O, "Open", true}));
    CHECK(toolbar.items[4].from_right);
    CHECK((toolbar.items[5].chord == ImGuiKey_Space));
    CHECK_FALSE(toolbar.items[5].from_right);
    CHECK((toolbar.items[6].chord == ImGuiKey_X)); // An empty label is none.
    CHECK((toolbar.unknown == std::vector<std::string>{"/y", "ctrl+nothing"}));
    for (std::size_t i = 0; i < app::toolbar_count; ++i) {
        const auto standard =
            app::parse_toolbar(app::default_toolbar(static_cast<app::ToolbarPlace>(i)));
        CHECK_FALSE(standard.items.empty());
        CHECK(standard.unknown.empty());
    }
    for (std::size_t i = 0; i < app::action_count; ++i) { // Each action has a name of its own.
        const auto& action = app::info(static_cast<Action>(i));
        CAPTURE(action.id);
        const auto single = app::parse_toolbar(action.id);
        REQUIRE(single.items.size() == 1);
        CHECK((single.items[0].action == action.action));
    }
    CHECK(app::parse_toolbar(std::string(100000, ',')).items.empty());

    // A chord can mean different things in the panels.
    const app::Shortcuts shortcuts;
    CHECK((shortcuts.find(ctrl | ImGuiKey_Z, app::Context::everywhere) == Action::undo));
    for (std::size_t i = 0; i < app::action_count; ++i) {
        const auto& action = app::info(static_cast<Action>(i));
        CHECK((shortcuts.find(shortcuts[action.action][0], action.context) == action.action));
    }
    CHECK((shortcuts.find(0, app::Context::everywhere) == Action::count));
}

TEST_CASE("the buttons of the toolbars work") {
    const tests::TemporaryFolder folder;
    app::Settings settings;
    // Every element, and the first button of the lower toolbar is at a known place.
    settings.toolbars.texts = {"<, undo, redo, svol, bpm, >, stop, play3, play, play2, rec",
                               "dup, ctrl+z/Back, f9, vol, lev, bpmtpl, clock, state, >, cpu, cpu2",
                               "copy, paste, dup, svol, cpu2, pattern.none"};
    settings.toolbars.floating = true;
    REQUIRE(app::save_settings(settings, folder.path / "settings.json").empty());
    Interface ui(folder.path, app::KeyPreset::sunvox);
    const auto timeline = ui.contents(Panel::timeline).position;
    const float square = ImGui::GetFrameHeight();
    // Above the header of the timeline.
    const ImVec2 first{square, timeline.y - ImGui::GetFrameHeightWithSpacing() - square * 0.8F};
    // It duplicates what the panel that had the focus shows, and gives the focus back.
    ui.session().focus_request = Panel::timeline;
    ui.frames(3);
    const auto before = ui.song();
    ui.click(first);
    CHECK(ui.song().patterns.size() == before.patterns.size() + 1);
    CHECK(ui.session().focused == Panel::timeline);
    ui.press(ctrl | ImGuiKey_Z);
    ui.session().focus_request = Panel::modules;
    ui.frames(3);
    ui.click(first);
    CHECK(ui.song().modules.size() == before.modules.size() + 1);
    CHECK(ui.session().focused == Panel::modules);
    ui.click({first.x + square * 2, first.y}); // "Back"
    CHECK((ui.song() == before));

    // The floating one can be hidden and shown, and doesn't keep the keyboard.
    const auto shown = [&] { return ui.app.settings().toolbars.floating; };
    CHECK(shown());
    ui.press(app::info(Action::floating_toolbar).chords(app::KeyPreset::sunvox)[0]);
    CHECK_FALSE(shown());
    ui.press(app::info(Action::floating_toolbar).chords(app::KeyPreset::sunvox)[0]);
    CHECK(shown());
    CHECK(ui.session().focused == Panel::modules);
    CHECK(app::load_settings(folder.path / "settings.json").toolbars.floating);

    // At every size, with a message in the way.
    ui.session().message = std::string(300, 'm');
    for (const ImVec2 size : {ImVec2{1280, 800}, ImVec2{400, 300}, ImVec2{90, 60}, ImVec2{1, 1}}) {
        ImGui::GetIO().DisplaySize = size;
        ui.frames(3);
    }
}

TEST_CASE("all settings are reset after a question") {
    const tests::TemporaryFolder folder;
    app::Settings settings;
    settings.set_scale(1.2F);
    settings.theme.base = app::ThemeBase::light;
    settings.toolbars.texts[0] = "undo";
    settings.pattern.hexadecimal = true;
    settings.add_recent("song.tracker");
    REQUIRE(app::save_settings(settings, folder.path / "settings.json").empty());
    Interface ui(folder.path);
    // From the first setting to the last button of the page.
    ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter});
    for (int i = 0; i < 5; ++i) {
        ui.press(ImGuiKey_DownArrow);
    }
    ui.press(ImGuiKey_Enter);
    REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK(ui.app.settings().scale == 1.2F);
    ui.press(ImGuiKey_1);
    CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    CHECK(ui.app.settings().scale == 1.0F);
    CHECK((ui.app.settings().toolbars == app::ToolbarSettings{}));
    CHECK((ui.session().theme == app::Theme{}));
    CHECK_FALSE(ui.session().look.hexadecimal);
    CHECK(ui.app.settings().recent.size() == 1);
    CHECK((app::load_settings(folder.path / "settings.json").theme == app::ThemeSettings{}));
}

TEST_CASE("the list of recent songs is emptied by keyboard") {
    const tests::TemporaryFolder folder;
    app::Settings settings;
    settings.add_recent("song.tracker");
    REQUIRE(app::save_settings(settings, folder.path / "settings.json").empty());
    Interface ui(folder.path);
    ui.press({ImGuiKey_F10, ImGuiKey_UpArrow, ImGuiKey_UpArrow, ImGuiKey_Enter, ImGuiKey_DownArrow,
              ImGuiKey_DownArrow, ImGuiKey_DownArrow, ImGuiKey_Enter});
    CHECK(ui.app.settings().recent.empty());
    CHECK(app::load_settings(folder.path / "settings.json").recent.empty());
}

TEST_CASE("the time grid is changed in the song's properties") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press(ctrl | ImGuiKey_P);
    REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    for (int i = 0; i < 12 && ui.song().grid_beat == 4; ++i) {
        ui.press({ImGuiKey_DownArrow, ImGuiKey_Enter, ctrl | ImGuiKey_A});
        ui.type("3");
        ui.press(ImGuiKey_Enter);
    }
    CHECK(ui.song().grid_beat == 3);
    CHECK(ui.song().grid_bar == 4);
}

TEST_CASE("shortcuts are unique, readable and stored") {
    const Context context;
    using app::KeyPreset;
    std::set<std::string_view> ids;
    for (std::size_t i = 0; i < app::action_count; ++i) {
        CHECK(ids.insert(app::info(static_cast<Action>(i)).id).second);
    }
    for (const auto preset : {KeyPreset::sunvox, KeyPreset::alternative}) {
        const app::Shortcuts defaults(preset);
        for (std::size_t i = 0; i < app::action_count; ++i) {
            const auto& action = app::info(static_cast<Action>(i));
            CAPTURE(action.id);
            CHECK(action.chords(preset)[0] != 0); // Everything can be reached.
            for (std::size_t place = 0; place < 2; ++place) {
                const auto chord = action.chords(preset)[place];
                CHECK(app::parse_chord(app::chord_text(chord)) == chord);
                auto shortcuts = defaults;
                shortcuts.set(action.action, place, chord); // Takes it from nobody.
                for (std::size_t j = 0; j < app::action_count; ++j) {
                    CHECK((shortcuts[static_cast<Action>(j)] == defaults[static_cast<Action>(j)]));
                }
            }
        }
        // In one panel, no chord means two things.
        for (const auto panel :
             {app::Context::pattern, app::Context::timeline, app::Context::modules}) {
            std::set<ImGuiKeyChord> chords;
            for (std::size_t i = 0; i < app::action_count; ++i) {
                const auto& action = app::info(static_cast<Action>(i));
                if (action.context != panel && action.context != app::Context::everywhere &&
                    action.context != app::Context::selection) {
                    continue;
                }
                for (const auto chord : action.chords(preset)) {
                    CAPTURE(action.id);
                    CHECK((chord == 0 || chords.insert(chord).second));
                }
            }
        }
    }
    CHECK_FALSE(app::parse_chord("Ctrl+Nothing"));

    for (const auto preset : {KeyPreset::sunvox, KeyPreset::alternative}) {
        app::Settings settings;
        settings.set_scale(1.3F);
        settings.keyboard = false;
        settings.set_keyboard_size(3);
        settings.pattern = {130, false, true, 1};
        settings.timeline = {false, 7, 16, true, preset == KeyPreset::sunvox};
        settings.modules = {false,
                            preset == KeyPreset::sunvox ? app::ModulePicture::spectrum
                                                        : app::ModulePicture::none,
                            32};
        settings.record = {{false, preset == KeyPreset::sunvox, true}, true};
        settings.files = {preset == KeyPreset::sunvox, true, 300};
        settings.layout = {0, 1000, 77};
        settings.full_layout = {300, 200, 500};
        settings.sound = {"A \"driver\"", "A \"card\"", 88200, 512, {}, true, "A \"line\""};
        settings.window = {30, 450, 1000, 700, true};
        settings.sound.midi.every_device = false;
        settings.sound.midi.devices[1] = {"Some \"keys\"", 16};
        settings.sound.midi.devices[3].channel = 2;
        settings.sound.midi.note_channel = 3;
        settings.sound.midi.octaves = -2;
        settings.sound.midi.ignore_velocity = true;
        settings.sound.midi.sync_port = "A \"clock\"";
        settings.theme.base = app::ThemeBase::light;
        settings.theme.themes[0].cursor = app::rgb(1, 2, 3);
        settings.theme.themes[1].selection = app::rgb(4, 5, 6, 7);
        settings.toolbars.texts[1] = "play, \"x\", ctrl+o/\u00D6ffnen";
        settings.toolbars.texts[2] = "";
        settings.toolbars.floating = true;
        settings.add_recent(editor::from_utf8("s\u00F6ng"));
        settings.shortcuts.reset(preset);
        settings.shortcuts.set(Action::undo, 1, ctrl | shift | ImGuiKey_F9);
        const auto taken = settings.shortcuts[Action::play_from_cursor][0];
        settings.shortcuts.set(Action::play_song, 0, taken); // Takes it from another.
        CHECK(settings.shortcuts[Action::play_from_cursor][0] == 0);
        const auto copy = app::read_settings(app::write_settings(settings));
        CHECK(copy.scale == settings.scale);
        CHECK_FALSE(copy.keyboard);
        CHECK(copy.keyboard_size == 3);
        CHECK((copy.pattern == settings.pattern));
        CHECK((copy.modules == settings.modules));
        CHECK((copy.timeline == settings.timeline));
        CHECK((copy.record == settings.record));
        CHECK((copy.files == settings.files));
        CHECK((copy.layout == settings.layout));
        CHECK((copy.full_layout == settings.full_layout));
        CHECK((copy.sound == settings.sound));
        CHECK((copy.window == settings.window));
        CHECK((copy.theme == settings.theme));
        CHECK((copy.toolbars == settings.toolbars));
        CHECK(copy.recent == settings.recent);
        CHECK((copy.shortcuts.preset() == preset));
        for (std::size_t i = 0; i < app::action_count; ++i) {
            CHECK((copy.shortcuts[static_cast<Action>(i)] ==
                   settings.shortcuts[static_cast<Action>(i)]));
        }
    }
    for (const char* const damaged :
         {"",
          "[1]",
          "{\"keyboard_size\": 99}",
          "{\"keyboard_size\": -1}",
          "{\"autosave_seconds\": 1, \"reopen_last\": 1, \"keep_previous\": null}",
          "{\"autosave_seconds\": 1e99}",
          "{\"autosave_seconds\": 999999999999}",
          "{\"pattern_percent\": -9, \"pattern_controls\": 4}",
          "{\"scale_percent\": 1e9, \"recent\": 3, \"shortcuts\": [\"undo\"]}",
          "{\"layout\": [600, 600, 1], \"full_layout\": [0, 0, 5]}",
          "{\"layout\": [-1, 2]}",
          "{\"timeline_columns\": 0, \"timeline_rows\": 1e9, \"pattern_first_line\": 7}",
          "{\"theme\": 1, \"theme_colors\": {\"dark\": {\"text\": \"red\", \"none\": "
          "\"#000000\"}, \"light\": 3, \"grey\": {\"text\": \"#000000\"}}}",
          "{\"theme\": \"none\", \"theme_colors\": [1], \"toolbar_upper\": 4, "
          "\"toolbar_visible\": 7}",
          "{\"midi_devices\": [3, {\"channel\": 17, \"port\": 1}, {\"channel\": -1}, [], 5, 6], "
          "\"midi_note_channel\": 99, \"midi_octaves\": \"1\"}",
          "{\"driver\": 1, \"sample_rate\": 7, \"frame_rate\": 1e9, \"double_click\": -1}",
          "{\"sample_rate\": -1, \"frame_rate\": 1, \"window_size\": [-5, 1e9]}",
          "{\"window_size\": [1, \"x\"], \"window_maximized\": 1, \"double_click\": 1e99}",
          "{\"window_size\": 3}",
          "{\"window_size\": [999999999999, 0]}",
          "{\"midi_devices\": 1, \"midi_note_channel\": -1, \"midi_ignore_velocity\": 1}",
          "{\"buffer_frames\": -5, \"shortcuts\": {\"undo\": 7, \"none\": \"Ctrl+Z\"}}",
          "{\"shortcut_preset\": 3, \"shortcuts\": {\"undo\": [1, 2], \"redo\": [\"x\"], "
          "\"cut\": [\"Ctrl+X\", \"\", \"A\"]}}"}) {
        const auto result = app::read_settings(damaged);
        CHECK(result.scale == 1.0F);
        CHECK((result.layout == app::Arrangement{}));
        CHECK((result.full_layout == app::Arrangement{}));
        CHECK((result.theme == app::ThemeSettings{}));
        CHECK((result.toolbars == app::ToolbarSettings{}));
        CHECK(result.sound.buffer_frames >= 16);
        CHECK((result.sound.midi == editor::MidiSettings{}));
        CHECK(result.sound.sample_rate == 48000);
        CHECK(result.sound.driver.empty());
        CHECK(result.window.frame_rate <= app::WindowSettings::max_rate);
        CHECK(result.window.double_click >= app::WindowSettings::min_double_click);
        CHECK(result.window.width >= 320);
        CHECK(result.window.height >= 240);
        CHECK(result.window.height <= 16384);
        CHECK_FALSE(result.window.maximized);
        CHECK(result.keyboard_size >= 1);
        CHECK(result.keyboard_size <= app::Settings::max_keyboard_size);
        CHECK(result.timeline.columns >= 1);
        CHECK(result.timeline.rows <= app::TimelineLook::max_rows);
        CHECK(result.pattern.first_line == 0);
        CHECK(result.files.autosave_seconds >= 10);
        CHECK(result.files.autosave_seconds <= app::FileSettings::max_autosave);
        CHECK_FALSE(result.files.reopen);
        CHECK((result.shortcuts[Action::undo] == app::Shortcuts()[Action::undo]));
        CHECK((result.shortcuts[Action::redo] == app::Shortcuts()[Action::redo]));
    }
}

TEST_CASE("the keys of SunVox work") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    const auto open = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); };
    ui.press({ImGuiKey_F3, ImGuiKey_Z, ImGuiKey_Enter, ImGuiKey_CapsLock});
    CHECK(ui.cell(0, 0) == note(37));
    CHECK(ui.cell(0, 1) == note(70));
    CHECK(ui.cell(0, 2).note == core::NoteEvent::note_off);
    ui.press({shift | ImGuiKey_0, ImGuiKey_Z});
    CHECK(ui.cell(0, 3) == note(49));
    ui.press({ctrl | ImGuiKey_Z, ctrl | shift | ImGuiKey_Z});
    CHECK(ui.cell(0, 3) == note(49));
    ui.press({ImGuiKey_UpArrow, shift | ImGuiKey_Equal});
    CHECK(ui.cell(0, 3) == note(50));

    // What the modules don't use goes to the pattern.
    ui.press({alt | ImGuiKey_3, ctrl | ImGuiKey_1, ImGuiKey_S});
    CHECK(ui.session().focused == Panel::modules);
    CHECK((ui.song().modules[1]->flags & core::Module::flag_mute) != 0);
    CHECK(ui.cell(0, 3) == note(50 + 0));
    CHECK(ui.cell(0, 4).note == 0);
    ui.press(ImGuiKey_GraveAccent);
    CHECK(ui.cell(0, 4).note == core::NoteEvent::note_off);
    ui.press({ImGuiKey_Space, ImGuiKey_Z}); // Writing is off.
    CHECK_FALSE(ui.session().writing);
    CHECK(ui.cell(0, 5).note == 0);

    // Escape ends selections first, and then asks, even if nothing would be lost.
    ui.press({alt | ImGuiKey_1, shift | ImGuiKey_DownArrow, ImGuiKey_Escape});
    CHECK_FALSE(ui.session().selection);
    CHECK_FALSE(open());
    while (ui.session().document().modified()) {
        ui.press(ctrl | ImGuiKey_Z);
    }
    ui.press(ImGuiKey_Escape);
    CHECK(open());
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(open());
    CHECK(ui.session().focused == Panel::pattern);
    ui.press({ImGuiKey_Escape, ImGuiKey_N});
    CHECK_FALSE(open());
    CHECK_FALSE(ui.app.finished());
    ui.press({ImGuiKey_Escape, ImGuiKey_Y});
    CHECK(ui.app.finished());
}

TEST_CASE("the second button of a dialog is reached by its number") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ImGuiKey_Z, ctrl | ImGuiKey_Q, ImGuiKey_2}); // Don't save.
    CHECK(ui.app.finished());
    CHECK(ui.platform.dialogs == 0);
}

TEST_CASE("notes are played by the place of a key, not its letter") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.platform.german = true;
    ui.press({ImGuiKey_Y, ImGuiKey_Z});
    CHECK(ui.cell(0, 0) == note(49));
    CHECK(ui.cell(0, 1) == note(70));
}

TEST_CASE("the ends of a selection are set one by one, and a block is repeated") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ImGuiKey_Z, ImGuiKey_X, ImGuiKey_Home, ctrl | shift | ImGuiKey_9, ImGuiKey_DownArrow,
              ctrl | shift | ImGuiKey_0});
    REQUIRE(ui.session().selection);
    CHECK((*ui.session().selection == core::Block{0, 0, 1, 2}));
    ui.press({ctrl | ImGuiKey_D, ctrl | ImGuiKey_D});
    CHECK((*ui.session().selection == core::Block{0, 4, 1, 2}));
    for (std::uint32_t line = 0; line < 6; ++line) {
        CHECK(ui.cell(0, line) == note(line % 2 == 0 ? 49 : 51));
    }
    CHECK(ui.cell(0, 6).note == 0);
}

TEST_CASE("several patterns are edited together by keyboard") {
    const tests::TemporaryFolder folder;
    for (const auto keys : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        Interface ui(folder.path, keys);
        const auto count = [&] {
            return std::ranges::count_if(ui.song().patterns,
                                         [](const auto& slot) { return !slot.empty(); });
        };
        const auto selected = [&] { return ui.session().patterns().slots().size(); };
        ui.app.perform(Action::focus_timeline);
        ui.frames(3);
        ui.press({ctrl | ImGuiKey_D, ctrl | ImGuiKey_D});
        REQUIRE(count() == 3);
        CHECK(selected() == 1);
        ui.press(shift | ImGuiKey_LeftArrow);
        CHECK(selected() == 2);
        const auto before = ui.song();

        ui.press(alt | ImGuiKey_RightArrow);
        CHECK(ui.song().patterns[0].x == 0);
        CHECK(ui.song().patterns[1].x == before.patterns[1].x + 4);
        CHECK(ui.song().patterns[2].x == before.patterns[2].x + 4);
        CHECK(ui.cell(0, 0).note == 0); // No key reached the pattern.
        ui.press(ctrl | ImGuiKey_Z);
        CHECK((ui.song() == before));

        ui.press({ctrl | ImGuiKey_C, ctrl | ImGuiKey_V});
        CHECK(count() == 5);
        CHECK(selected() == 2);
        CHECK(ui.song().patterns[3].x == 96);
        CHECK(ui.song().patterns[4].x == 128);
        ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_A});
        CHECK((ui.song() == before));
        CHECK(selected() == 3);
        ui.press(ImGuiKey_Delete);
        CHECK(count() == 0);
        ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_A, ctrl | ImGuiKey_X});
        CHECK(count() == 0);
        ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_A, ImGuiKey_Escape});
        CHECK((ui.song() == before));
        CHECK(selected() == 1);
        CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
        ui.press(ctrl | ImGuiKey_A);
        ui.app.perform(Action::detach_pattern);
        CHECK(std::ranges::none_of(ui.song().patterns, [](const auto& slot) {
            return std::holds_alternative<core::PatternClone>(slot.content);
        }));
    }
}

TEST_CASE("the look of modules is changed by keyboard") {
    const tests::TemporaryFolder folder;
    {
        Interface ui(folder.path);
        const auto& synth = [&]() -> const core::Module& { return *ui.song().modules[1]; };
        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        ui.press({alt | ImGuiKey_Equal, alt | ImGuiKey_Equal, alt | ImGuiKey_Minus});
        CHECK(synth().scale == 288);
        ui.press(ctrl | ImGuiKey_Z);
        CHECK(synth().scale == 256);

        ui.press(alt | ImGuiKey_Enter);
        REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
        ui.press(ImGuiKey_Tab); // From the name to the first part of the colour.
        ui.press({ImGuiKey_Tab, ctrl | ImGuiKey_A});
        ui.type("7");
        ui.press(ImGuiKey_Enter);
        CHECK(synth().color.has_value());
        ui.press({ImGuiKey_Escape, ImGuiKey_Escape});
        CHECK_FALSE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
        ui.session().module_look.picture = app::ModulePicture::spectrum;
        ui.session().module_look.set_grid(64);
        ui.frames(2);
    }
    Interface again(folder.path);
    CHECK((again.session().module_look == app::ModuleLook{true, app::ModulePicture::spectrum, 64}));
}

TEST_CASE("modules stay on their grid") {
    app::ModuleLook look;
    CHECK(look.step(7, 1) == 16);
    CHECK(look.nearest(7.4) == 7);
    look.set_grid(1000);
    CHECK(look.grid == app::ModuleLook::max_grid);
    look.set_grid(32);
    CHECK(look.nearest(47) == 32);
    CHECK(look.nearest(-50) == -64);
    CHECK(look.step(64, 1) == 32);
    CHECK(look.step(64, -1) == -32);
    CHECK(look.step(70, 1) == 26);
    CHECK(look.step(70, -1) == -6);
    CHECK(look.step(-70, 1) == 6);
    CHECK(look.step(-70, -1) == -26);
    CHECK(look.step(70, 0) == 0);

    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto& synth = [&]() -> const core::Module& { return *ui.song().modules[1]; };
    REQUIRE(ui.session().module == 1);
    ui.app.perform(Action::focus_modules);
    ui.session().module_look.set_grid(60);
    ui.frames(3);
    const auto before = synth();
    ui.press({alt | ImGuiKey_RightArrow, alt | ImGuiKey_DownArrow});
    CHECK(synth().x % 60 == 0);
    CHECK(synth().y % 60 == 0);
    CHECK(synth().x > before.x);
    CHECK(synth().x <= before.x + 60);
    const auto x = synth().x;
    ui.press(alt | ImGuiKey_LeftArrow);
    CHECK(synth().x == x - 60);
}

TEST_CASE("modules show a picture of their sound") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.app.perform(Action::focus_modules);
    ui.session().press(60);
    /// How much is drawn with a picture for all modules, or one for the first synth alone.
    const auto drawn = [&](app::ModulePicture all, std::optional<app::ModulePicture> own) {
        ui.session().module_look.picture = all;
        ui.session().edit("Test", [&](core::Project& next) {
            return core::set_module_picture(next, std::array<std::size_t, 1>{1}, own);
        });
        ui.frames(10);
        CHECK(ui.session().module_level(1) > 0.01F);
        return ImGui::GetDrawData()->TotalVtxCount;
    };
    using Picture = app::ModulePicture;
    constexpr int least = 16; // Corners of a picture, more than a level meter has.
    const auto nothing = drawn(Picture::none, std::nullopt);
    for (std::size_t i = 1; i < core::module_picture_names.size(); ++i) {
        CAPTURE(core::module_picture_names.at(i));
        const auto picture = static_cast<Picture>(i);
        const auto own = drawn(Picture::none, picture);
        const auto all = drawn(picture, std::nullopt);
        const auto others = drawn(picture, Picture::none);
        CHECK(own > nothing + least);
        CHECK(all > own + least); // The output has one too.
        CHECK(others > nothing + least);
        CHECK(others + least < all);
    }

    // The sound is kept if a single module asks for it.
    ui.session().module_look.level = false;
    ui.session().module_look.picture = Picture::none;
    ui.frames(3);
    CHECK_FALSE(ui.session().watch_modules);
    ui.session().edit("Test", [&](core::Project& next) {
        return core::set_module_picture(next, std::array<std::size_t, 1>{1}, Picture::points);
    });
    ui.frames(3);
    CHECK(ui.session().watch_modules);
}

TEST_CASE("the picture of a module is chosen by keyboard") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    const auto picture = [&] { return ui.song().modules[1]->picture; };
    ui.app.perform(Action::focus_modules);
    ui.frames(3);
    ui.press(alt | ImGuiKey_Enter);
    REQUIRE(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
    // Of the lists in this dialog, it is the first.
    for (int i = 0; i < 20 && !picture(); ++i) {
        ui.press(ImGuiKey_DownArrow);
        if (ImGui::GetIO().WantTextInput) {
            continue;
        }
        ui.press({ImGuiKey_Space, ImGuiKey_Home, ImGuiKey_DownArrow, ImGuiKey_Enter});
        if (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
            break;
        }
    }
    CHECK(picture() == app::ModulePicture::none);
    ui.press({ImGuiKey_Space, ImGuiKey_End, ImGuiKey_Enter});
    CHECK(picture() == app::ModulePicture::spectrum);
    ui.press({ImGuiKey_Space, ImGuiKey_Home, ImGuiKey_Enter});
    CHECK_FALSE(picture().has_value());
}

TEST_CASE("modules show their level while they are visible") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.session().press(60);
    ui.frames(10);
    CHECK(ui.session().module_level(1) > 0.01F);
    CHECK(ui.session().module_level(0) > 0.01F);
    ui.app.perform(Action::layout_pattern);
    ui.frames(5);
    CHECK(ui.session().module_level(1) == 0.0F); // Nobody sees them.
}

TEST_CASE("several modules are edited together by keyboard") {
    const tests::TemporaryFolder folder;
    for (const auto keys : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        Interface ui(folder.path, keys);
        const auto selected = [&] { return ui.session().modules().slots(); };
        using Slots = std::vector<std::size_t>;
        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        ui.press(ctrl | ImGuiKey_D);
        REQUIRE(ui.song().modules.size() == 3);
        CHECK(core::connected(ui.song(), 2, 0));
        CHECK(selected() == Slots{2});
        ui.press(ctrl | ImGuiKey_A);
        CHECK(selected() == Slots{0, 1, 2});
        const auto before = ui.song();

        ui.press(alt | ImGuiKey_DownArrow);
        for (std::size_t i = 0; i < 3; ++i) {
            CHECK(ui.song().modules[i]->y == before.modules[i]->y + 16);
        }
        ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_C, ctrl | ImGuiKey_V});
        CHECK(selected() == Slots{3, 4}); // The output isn't copied.
        CHECK_FALSE(core::connected(ui.song(), 3, 0));
        ui.press({ctrl | ImGuiKey_Z, ctrl | ImGuiKey_A});
        CHECK((ui.song() == before));
        ui.app.perform(Action::mute_module);
        CHECK((ui.song().modules[2]->flags & core::Module::flag_mute) != 0);
        CHECK((ui.song().modules[1]->flags & core::Module::flag_mute) != 0);
        ui.press({ctrl | ImGuiKey_Z, ImGuiKey_Delete});
        CHECK(ui.song().has_module(0));
        CHECK_FALSE(ui.song().has_module(1));
        CHECK_FALSE(ui.song().has_module(2));
        ui.press(ctrl | ImGuiKey_Z);
        CHECK((ui.song() == before));
        ui.session().select_module(1);
        ui.press(shift | ImGuiKey_RightArrow);
        CHECK(selected() == Slots{1, 2}); // The copy is the nearest.
        ui.session().select_modules({0, 1});
        ui.app.perform(Action::detach_module);
        CHECK(core::connected(ui.song(), 1, 0));
        CHECK_FALSE(core::connected(ui.song(), 2, 0));
    }
}

TEST_CASE("modules are turned into a MetaModule by keyboard") {
    const tests::TemporaryFolder folder;
    for (const auto keys : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        Interface ui(folder.path, keys);
        ui.press(ImGuiKey_Z);
        CHECK(ui.cell(0, 0) == note(49));
        ui.app.perform(Action::focus_modules);
        ui.frames(3);
        // An Echo behind the Generator, which leads to the output already.
        REQUIRE(ui.session().edit("Add an Echo", [](core::Project& next) {
            const auto slot =
                core::add_module(next, editor::make_module(*editor::find_module_type("Echo")));
            return slot && core::connect(next, 1, *slot) && core::connect(next, *slot, 0);
        }));
        const auto before = ui.song();
        const auto make = ui.app.settings().shortcuts[Action::make_metamodule][0];
        ui.press({ctrl | ImGuiKey_A, make});
        REQUIRE(ui.song().has_module(1));
        CHECK(ui.song().modules[1]->type == "MetaModule");
        CHECK_FALSE(ui.song().has_module(2));
        CHECK(core::connected(ui.song(), 1, 0));
        CHECK(ui.session().modules().slots() == std::vector<std::size_t>{1});
        CHECK(ui.session().message.empty());
        const auto inside = editor::read_song_inside(*ui.song().modules[1]);
        REQUIRE(inside);
        CHECK(inside->modules.size() == 3);
        ui.loudest = 0.0F;
        ui.session().play(0);
        ui.frames(10);
        CHECK(ui.loudest > 0.01F);
        ui.press(ctrl | ImGuiKey_Z);
        CHECK((ui.song() == before));

        // The reason why it isn't possible is shown.
        ui.session().select_module(0);
        ui.press(make);
        CHECK((ui.song() == before));
        CHECK_FALSE(ui.session().message.empty());
    }
}

TEST_CASE("modules are used with the mouse") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    using Slots = std::vector<std::size_t>;
    const auto selected = [&] { return ui.session().modules().slots(); };
    const auto open = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); };
    const auto area = ui.contents(Panel::modules);
    // The view shows both modules around its middle, one to the left of the other.
    const auto& modules = ui.song().modules;
    const ImVec2 middle{area.position.x + area.size.x / 2, area.position.y + area.size.y / 2};
    const float unit = ImGui::GetFontSize() / 13.0F;
    const float half = static_cast<float>(modules[0]->x - modules[1]->x) / 2 * unit;
    const ImVec2 synth{middle.x - half, middle.y};
    const ImVec2 output{middle.x + half, middle.y};
    const ImVec2 corner{area.position.x + 5, area.position.y + 5};
    const ImVec2 other_corner{area.position.x + area.size.x - 5, area.position.y + area.size.y - 5};

    ui.click(output);
    CHECK(selected() == Slots{0});
    ui.click(synth, ctrl);
    CHECK(selected() == Slots{0, 1});
    CHECK(ui.session().module == 1);
    const auto before = ui.song();
    ui.drag(synth, {synth.x, synth.y + 20});
    CHECK(ui.song().modules[0]->y > before.modules[0]->y);
    CHECK(ui.song().modules[1]->y - before.modules[1]->y ==
          ui.song().modules[0]->y - before.modules[0]->y);
    CHECK(selected() == Slots{0, 1});
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((ui.song() == before));
    ui.click(synth);
    CHECK(selected() == Slots{1});
    ui.drag(corner, other_corner);
    CHECK(selected() == Slots{0, 1});
    ui.click(corner);
    CHECK(selected().size() == 1);

    ui.drag(synth, output, shift);
    CHECK_FALSE(core::connected(ui.song(), 1, 0));
    ui.drag(synth, output, shift);
    CHECK(core::connected(ui.song(), 1, 0));
    CHECK(ui.song().modules[1]->x == before.modules[1]->x);

    SUBCASE("the view moves") {
        const auto module = ui.session().module;
        ui.drag(corner, {corner.x, corner.y + 60}, 0, ImGuiMouseButton_Middle);
        ui.click({output.x, output.y + 60});
        CHECK(selected() == Slots{0});
        ui.press(alt | ImGuiKey_N);
        CHECK(ui.session().navigating);
        ui.drag({corner.x, corner.y + 60}, corner);
        CHECK(selected() == Slots{0}); // No frame.
        ui.click(synth);
        CHECK(selected() == Slots{1});
        CHECK(module <= 1);
    }
    SUBCASE("without Shift while linking is on") {
        ui.app.perform(Action::toggle_linking);
        ui.drag(output, synth);
        CHECK_FALSE(core::connected(ui.song(), 0, 1)); // The sound would go in a circle.
        ui.drag(synth, output);
        CHECK_FALSE(core::connected(ui.song(), 1, 0));
        CHECK(ui.song().modules[1]->x == before.modules[1]->x);
        ui.click(output); // Still selects.
        CHECK(selected() == Slots{0});
        ui.press(ImGuiKey_Escape);
        CHECK_FALSE(ui.session().linking);
    }
    SUBCASE("the wheel changes sizes") {
        auto& io = ImGui::GetIO();
        ui.click(synth);
        const auto turn = [&](ImGuiKeyChord modifier, float by) {
            Interface::hold(modifier, true);
            ui.frames(2);
            io.AddMouseWheelEvent(0, by);
            ui.frames(2);
            Interface::hold(modifier, false);
            ui.frames(2);
        };
        turn(ctrl, 1);
        CHECK(ui.song().modules[1]->scale == 288);
        CHECK(ui.song().modules[0]->scale == 256);
        turn(shift, -1);
        CHECK(ui.song().modules[1]->scale == 256);
        CHECK(ui.song().modules[0]->scale == 224);
    }
    SUBCASE("the grid holds what is dragged") {
        ui.session().module_look.set_grid(50);
        ui.click(synth);
        ui.drag(synth, {synth.x + 7, synth.y + 90});
        CHECK(ui.song().modules[1]->x % 50 == 0);
        CHECK(ui.song().modules[1]->y % 50 == 0);
        CHECK(ui.song().modules[1]->y > before.modules[1]->y);
    }
    SUBCASE("a double click adds a module there") {
        ui.session().module_look.set_grid(8);
        ui.double_click(corner);
        REQUIRE(open());
        ui.press({ImGuiKey_DownArrow, ImGuiKey_Enter});
        REQUIRE(ui.song().modules.size() == 3);
        CHECK(ui.song().modules[2]->x % 8 == 0);
        CHECK(ui.song().modules[2]->y % 8 == 0);
        CHECK(ui.song().modules[2]->x < ui.song().modules[1]->x);
        CHECK(ui.song().modules[2]->y < ui.song().modules[1]->y);
    }
    SUBCASE("a double click on a module goes to its controllers") {
        ui.double_click(synth);
        CHECK(ui.session().focused == Panel::controllers);
    }
    SUBCASE("a right click opens the menu") {
        ui.click(output);
        ui.click(synth, 0, ImGuiMouseButton_Right);
        CHECK(open());
        CHECK(selected() == Slots{1});
        ui.press(ImGuiKey_Escape);
        CHECK_FALSE(open());
        CHECK(ui.session().focused == Panel::modules);
    }
}

TEST_CASE("patterns are used with the mouse") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    using Slots = std::vector<std::size_t>;
    const auto selected = [&] { return ui.session().patterns().slots(); };
    const auto open = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); };
    ui.press({ImGuiKey_F3, ctrl | ImGuiKey_D});
    const auto area = ui.contents(Panel::timeline);
    const float unit = ImGui::GetFontSize() / 13.0F;
    // Four pixels for a line, and 32 for a row.
    const auto at = [&](float line, float row) {
        return ImVec2{area.position.x + line * 4 * unit, area.position.y +
                                                             ImGui::GetTextLineHeightWithSpacing() +
                                                             (row + 0.5F) * 32 * unit};
    };
    ui.click(at(10, 0));
    CHECK(selected() == Slots{0});
    ui.click(at(40, 0), ctrl);
    CHECK(selected() == Slots{0, 1});
    ui.click(at(40, 0), ctrl);
    CHECK(selected() == Slots{0});
    ui.drag(at(80, 0.4F), at(20, 0.2F)); // A frame around parts of both.
    CHECK(selected() == Slots{0, 1});
    ui.drag(at(10, 0), at(20.6F, 0));
    CHECK(ui.song().patterns[0].x == 12);
    CHECK(ui.song().patterns[1].x == 44);
    ui.press(ctrl | ImGuiKey_Z);
    ui.drag(at(10, 0), at(20.6F, 0), shift); // Without the grid.
    CHECK(ui.song().patterns[0].x == 11);
    CHECK(ui.song().patterns[1].x == 43);
    ui.press(ctrl | ImGuiKey_Z);
    CHECK(ui.song().patterns[1].x == 32);

    SUBCASE("a double click adds a pattern there") {
        ui.double_click(at(81, 0));
        REQUIRE(ui.song().patterns.size() == 3);
        CHECK(ui.song().patterns[2].x == 80);
        CHECK(ui.song().patterns[2].y == 0);
        CHECK(selected() == Slots{2});
    }
    SUBCASE("a double click on a pattern opens its properties") {
        ui.double_click(at(10, 0));
        CHECK(open());
        ui.press(ImGuiKey_Escape);
        CHECK_FALSE(open());
        CHECK(ui.song().patterns.size() == 2);
    }
    SUBCASE("a right click opens the menu") {
        ui.click(at(40, 0), 0, ImGuiMouseButton_Right);
        CHECK(open());
        CHECK(selected() == Slots{0, 1}); // Both were selected.
    }
    SUBCASE("the wheel zooms around the mouse") {
        const auto place = at(40, 0);
        ImGui::GetIO().AddMousePosEvent(place.x, place.y);
        ImGui::GetIO().AddMouseWheelEvent(0, 2);
        ui.frames(3);
        ui.click(place);
        CHECK(selected() == Slots{1});
        ui.click(at(60, 0)); // Now line 50.
        CHECK(selected() == Slots{1});
        ui.click(at(22, 0)); // Now line 31.
        CHECK(selected() == Slots{0});
    }
}

TEST_CASE("the pattern is moved with the mouse") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    REQUIRE(ui.session().edit("Resize", [](core::Project& next) {
        return core::resize_pattern(*core::pattern_for_slot(next, 0), 4, 200);
    }));
    ui.frames(2);
    const auto area = ui.contents(Panel::pattern);
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 from{area.position.x + 100, area.position.y + line * 8.5F};
    ui.drag(from, {from.x, from.y - line * 5}, 0, ImGuiMouseButton_Middle);
    const auto after = ui.session().cursor.line;
    CHECK(after >= 5);
    CHECK_FALSE(ui.session().selection);
    ui.press(alt | ImGuiKey_N);
    ui.drag(from, {from.x, from.y - line * 5});
    CHECK(ui.session().cursor.line == after + 5);
    CHECK_FALSE(ui.session().selection);
    ui.press(alt | ImGuiKey_N);
    ui.drag(from, {from.x, from.y - line * 5});
    REQUIRE(ui.session().selection);
    CHECK(ui.session().selection->lines == 6);
    ui.click({from.x, from.y - line * 2}, 0, ImGuiMouseButton_Right);
    CHECK(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup));
}

TEST_CASE("a song with 200 patterns is arranged by keyboard") {
    using core::PatternSlot;
    for (const auto keys : {app::KeyPreset::sunvox, app::KeyPreset::alternative}) {
        const bool sunvox = keys == app::KeyPreset::sunvox;
        const tests::TemporaryFolder folder;
        Interface ui(folder.path, keys);
        ui.press(ImGuiKey_Q);
        ui.app.perform(Action::focus_timeline);
        ui.frames(3);
        const auto selected = [&] { return ui.session().patterns().slots().size(); };
        while (ui.song().patterns.size() < 200) {
            ui.press({ctrl | ImGuiKey_A, ctrl | shift | ImGuiKey_D}); // Twice as many.
            REQUIRE(selected() * 2 == ui.song().patterns.size());
        }
        CHECK(ui.song().patterns.size() == 256);
        CHECK(core::song_end(ui.song()) == 256 * 32);

        // The second half goes to another row, without the grid of the lines.
        ui.press({alt | ImGuiKey_G, alt | ImGuiKey_DownArrow, alt | ImGuiKey_RightArrow});
        CHECK(ui.song().patterns[200].y == 32);
        CHECK(ui.song().patterns[200].x == 200 * 32 + 1);
        ui.press({alt | ImGuiKey_LeftArrow, alt | ImGuiKey_G});
        CHECK(ui.song().patterns[200].x == 200 * 32);

        // The cursor, and from there to the pattern and back.
        ui.press({ImGuiKey_End, ImGuiKey_Home, ImGuiKey_PageDown, ImGuiKey_PageDown,
                  shift | ImGuiKey_PageDown});
        CHECK(ui.session().timeline_cursor == 9);
        ui.press(alt | ImGuiKey_J);
        CHECK(ui.session().focused == Panel::pattern);
        CHECK(ui.session().pattern_slot == 0);
        CHECK(ui.session().cursor.line == 9);
        ui.press({ImGuiKey_DownArrow, alt | shift | ImGuiKey_J});
        CHECK(ui.session().focused == Panel::timeline);
        CHECK(ui.session().timeline_cursor == 10);

        const auto before = ui.song();
        ui.press(alt | shift | ImGuiKey_S);
        CHECK(ui.song().patterns.size() == 257);
        CHECK(ui.song().pattern_for_slot(0)->lines == 10);
        CHECK(ui.session().pattern_slot == 256);
        CHECK(ui.session().message == app::slice_warning); // The note that was typed.
        ui.press(alt | shift | ImGuiKey_S);
        CHECK(ui.song().patterns.size() == 257);
        ui.press(ctrl | ImGuiKey_Z);
        CHECK((ui.song() == before));
        ui.press(ImGuiKey_RightArrow); // The selected part is gone.
        CHECK(ui.session().pattern_slot == 0);

        ui.press(alt | ImGuiKey_R);
        CHECK(ui.song().restart_line == 10);
        const ImGuiKeyChord mute = sunvox ? ctrl | ImGuiKey_1 : ImGuiKey_M;
        const ImGuiKeyChord solo = sunvox ? ctrl | ImGuiKey_2 : ImGuiKey_S;
        const ImGuiKeyChord unmute = sunvox ? ctrl | ImGuiKey_4 : shift | ImGuiKey_M;
        ui.press({mute, solo});
        const auto slot = ui.session().pattern_slot;
        CHECK(ui.song().patterns[slot].flags == (PatternSlot::flag_mute | PatternSlot::flag_solo));
        ui.press({ctrl | ImGuiKey_A, mute});
        CHECK(std::ranges::all_of(ui.song().patterns, [](const auto& pattern) {
            return (pattern.flags & PatternSlot::flag_mute) != 0;
        }));
        ui.press(mute);
        CHECK(ui.song().patterns[slot].flags == PatternSlot::flag_solo);
        ui.press(unmute);
        CHECK_FALSE(ui.song().has_solo_pattern());
        CHECK(ui.cell(0, 1).note == 0); // No key reached the pattern.

        // From top to bottom, the arrows change their meaning.
        ui.press({alt | ImGuiKey_V, ImGuiKey_Escape});
        ui.session().select_pattern(0);
        ui.press({ImGuiKey_DownArrow, ImGuiKey_DownArrow});
        CHECK(ui.session().pattern_slot == 2);
        ui.press({alt | ImGuiKey_RightArrow, alt | ImGuiKey_DownArrow});
        CHECK(ui.song().patterns[2].x == 68);
        CHECK(ui.song().patterns[2].y == 32);
    }
}

TEST_CASE("one pattern repeats, and the next one is chosen meanwhile") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    ui.app.perform(Action::focus_timeline);
    ui.frames(3);
    ui.press({ctrl | ImGuiKey_D, ImGuiKey_F11});
    CHECK(ui.session().status().playing);
    CHECK(ui.session().status().pattern == 1);
    CHECK(ui.session().playing_line());
    ui.press(ImGuiKey_LeftArrow);
    CHECK(ui.session().pattern_slot == 0);
    CHECK(ui.session().status().pattern == 1); // Until its end.
    CHECK_FALSE(ui.session().playing_line());
    for (int i = 0; i < 300 && ui.session().status().pattern == 1; ++i) {
        ui.frame();
    }
    CHECK(ui.session().status().pattern == 0);
    ui.frames(500); // 32 lines take 3.84 seconds.
    CHECK(ui.session().status().playing);
    CHECK(ui.session().status().pattern == 0);

    ui.press({ImGuiKey_F12, ImGuiKey_End, ImGuiKey_PageUp, ImGuiKey_F10});
    CHECK_FALSE(ui.session().status().pattern);
    ui.press(ImGuiKey_PageUp); // The song goes on at the cursor.
    CHECK(ui.session().status().line >= 56);
    ui.press(shift | ImGuiKey_F12);
    CHECK(ui.session().status().line < 4);
    CHECK(ui.session().timeline_cursor == 0);

    ui.session().seek(60);
    ui.frames(60); // The song repeats, unless that is turned off.
    CHECK(ui.session().status().playing);
    CHECK(ui.session().status().line < 60);
    ui.press(alt | ImGuiKey_L);
    ui.session().seek(60);
    ui.frames(60);
    CHECK_FALSE(ui.session().status().playing);
}

TEST_CASE("the timeline is used with the mouse in both directions") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    ui.press({ImGuiKey_F3, ctrl | ImGuiKey_D});
    for (const bool vertical : {false, true}) {
        CAPTURE(vertical);
        const auto area = ui.contents(Panel::timeline);
        const float unit = ImGui::GetFontSize() / 13.0F;
        const float ruler =
            vertical ? ImGui::CalcTextSize("000000").x : ImGui::GetTextLineHeightWithSpacing();
        const auto at = [&](float line, float row) {
            const float along = line * 4 * unit;
            const float across = ruler + (row + 0.5F) * 32 * unit * (vertical ? 3.0F : 1.0F);
            return vertical ? ImVec2{area.position.x + across, area.position.y + along}
                            : ImVec2{area.position.x + along, area.position.y + across};
        };
        const auto in_ruler = [&](float line) {
            return vertical ? ImVec2{area.position.x + ruler / 2, at(line, 0).y}
                            : ImVec2{at(line, 0).x, area.position.y + ruler / 2};
        };
        ui.click(in_ruler(10.5F));
        CHECK(ui.session().timeline_cursor == 8);
        CHECK_FALSE(ui.session().status().playing);
        ui.click(in_ruler(10.5F), shift);
        CHECK(ui.session().timeline_cursor == 10);
        ui.double_click(in_ruler(5));
        CHECK(ui.session().status().playing);
        ui.app.perform(Action::stop);
        ui.frames(2);
        ui.click(at(10, 0));
        CHECK(ui.session().pattern_slot == 0);
        const auto before = ui.song();
        ui.drag(at(10, 0), at(14, 1));
        CHECK(ui.song().patterns[0].x == 4);
        CHECK(ui.song().patterns[0].y == 32);
        ui.press(ctrl | ImGuiKey_Z);
        CHECK((ui.song() == before));
        ui.app.perform(Action::toggle_vertical);
        ui.frames(2);
    }
    // Settings of the timeline are kept.
    ui.app.perform(Action::toggle_repeat);
    ui.frames(2);
    CHECK_FALSE(ui.app.settings().timeline.repeat);
    CHECK_FALSE(app::load_settings(folder.path / "settings.json").timeline.repeat);
}

TEST_CASE("notes and controllers are recorded into a new pattern") {
    const tests::TemporaryFolder folder;
    auto preset = app::KeyPreset::alternative;
    SUBCASE("alternative") {}
    SUBCASE("SunVox") { preset = app::KeyPreset::sunvox; }
    Interface ui(folder.path, preset);
    const auto before = ui.song();
    ui.press(shift | ImGuiKey_F9);
    CHECK(ui.session().recording());
    CHECK(ui.session().status().playing);
    ui.frames(300); // The song has 32 lines, or 230 frames.
    CHECK(ui.session().status().playing);
    CHECK(ui.session().status().line > 32);
    Interface::key(ImGuiKey_Z, true);
    ui.frames(20);
    Interface::key(ImGuiKey_Z, false);
    ui.frames(20);
    CHECK((ui.song() == before)); // Nothing is written meanwhile.
    ui.app.perform(Action::focus_controllers);
    ui.frames(3);
    ui.press({ImGuiKey_DownArrow, ImGuiKey_DownArrow});
    const auto& controllers = before.modules[1]->controllers;
    for (int i = 0; i < 3 && ui.song().modules[1]->controllers == controllers; ++i) {
        ui.press({ImGuiKey_DownArrow, ImGuiKey_Space, ImGuiKey_RightArrow, ImGuiKey_Space});
    }
    const auto changed = ui.song();
    CHECK(changed.patterns.size() == 1);
    CHECK(changed.modules[1]->controllers != before.modules[1]->controllers);
    ui.press(shift | ImGuiKey_F9);
    CHECK_FALSE(ui.session().recording());
    CHECK(ui.session().status().playing); // Only the recording has ended.
    REQUIRE(ui.song().patterns.size() == 2);
    CHECK(ui.session().pattern_slot == 1);
    CHECK(ui.song().patterns[1].x % 32 == 0);
    CHECK(ui.song().patterns[1].x >= 32);
    const auto& events = ui.session().pattern()->events;
    CHECK(std::ranges::any_of(events, [](const auto& e) { return e.note == 49 && e.module == 2; }));
    CHECK(std::ranges::any_of(events,
                              [](const auto& e) { return e.note == core::NoteEvent::note_off; }));
    CHECK(std::ranges::any_of(events,
                              [](const auto& e) { return e.controller != 0 && e.module == 2; }));
    ui.app.perform(Action::undo);
    CHECK((ui.song() == changed));

    // Stopping ends it too, and without any notes there is no pattern.
    ui.app.perform(Action::stop);
    ui.frames(2);
    ui.app.perform(Action::record);
    ui.frames(5);
    ui.app.perform(Action::stop);
    ui.frames(5);
    CHECK_FALSE(ui.session().recording());
    CHECK_FALSE(ui.session().status().playing);
    CHECK((ui.song() == changed));

    // What was recorded isn't lost by a new song.
    ui.app.perform(Action::undo);
    ui.frames(2);
    CHECK_FALSE(ui.session().document().modified());
    ui.app.perform(Action::record);
    ui.frames(3);
    ui.session().press(61);
    ui.frames(5);
    ui.app.perform(Action::new_song);
    ui.frames(3);
    CHECK_FALSE(ui.session().recording());
    CHECK(ui.song().patterns.size() == 2);
    CHECK(ui.session().document().modified());
}

TEST_CASE("chords and blocks are played, copied and pasted with the brush by keyboard") {
    const tests::TemporaryFolder folder;
    auto preset = app::KeyPreset::alternative;
    SUBCASE("alternative") {}
    SUBCASE("SunVox") { preset = app::KeyPreset::sunvox; }
    Interface ui(folder.path, preset);
    const auto use = [&](Action action) { ui.press(app::info(action).chords(preset)[0]); };
    use(Action::paste_brush); // It is empty.
    CHECK_FALSE(ui.session().message.empty());
    CHECK_FALSE(ui.session().document().modified());

    ui.session().writing = false;
    Interface::key(ImGuiKey_Z, true);
    ui.frame();
    Interface::key(ImGuiKey_C, true);
    ui.frame();
    Interface::key(ImGuiKey_Z, false);
    Interface::key(ImGuiKey_C, false);
    ui.frames(2);
    CHECK(ui.session().brush.has_note(49));
    CHECK(ui.session().brush.has_note(53));
    ui.session().writing = true;
    ui.press(ImGuiKey_DownArrow);
    use(Action::paste_brush);
    CHECK(ui.cell(0, 1) == note(49));
    CHECK(ui.cell(1, 1) == note(53));
    CHECK(ui.cell(0, 0).note == 0);

    // The line at the cursor sounds as long as the key is held, and at least for a moment.
    ui.session().brush.set({1, 1, {note(80)}, core::Columns::all()});
    ui.frames(30);
    ui.loudest = 0;
    ui.frames(5);
    CHECK(ui.loudest < 0.001F);
    const auto line = app::info(Action::play_line).chords(preset)[0];
    Interface::key(line, true);
    ui.frames(60);
    CHECK(ui.session().sounds(49));
    CHECK(ui.session().sounds(53));
    CHECK(ui.loudest > 0.01F);
    CHECK(ui.session().brush.has_note(53));
    CHECK_FALSE(ui.session().brush.has_note(80));
    Interface::key(line, false);
    ui.frames(3);
    CHECK_FALSE(ui.session().sounds(49));
    use(Action::play_note);
    CHECK(ui.session().sounds(49)); // Released already, but too short.
    CHECK_FALSE(ui.session().sounds(53));
    CHECK_FALSE(ui.session().brush.has_note(53));
    ui.frames(30);
    CHECK_FALSE(ui.session().sounds(49));
    use(Action::play_brush);
    CHECK(ui.session().sounds(49));
    use(Action::stop);
    use(Action::play_note_next);
    CHECK(ui.session().cursor.line == 2);
    CHECK(ui.session().brush.has_note(49));
    use(Action::play_line_next); // An empty line leaves the brush alone.
    CHECK(ui.session().cursor.line == 3);
    CHECK(ui.session().brush.has_note(49));

    // A block, which is kept in a file.
    ui.press({ImGuiKey_Home, shift | ImGuiKey_DownArrow});
    use(Action::copy_to_brush);
    CHECK(ui.session().brush.clip().lines == 2);
    const auto copied = ui.session().brush.clip().events;
    const auto song = ui.song();
    ui.platform.answer.path = folder.path / "chord";
    const auto choose = [&](int item) { // In the menu of the brush, counted from its last item.
        ui.session().menu_request = Panel::keyboard;
        ui.frames(3);
        for (int i = 0; i < item; ++i) {
            ui.press(ImGuiKey_UpArrow);
        }
        ui.press(ImGuiKey_Enter);
    };
    constexpr int save = 3; // Below it are "Larger" and "Show"; "Smaller" is disabled.
    choose(save);
    CHECK(ui.platform.last_kind == FileKind::save_brush);
    REQUIRE(std::filesystem::exists(folder.path / "chord.trackerbrush"));
    ui.session().brush.set({1, 1, {note(80)}, core::Columns::all()});
    ui.platform.answer.path = folder.path / "chord.trackerbrush";
    choose(save + 1);
    CHECK(ui.platform.last_kind == FileKind::open_brush);
    CHECK((ui.session().brush.clip().events == copied));
    CHECK((ui.song() == song));
}

TEST_CASE("a chord from MIDI becomes the brush") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path);
    for (const auto key : std::to_array<std::uint8_t>({60, 64, 67})) {
        static_cast<void>(ui.platform.midi->push({{0x90, key, 100}, 3}));
    }
    ui.frame();
    for (const auto key : std::to_array<std::uint8_t>({60, 64, 67})) {
        static_cast<void>(ui.platform.midi->push({{0x80, key, 0}, 3}));
    }
    ui.frame();
    CHECK(ui.session().brush.clip().tracks == 3);
    CHECK(ui.session().brush.clip().events[2].velocity == 101);
    static_cast<void>(ui.platform.midi->push({{0x90, 72, 100}, 3}));
    ui.frame();
    CHECK(ui.session().brush.clip().tracks == 1);
}

TEST_CASE("the mouse draws with the brush, and picks it up") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    const auto place = ui.contents(Panel::pattern).position;
    const float width = ImGui::GetFontSize() / 2;
    const float height = ImGui::GetTextLineHeightWithSpacing();
    const auto at = [&](float column, float line) {
        return ImVec2{place.x + (6 + column) * width, place.y + (line + 1.5F) * height};
    };
    const auto before = ui.song();
    ui.session().draw_tool = app::DrawTool::brush;
    ui.drag(at(1, 0), at(1, 3));
    CHECK((ui.song() == before));
    CHECK_FALSE(ui.session().message.empty());
    ui.session().brush.set({2, 2, {note(49), note(53), note(50), {}}, core::Columns::all()});
    ui.drag(at(1, 0), at(1, 4));
    for (std::uint32_t line = 0; line < 5; ++line) {
        CHECK(ui.cell(0, line) == note(line % 2 == 0 ? 49 : 50));
        CHECK(ui.cell(1, line) == (line % 2 == 0 ? note(53) : core::NoteEvent{}));
    }
    CHECK(ui.cell(0, 5) == core::NoteEvent{});
    const auto drawn = ui.song();

    ui.session().draw_tool = app::DrawTool::pick;
    ui.click(at(1, 3));
    CHECK((ui.session().brush.clip().events == std::vector{note(50)}));
    CHECK((ui.song() == drawn));
    ui.press(ctrl | ImGuiKey_Z);
    CHECK((ui.song() == before)); // One step.
}

TEST_CASE("the keyboard has several sizes and ten octaves") {
    const tests::TemporaryFolder folder;
    Interface ui(folder.path, app::KeyPreset::sunvox);
    for (int size = 1; size <= app::Settings::max_keyboard_size; ++size) {
        CHECK(ui.app.settings().keyboard_size == size);
        ui.frames(2);
        // A click at the left end plays the lowest note that is visible, and one of the octave
        // that the keys of the computer play is always among them.
        for (const int octave : {0, 9, 4}) {
            ui.session().octave = octave;
            ui.frames(3);
            const auto pattern = ui.contents(Panel::pattern);
            const auto place =
                ImVec2{ui.session().contents[0].position.x + 40,
                       pattern.position.y + pattern.size.y + ImGui::GetFontSize() * 3.5F};
            ui.click(place);
            const auto& events = ui.session().brush.clip().events;
            REQUIRE(events.size() == 1);
            CHECK(events[0].note >= 1);
            CHECK(events[0].note <= octave * 12 + 12);
        }
        ui.press(alt | ImGuiKey_K);
    }
    CHECK(ui.app.settings().keyboard_size == app::Settings::max_keyboard_size);
    ui.press({alt | shift | ImGuiKey_K, alt | shift | ImGuiKey_K});
    CHECK(ui.app.settings().keyboard_size == app::Settings::max_keyboard_size - 2);
    ImGui::GetIO().DisplaySize = {100, 60};
    ui.press(alt | ImGuiKey_K);
    ui.frames(3);
}

TEST_CASE("the Touch Theremin plays and writes pitches between the keys") {
    const tests::TemporaryFolder folder;
    auto preset = app::KeyPreset::alternative;
    SUBCASE("alternative") {}
    SUBCASE("SunVox") { preset = app::KeyPreset::sunvox; }
    Interface ui(folder.path, preset);
    const auto open = [] { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); };
    const auto before = ui.song();
    ui.press(app::info(Action::theremin).chords(preset)[0]);
    CHECK(open());
    ui.press({ImGuiKey_RightArrow, ctrl | ImGuiKey_RightArrow, ImGuiKey_DownArrow});
    CHECK((ui.song() == before));
    ui.loudest = 0;
    Interface::key(ImGuiKey_Space, true);
    ui.frames(10);
    CHECK(ui.session().touching());
    CHECK(ui.loudest > 0.01F);
    ui.press(ImGuiKey_RightArrow); // It moves while it sounds.
    CHECK(ui.session().touching());
    Interface::key(ImGuiKey_Space, false);
    ui.frames(3);
    CHECK_FALSE(ui.session().touching());
    CHECK((ui.song() == before)); // Only with Shift.
    ui.press(shift | ImGuiKey_Space);
    // C5, up two semitones and a sixteenth of one.
    const auto cell = ui.cell(0, 0);
    CHECK(cell.note == core::NoteEvent::set_pitch);
    CHECK(cell.module == 2);
    CHECK(cell.value == 0x7800 - 62 * 256 - 16);
    CHECK(cell.velocity == (192 - 16) / 2 + 1);
    CHECK(ui.session().cursor.line == 1);

    // With the mouse, in the middle of the window.
    const auto place = ImVec2{640, 400};
    ui.click(place, shift);
    CHECK(ui.cell(0, 1).note == core::NoteEvent::set_pitch);
    CHECK(ui.cell(0, 2) == core::NoteEvent{});
    CHECK_FALSE(ui.session().touching());

    // The value of an effect isn't overwritten.
    ui.session().edit("Prepare", [](core::Project& next) {
        *core::cell(*core::pattern_for_slot(next, 0), 0, 2) = {.effect = 1, .value = 5};
    });
    ui.click(place, shift);
    CHECK(ui.cell(0, 2) == core::NoteEvent{.effect = 1, .value = 5});
    CHECK_FALSE(ui.session().message.empty());

    // Closing the window ends the note.
    Interface::key(ImGuiKey_Space, true);
    ui.frames(3);
    CHECK(ui.session().touching());
    ui.press(ImGuiKey_Escape);
    CHECK_FALSE(open());
    CHECK_FALSE(ui.session().touching());
    Interface::key(ImGuiKey_Space, false);
    ui.frames(3);
}
