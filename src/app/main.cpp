// The tracker's window: connects the interface with SDL, the sound card and MIDI.

#include "app/app.h"
#include "io/audio_device.h"
#include "io/midi_input.h"
#include "io/midi_output.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The backend doesn't declare it in its header, but offers it to others.
ImGuiKey ImGui_ImplSDL3_KeyEventToImGuiKey(SDL_Keycode keycode, SDL_Scancode scancode);

namespace {

using tracker::app::App;
using tracker::app::ChosenFile;
using tracker::app::FileKind;

struct Options {
    std::string song;
    std::string folder;     ///< For settings and autosaved songs.
    std::string screenshot; ///< Draws some frames, saves the last one, and quits.
    int frames = 10;
    bool silent = false; ///< Uses no sound card and no MIDI ports.
};

/// Where a key is on a US keyboard. Only for keys that can play notes.
SDL_Scancode position_of(ImGuiKey key) {
    if (key >= ImGuiKey_A && key <= ImGuiKey_Z) {
        return static_cast<SDL_Scancode>(SDL_SCANCODE_A + (key - ImGuiKey_A));
    }
    if (key >= ImGuiKey_1 && key <= ImGuiKey_9) {
        return static_cast<SDL_Scancode>(SDL_SCANCODE_1 + (key - ImGuiKey_1));
    }
    switch (key) {
    case ImGuiKey_0:
        return SDL_SCANCODE_0;
    case ImGuiKey_Comma:
        return SDL_SCANCODE_COMMA;
    case ImGuiKey_Period:
        return SDL_SCANCODE_PERIOD;
    case ImGuiKey_Slash:
        return SDL_SCANCODE_SLASH;
    case ImGuiKey_Semicolon:
        return SDL_SCANCODE_SEMICOLON;
    case ImGuiKey_Equal:
        return SDL_SCANCODE_EQUALS;
    case ImGuiKey_LeftBracket:
        return SDL_SCANCODE_LEFTBRACKET;
    case ImGuiKey_RightBracket:
        return SDL_SCANCODE_RIGHTBRACKET;
    default:
        return SDL_SCANCODE_UNKNOWN;
    }
}

/// Results of file dialogs, which can arrive on any thread and even after the window has closed.
class DialogResults {
public:
    using Done = std::function<void(const ChosenFile&)>;

    void add(ChosenFile file, Done done) {
        const std::scoped_lock lock(mutex_);
        results_.emplace_back(std::move(file), std::move(done));
    }
    void deliver() {
        std::vector<std::pair<ChosenFile, Done>> results;
        {
            const std::scoped_lock lock(mutex_);
            results.swap(results_);
        }
        for (const auto& [file, done] : results) {
            done(file);
        }
    }

private:
    std::mutex mutex_;
    std::vector<std::pair<ChosenFile, Done>> results_;
};

class SdlPlatform final : public tracker::app::Platform {
public:
    SdlPlatform(SDL_Window* window, bool silent) : window_(window), silent_(silent) {}
    ~SdlPlatform() override { stop(); }

    void deliver_files() { results_->deliver(); }

