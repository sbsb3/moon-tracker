#include "app/help.h"

#include <array>
#include <cstddef>

namespace tracker::app {

namespace {

constexpr std::array topics{
    HelpTopic{
        "Begin",
        "A song consists of modules, which make and change sound, and of patterns, which say "
        "what the modules play. The timeline says when each pattern plays.\n"
        "Add a module with [module.add] and connect it to the output, straight or through "
        "effects. New modules are connected already.\n"
        "Go to the pattern with [focus.pattern] and play on the letters of the keyboard. They "
        "lie like the keys of a piano. While writing is on ([edit.toggle]), the notes land in "
        "the pattern.\n"
        "Play the song with [play.song], the pattern alone with [play.pattern], and stop with "
        "[play.stop].\n"
        "Undo with [undo], and redo with [redo]."},
    HelpTopic{"Panels",
              "[focus.pattern] goes to the pattern, [focus.controllers] to the controllers, "
              "[focus.modules] to the modules and [focus.timeline] to the timeline.\n"
              "Drag the bars between the panels to change their sizes. [layout.next] goes to the "
              "next arrangement.\n"
              "[menu.main] opens the main menu, and [menu.panel] that of the panel. A right click "
              "opens it too.\n"
              "[view.larger] and [view.smaller] change the size of everything."},
    HelpTopic{
        "Pattern",
        "Each track has columns for note, velocity, module, controller, effect and value. The "
        "last four digits are the value of the controller or effect.\n"
        "Hold Shift and move the cursor to select a block. Copy it with [copy] and paste "
        "it with [paste].\n"
        "[octave.up] and [octave.down] choose the octave of the keyboard.\n"
        "A note ends where the next one of its track begins, or at a note off "
        "([note_off])."},
    HelpTopic{
        "Modules",
        "Drag from one module to another while you hold Shift to connect them, or to take the "
        "link away. By keyboard, use [module.connect].\n"
        "Modules that send values, such as MultiCtl and Sound2Ctl, can move a single controller of "
        "another module: use [module.connect_controller], choose the receiver and then its "
        "controller. The menu of a controller has the same under \"Moved by\".\n"
        "The controllers of the selected module are beside the modules. Drag their bars, or "
        "use the arrow keys.\n"
        "Some modules have a curve below their controllers: draw it with the mouse, or choose a "
        "point and its value.\n"
        "A Sampler shows its sample there. Drag over it to select a part, and turn the wheel while "
        "you hold Ctrl to zoom or Shift to scroll.\n"
        "It loads WAV, AIFF, FLAC, OGG and MP3 files as samples. An XI file is a whole "
        "instrument, which takes the place of everything in the Sampler. For any other file, it "
        "asks how the values are stored, and loads them as raw data.\n"
        "It has envelopes too, for volume, panning and pitch: drag their points, and double-click "
        "to add or remove one.\n"
        "An effect inside it, such as a Filter, gives every note a filter of its own. Four more "
        "envelopes can move the controllers of the effect, which is off if none of them is on.\n"
        "A Vorbis player plays an OGG file, which the song then contains. Use it for long "
        "recordings.\n"
        "A SpectraVoice has a spectrum: drag the points of its harmonics, or hold Shift to change "
        "their width. A double click adds or removes one.\n"
        "ADSR and FMX show an envelope above their controllers: drag the ends of its attack, decay "
        "and release.\n"
        "A MetaModule has a whole song inside. [module.open_inside] shows it in all panels, and "
        "[song.close_inside] goes back. Meanwhile only the song inside plays.\n"
        "The menu of a controller resets it, writes it into the pattern, or gives it to a "
        "controller of your MIDI device.\n"
        "The menu of the modules chooses how they show their sound: as a wave, as a spectrum, from "
        "low notes at the left to high ones at the right, or in stereo, where a narrow upright "
        "shape means that both channels are alike. The properties of a module can choose another "
        "picture for it alone. The menu also has a grid, on which modules stay when they are "
        "moved.\n"
        "MIDI devices play the selected module. To play several at once, open the properties of "
        "each with a double click or [module.properties], and give it a MIDI channel.\n"
        "There you can also choose a MIDI device that plays what the module gets. In patterns, "
        "controllers 80 to FF are those of the device."},
    HelpTopic{"Timeline",
              "Patterns that lie at the same time play together. Move them by dragging, or hold "
              "Alt and use the arrow keys.\n"
              "[pattern.add] adds a pattern and [pattern.clone] a clone. A clone always plays the "
              "same as its original, whichever of them you edit."},
    HelpTopic{"Record and export",
              "[play.record] records what you play on the keyboard and on MIDI devices into a new "
              "pattern.\n"
              "A Sampler records the sound of the modules that are connected to it: use the button "
              "Record among its samples. For a microphone, connect an Input module, and choose the "
              "sound input in the settings.\n"
              "[song.export] writes the song as WAV, in one file or in one for each module that is "
              "linked to the output. [song.export_midi] writes only the notes, as a MIDI file, and "
              "[song.open] reads such files too, and songs of FastTracker (XM) and ProTracker "
              "(MOD).\n"
              "Another MIDI device can start and stop the song and set its tempo. Choose the "
              "device in the settings, and what it can do in [song.properties].\n"
              "Unsaved changes are copied from time to time, and offered after a crash. "
              "[song.backup] keeps a copy whenever you like."},
};

} // namespace

std::span<const HelpTopic> help_topics() { return topics; }

std::string help_text(std::string_view text, const Shortcuts& shortcuts) {
    std::string result;
    while (!text.empty()) {
        const auto open = text.find('[');
        const auto close = open == std::string_view::npos ? open : text.find(']', open);
        if (close == std::string_view::npos) {
            break;
        }
        const auto id = text.substr(open + 1, close - open - 1);
        std::string shown(text.substr(open, close - open + 1));
        for (std::size_t i = 0; i < action_count; ++i) {
            const auto& action = info(static_cast<Action>(i));
            if (action.id == id) {
                shown = shortcuts.text(action.action);
                if (shown.empty()) { // The user has removed it.
                    shown = std::string("\"") + action.label + "\" in the menus";
                }
            }
        }
        result += text.substr(0, open);
        result += shown;
        text.remove_prefix(close + 1);
    }
    result += text;
    return result;
}

} // namespace tracker::app