    void choose_file(FileKind kind, const std::filesystem::path& suggestion,
                     std::function<void(const ChosenFile&)> done) override {
        static constexpr std::array songs{
            SDL_DialogFileFilter{"Songs", "tracker;sunvox;mid;midi;xm;mod"},
            SDL_DialogFileFilter{"All files", "*"}};
        static constexpr std::array own_songs{SDL_DialogFileFilter{"Songs", "tracker"}};
        static constexpr std::array midi{SDL_DialogFileFilter{"MIDI files", "mid"}};
        static constexpr std::array wav{SDL_DialogFileFilter{"WAV files", "wav"}};
        static constexpr std::array sounds{
            SDL_DialogFileFilter{"Sounds", "wav;wave;aif;aiff;aifc;flac;ogg;oga;mp3;xi;raw"},
            SDL_DialogFileFilter{"All files", "*"}};
        static constexpr std::array ogg{SDL_DialogFileFilter{"OGG files", "ogg;oga"},
                                        SDL_DialogFileFilter{"All files", "*"}};
        static constexpr std::array modules{
            SDL_DialogFileFilter{"Modules", "trackermodule;sunsynth"},
            SDL_DialogFileFilter{"All files", "*"}};
        static constexpr std::array own_modules{SDL_DialogFileFilter{"Modules", "trackermodule"}};
        static constexpr std::array brushes{
            SDL_DialogFileFilter{"Brushes and songs", "trackerbrush;tracker;sunvox"},
            SDL_DialogFileFilter{"All files", "*"}};
        static constexpr std::array own_brushes{SDL_DialogFileFilter{"Brushes", "trackerbrush"}};
        static constexpr std::array themes{SDL_DialogFileFilter{"Themes", "trackertheme"}};
        struct Request {
            std::shared_ptr<DialogResults> results;
            DialogResults::Done done;
        };
        auto request = std::make_unique<Request>(results_, std::move(done));
        const auto finish = [](void* data, const char* const* files, int /*filter*/) {
            const std::unique_ptr<Request> owned(static_cast<Request*>(data));
            ChosenFile file;
            if (files == nullptr) {
                file.error = SDL_GetError();
                if (file.error.empty()) {
                    file.error = "there is no file dialog";
                }
            } else if (files[0] != nullptr) {
                file.path = tracker::editor::from_utf8(files[0]);
            }
            owned->results->add(std::move(file), std::move(owned->done));
        };
        const auto start = tracker::editor::to_utf8(suggestion);
        const char* const location = start.empty() ? nullptr : start.c_str();
        switch (kind) {
        case FileKind::open_song:
            SDL_ShowOpenFileDialog(finish, request.release(), window_, songs.data(),
                                   static_cast<int>(songs.size()), location, false);
            break;
        case FileKind::save_song:
            SDL_ShowSaveFileDialog(finish, request.release(), window_, own_songs.data(),
                                   static_cast<int>(own_songs.size()), location);
            break;
        case FileKind::export_wav:
            SDL_ShowSaveFileDialog(finish, request.release(), window_, wav.data(),
                                   static_cast<int>(wav.size()), location);
            break;
        case FileKind::export_midi:
            SDL_ShowSaveFileDialog(finish, request.release(), window_, midi.data(),
                                   static_cast<int>(midi.size()), location);
            break;
        case FileKind::open_sound:
            SDL_ShowOpenFileDialog(finish, request.release(), window_, sounds.data(),
                                   static_cast<int>(sounds.size()), location, false);
            break;
        case FileKind::open_ogg:
            SDL_ShowOpenFileDialog(finish, request.release(), window_, ogg.data(),
                                   static_cast<int>(ogg.size()), location, false);
            break;
        case FileKind::open_module:
            SDL_ShowOpenFileDialog(finish, request.release(), window_, modules.data(),
                                   static_cast<int>(modules.size()), location, false);
            break;
        case FileKind::save_module:
            SDL_ShowSaveFileDialog(finish, request.release(), window_, own_modules.data(),
                                   static_cast<int>(own_modules.size()), location);
            break;
        case FileKind::open_brush:
            SDL_ShowOpenFileDialog(finish, request.release(), window_, brushes.data(),
                                   static_cast<int>(brushes.size()), location, false);
            break;
        case FileKind::save_brush:
            SDL_ShowSaveFileDialog(finish, request.release(), window_, own_brushes.data(),
                                   static_cast<int>(own_brushes.size()), location);
            break;
        case FileKind::open_theme:
            SDL_ShowOpenFileDialog(finish, request.release(), window_, themes.data(),
                                   static_cast<int>(themes.size()), location, false);
            break;
        case FileKind::save_theme:
            SDL_ShowSaveFileDialog(finish, request.release(), window_, themes.data(),
                                   static_cast<int>(themes.size()), location);
            break;
        }
    }

    void start_sound(tracker::engine::Player& player, tracker::app::MidiQueue& queue,
                     const tracker::app::SoundSettings& settings) override {
        tracker::io::AudioConfig config;
        config.driver = settings.driver;
        config.sample_rate = settings.sample_rate;
        rate_ = settings.sample_rate;
        config.buffer_frames = settings.buffer_frames;
        config.output = settings.output;
        config.record = settings.listen;
        config.input = settings.input;
        config.simulate = silent_;
        listening_ = settings.listen;
        if (!silent_) { // Before the sound, or the first notes would be lost.
            midi_out_.open(tracker::engine::midi_port_id, [&player](tracker::io::TimedMidi& next) {
                tracker::engine::OutgoingMidi outgoing;
                if (!player.next_midi(outgoing)) {
                    return false;
                }
                const auto& message = outgoing.message;
                next = {outgoing.port, message.bytes, message.size, message.time};
                return true;
            });
        }
        error_ = audio_.open(config, [&player](const tracker::io::AudioBlock& block) {
            player.hear(block.input_left, block.input_right);
            player.render(block.left, block.right);
        });
        if (!silent_) {
            const auto wanted = [midi = settings.midi](const std::string& port) {
                return midi.listens_to(port);
            };
            midi_.open(wanted, [&player, &queue, midi = settings.midi](
                                   const std::string& port, std::span<const std::uint8_t> bytes) {
                tracker::engine::MidiMessage message;
                if (bytes.size() > message.bytes.size()) {
                    return;
                }
                std::copy(bytes.begin(), bytes.end(), message.bytes.begin());
                message.size = static_cast<std::uint8_t>(bytes.size());
                message.time = tracker::engine::Player::now();
                if (const auto used = midi.filter(port, message)) {
                    player.send_midi(*used);
                    constexpr std::uint8_t clock = 0xF8; // Too many, and the window has no use.
                    if (used->bytes[0] != clock) {
                        static_cast<void>(queue.push(*used)); // Full if nobody looks at it.
                    }
                }
            });
        }
        describe();
    }
    void stop_sound() override { stop(); }
    std::string poll_sound() override {
        // Looking for devices is slow.
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_poll_) {
            next_poll_ = now + std::chrono::seconds(1);
            if (audio_.poll()) {
                error_.clear();
            }
            if (!silent_) {
                static_cast<void>(midi_.poll());
                static_cast<void>(midi_out_.poll());
            }
            describe();
        }
        return status_;
    }
    std::vector<std::string> drivers() override {
        return silent_ ? std::vector<std::string>() : tracker::io::AudioDevice::drivers();
    }
    std::vector<std::string> outputs(const std::string& driver) override {
        return silent_ ? std::vector<std::string>()
                       : tracker::io::AudioDevice::names(driver).outputs;
    }
    std::vector<std::string> inputs(const std::string& driver) override {
        return silent_ ? std::vector<std::string>()
                       : tracker::io::AudioDevice::names(driver).inputs;
    }
    std::vector<std::string> midi_inputs() override {
        return silent_ ? std::vector<std::string>() : tracker::io::MidiInput::names();
    }
    std::vector<std::string> open_midi_inputs() override { return midi_.open_ports(); }
    void play_devices(const std::vector<std::string>& ports) override {
        std::vector<std::uint64_t> ids(ports.size());
        std::ranges::transform(ports, ids.begin(), tracker::engine::midi_port_id);
        midi_out_.want(std::move(ids));
    }
    std::vector<std::string> midi_outputs() override {
        return silent_ ? std::vector<std::string>() : tracker::io::MidiOutput::names();
    }

    ImGuiKey key_at(ImGuiKey key) const override {
        const auto scancode = position_of(key);
        if (scancode == SDL_SCANCODE_UNKNOWN) {
            return key;
        }
        // The same way that the backend takes for a pressed key.
        const auto keycode = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, true);
        const auto result = ImGui_ImplSDL3_KeyEventToImGuiKey(keycode, scancode);
        return result == ImGuiKey_None ? key : result;
    }

private:
    void stop() {
        midi_.close();
        midi_out_.close();
        audio_.close();
    }
    void describe() {
        // What the card has buffered is heard that much later.
        midi_out_.set_delay(static_cast<std::int64_t>(audio_.buffered() * 1.0e9));
        if (!audio_.running()) {
            status_ = "No sound: " + error_;
            return;
        }
        const auto device_rate = audio_.device_rate();
        status_ = std::format(
            "{} ({}), {} Hz{}, {:.0f} ms", audio_.output_name(), audio_.driver(), rate_,
            device_rate == rate_ ? std::string() : std::format(" converted to {} Hz", device_rate),
            audio_.buffered() * 1000.0);
        if (audio_.recording()) {
            status_ += ", listening to " + audio_.input_name();
        } else if (listening_) {
            status_ += ", but no sound input";
        }
    }

    SDL_Window* window_;
    bool silent_;
    std::shared_ptr<DialogResults> results_ = std::make_shared<DialogResults>();
    std::uint32_t rate_ = 0; ///< That the engine uses.
    bool listening_ = false; ///< Or trying to.
    std::string error_;
    std::string status_;
    std::chrono::steady_clock::time_point next_poll_;
    tracker::io::MidiInput midi_;
    tracker::io::MidiOutput midi_out_;
    tracker::io::AudioDevice audio_;
};

/// Names in songs can use any script, which the built-in font doesn't have.
void add_system_font() {
    constexpr std::array candidates{
        "C:/Windows/Fonts/segoeui.ttf",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
    };
    for (const char* const file : candidates) {
        if (SDL_GetPathInfo(file, nullptr)) {
            ImFontConfig config;
            config.MergeMode = true;
            ImGui::GetIO().Fonts->AddFontFromFileTTF(file, 0.0F, &config);
            return;
        }
    }
}

std::string sdl_error(const char* what) { return std::format("{}: {}", what, SDL_GetError()); }

bool save_screenshot(SDL_Renderer* renderer, const std::string& path) {
    const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
        SDL_RenderReadPixels(renderer, nullptr), SDL_DestroySurface);
    return surface && SDL_SaveBMP(surface.get(), path.c_str());
}

/// As large as it was, if the screen has the room.
void restore_window(SDL_Window* window, const tracker::app::WindowSettings& settings) {
    const float scale = std::max(SDL_GetWindowDisplayScale(window), 1.0F);
    auto width = static_cast<int>(std::lround(static_cast<float>(settings.width) * scale));
    auto height = static_cast<int>(std::lround(static_cast<float>(settings.height) * scale));
    SDL_Rect screen;
    if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &screen)) {
        width = std::min(width, screen.w);
        height = std::min(height, screen.h);
    }
    SDL_SetWindowSize(window, width, height);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    if (settings.maximized) {
        SDL_MaximizeWindow(window);
    }
}

void keep_window(SDL_Window* window, App& app) {
    int width = 0;
    int height = 0;
    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0 ||
        !SDL_GetWindowSize(window, &width, &height)) {
        return;
    }
    const float scale = std::max(SDL_GetWindowDisplayScale(window), 1.0F);
    app.keep_window(static_cast<std::int32_t>(std::lround(static_cast<float>(width) / scale)),
                    static_cast<std::int32_t>(std::lround(static_cast<float>(height) / scale)),
                    (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0);
}

/// Returns an error, or nothing.
std::string run_window(const Options& options, SDL_Window* window, SDL_Renderer* renderer) {
    std::string folder = options.folder;
    if (folder.empty()) {
        // The names are placeholders until the project has one.
        const std::unique_ptr<char, decltype(&SDL_free)> path(SDL_GetPrefPath("", "tracker"),
                                                              SDL_free);
        if (!path) {
            return sdl_error("no folder for settings");
        }
        folder = path.get();
    }
    SdlPlatform platform(window, options.silent);
    App app(platform, tracker::editor::from_utf8(folder));
    const bool remembers = options.screenshot.empty();
    if (remembers) {
        restore_window(window, app.settings().window);
    }
    if (!options.song.empty()) {
        app.open(tracker::editor::from_utf8(options.song));
    } else {
        app.start();
    }
    std::string title;
    int frames = 0;
    std::uint64_t next_frame = 0; ///< In nanoseconds.
    while (!app.finished()) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                app.request_quit();
            } else if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
                app.request_open(tracker::editor::from_utf8(event.drop.data));
            }
        }
        platform.deliver_files();
        app.apply_style(SDL_GetWindowDisplayScale(window));
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        app.frame();
        ImGui::Render();
        if (auto wanted = app.window_title(); wanted != title) {
            title = std::move(wanted);
            SDL_SetWindowTitle(window, title.c_str());
        }
        const auto density = ImGui::GetIO().DisplayFramebufferScale;
        SDL_SetRenderScale(renderer, density.x, density.y);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (!options.screenshot.empty() && ++frames >= options.frames) {
            return save_screenshot(renderer, options.screenshot) ? std::string()
                                                                 : sdl_error("screenshot");
        }
        SDL_RenderPresent(renderer);
        if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0) {
            SDL_Delay(50); // Nothing limits the rate then.
        }
        if (const auto rate = app.settings().window.frame_rate; rate > 0) {
            const auto length = SDL_NS_PER_SECOND / static_cast<std::uint64_t>(rate);
            const auto now = SDL_GetTicksNS();
            if (now < next_frame) {
                SDL_DelayNS(next_frame - now);
            }
            next_frame = std::max(next_frame, now) + length;
        }
    }
    if (remembers) {
        keep_window(window, app);
    }
    return {};
}

std::string run(const Options& options) {
    const float scale = std::max(SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()), 1.0F);
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer(
            "Tracker", static_cast<int>(1280 * scale), static_cast<int>(800 * scale),
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &window, &renderer)) {
        return sdl_error("no window");
    }
    SDL_SetRenderVSync(renderer, 1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr; // The layout is ours.
    io.Fonts->AddFontDefaultVector();
    add_system_font();
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);
    std::string error;
    try {
        error = run_window(options, window, renderer);
    } catch (const std::exception& exception) {
        error = exception.what();
    }
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    return error;
}

std::optional<Options> parse(std::span<char*> arguments) {
    Options options;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string_view name = arguments[i];
        if (name == "--silent") {
            options.silent = true;
            continue;
        }
        if (!name.starts_with("--")) {
            options.song = name;
            continue;
        }
        if (++i == arguments.size()) {
            return std::nullopt;
        }
        const std::string_view value = arguments[i];
        if (name == "--folder") {
            options.folder = value;
        } else if (name == "--screenshot") {
            options.screenshot = value;
        } else if (name == "--frames") {
            const auto result =
                std::from_chars(value.data(), value.data() + value.size(), options.frames);
            if (result.ec != std::errc{} || options.frames < 1) {
                return std::nullopt;
            }
        } else {
            return std::nullopt;
        }
    }
    return options;
}

} // namespace

int main(int argc, char** argv) {
    const auto options =
        parse(std::span(argv, static_cast<std::size_t>(argc)).subspan(argc > 0 ? 1 : 0));
    if (!options) {
        SDL_Log("usage: tracker [--silent] [--folder SETTINGS] [--screenshot FILE.bmp] "
                "[--frames COUNT] [SONG]");
        return 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("%s", sdl_error("SDL").c_str());
        return 1;
    }
    const auto error = run(*options);
    if (!error.empty()) {
        SDL_Log("%s", error.c_str());
        if (options->screenshot.empty()) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tracker", error.c_str(), nullptr);
        }
    }
    SDL_Quit();
    return error.empty() ? 0 : 1;
}
