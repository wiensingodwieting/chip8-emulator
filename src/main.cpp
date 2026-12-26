#include "Chip8.hpp"
#include "Ui.hpp"

#include <SDL.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Profile = Chip8Profile;

constexpr std::array Profiles{Profile::Modern, Profile::Original, Profile::SuperChip, Profile::XoChip};
constexpr std::array<std::string_view, 4> ProfileNames{"modern", "original", "superchip", "xochip"};
constexpr std::array<SDL_Keycode, 16> KeyMap{
    SDLK_x, SDLK_1, SDLK_2, SDLK_3, SDLK_q, SDLK_w, SDLK_e, SDLK_a,
    SDLK_s, SDLK_d, SDLK_z, SDLK_c, SDLK_4, SDLK_r, SDLK_f, SDLK_v
};

struct Palette {
    std::string_view name;
    std::array<std::uint32_t, 4> colors;
};
constexpr std::array<Palette, 4> Palettes{{
    {"Classic", {0x0D1014FF, 0xEDF1F5FF, 0x83AFFFFF, 0xFFFFFFFF}},
    {"Matrix", {0x001A08FF, 0x00FF41FF, 0x007E20FF, 0xC7FF8FFF}},
    {"Game Boy", {0x0F380FFF, 0x9BBC0FFF, 0x306230FF, 0x8BAC0FFF}},
    {"Cyberpunk", {0x10002BFF, 0xFF2BD6FF, 0x1FDBFFFF, 0xFFF7B7FF}},
}};

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string path_text(const fs::path& path) {
    try {
        const auto str = path.u8string();
        return std::string(str.begin(), str.end());
    } catch (const fs::filesystem_error&) {
        return "<unprintable path>";
    }
}

fs::path utf8_path(std::string_view str) {
    return fs::path(std::u8string(str.begin(), str.end()));
}

std::string hex(unsigned value, int width) {
    std::ostringstream out;
    out << std::hex << std::uppercase << std::setfill('0') << std::setw(width) << value;
    return out.str();
}

std::size_t profile_index(Profile profile) {
    return static_cast<std::size_t>(std::find(Profiles.begin(), Profiles.end(), profile) - Profiles.begin());
}

std::optional<Profile> parse_profile(std::string value) {
    value = lower(std::move(value));
    if (value == "schip" || value == "super-chip") return Profile::SuperChip;
    if (value == "xo-chip" || value == "xo") return Profile::XoChip;
    for (std::size_t i = 0; i < Profiles.size(); ++i)
        if (value == ProfileNames[i]) return Profiles[i];
    return std::nullopt;
}

bool parse_number(std::string_view text, int& value, int first, int last) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
           value >= first && value <= last;
}

struct Options {
    fs::path rom;
    Profile profile = Profile::Modern;
    int scale = 10;
    int hz = 700;
    int frames = 0;
    bool fullscreen = false;
    bool help = false;
    bool smoke = false;
};

void usage(const char* name) {
    std::cout << "Usage: " << name << " [options] [ROM]\n"
              << "  --profile modern|original|superchip|xochip\n"
              << "  --scale N       initial integer scale (1-32)\n"
              << "  --speed N       CPU cycles per second (60-20000)\n"
              << "  --frames N      exit after N update iterations (testing)\n"
              << "  --fullscreen    start fullscreen\n"
              << "  --help          show usage\n";
}

bool parse_options(int argc, char** argv, Options& result, std::string& error) {
    bool positional = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (!positional && arg == "--") { positional = true; continue; }
        if (!positional && (arg == "--help" || arg == "-h")) { result.help = true; continue; }
        if (!positional && arg == "--fullscreen") { result.fullscreen = true; continue; }
        if (!positional && arg == "--smoke-test") { result.smoke = true; continue; }
        if (!positional && arg.starts_with("--")) {
            const auto split = arg.find('=');
            const auto key = arg.substr(0, split);
            if (key != "--profile" && key != "--scale" && key != "--speed" && key != "--frames") {
                error = "Unknown option: " + key;
                return false;
            }
            std::string value;
            if (split == std::string::npos) {
                if (++i == argc) { error = key + " requires a value"; return false; }
                value = argv[i];
            } else value = arg.substr(split + 1);
            if (key == "--profile") {
                const auto profile = parse_profile(value);
                if (!profile) { error = "Unknown profile: " + value; return false; }
                result.profile = *profile;
            } else if (key == "--scale" && !parse_number(value, result.scale, 1, 32)) {
                error = "Scale must be an integer from 1 to 32"; return false;
            } else if (key == "--speed" && !parse_number(value, result.hz, 60, 20000)) {
                error = "Speed must be an integer from 60 to 20000"; return false;
            } else if (key == "--frames" && !parse_number(value, result.frames, 1, 100000)) {
                error = "Frames must be an integer from 1 to 100000"; return false;
            }
        } else {
            if (!result.rom.empty()) { error = "Only one ROM path may be supplied"; return false; }
            try { result.rom = utf8_path(arg); }
            catch (const fs::filesystem_error&) { error = "Invalid ROM path"; return false; }
        }
    }
    return true;
}

class Audio {
public:
    bool open() {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
        SDL_AudioSpec desired{};
        desired.freq = 44100;
        desired.format = AUDIO_S16SYS;
        desired.channels = 1;
        desired.samples = 512;
        desired.callback = callback;
        desired.userdata = this;
        device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &actual_, 0);
        if (!device_) return false;
        SDL_PauseAudioDevice(device_, 0);
        return true;
    }
    ~Audio() {
        if (device_) SDL_CloseAudioDevice(device_);
    }

    void update(bool active, bool xo, const std::array<std::uint8_t, 16>& pattern,
                std::uint8_t pitch) {
        if (!device_) return;
        if (active == sent_active_ && xo == sent_xo_ &&
            (!xo || (pattern == sent_pattern_ && pitch == sent_pitch_))) return;
        sent_active_ = active;
        sent_xo_ = xo;
        sent_pattern_ = pattern;
        sent_pitch_ = pitch;
        SDL_LockAudioDevice(device_);
        if (active && !active_) phase_ = 0;
        active_ = active;
        xo_ = xo;
        pattern_ = pattern;
        rate_ = xo ? 4000.0 * std::exp2((static_cast<double>(pitch) - 64.0) / 48.0) : 440.0;
        SDL_UnlockAudioDevice(device_);
    }

private:
    static void callback(void* userdata, Uint8* bytes, int len) {
        auto& self = *static_cast<Audio*>(userdata);
        auto* out = reinterpret_cast<std::int16_t*>(bytes);
        const auto count = len / static_cast<int>(sizeof(*out));
        const double step = self.rate_ / self.actual_.freq;
        for (int i = 0; i < count; ++i) {
            if (!self.active_) { out[i] = 0; continue; }
            bool high;
            if (self.xo_) {
                const auto bit = static_cast<unsigned>(self.phase_) % 128u;
                high = (self.pattern_[bit / 8] & (0x80u >> (bit % 8))) != 0;
                self.phase_ += step;
                if (self.phase_ >= 128.0) self.phase_ = std::fmod(self.phase_, 128.0);
            } else {
                high = self.phase_ < 0.5;
                self.phase_ += step;
                if (self.phase_ >= 1.0) self.phase_ -= 1.0;
            }
            out[i] = high ? 3500 : -3500;
        }
    }

    SDL_AudioDeviceID device_ = 0;
    SDL_AudioSpec actual_{};
    bool active_ = false, xo_ = false;
    std::array<std::uint8_t, 16> pattern_{};
    double phase_ = 0, rate_ = 440;
    bool sent_active_ = false, sent_xo_ = false;
    std::array<std::uint8_t, 16> sent_pattern_{};
    std::uint8_t sent_pitch_ = 64;
};

enum class Action { Open, Pause, Reset, Profile, Palette, Debug, Fullscreen, Save, Load,
                    Step, Tick, Back, Breakpoint, Memory, Help, Close, Parent, Refresh };
struct Hit { SDL_Rect rect; Action action; };

struct Entry { fs::path path; bool directory = false; };

bool rom_extension(const fs::path& path) {
    const auto ext = lower(path_text(path.extension()));
    return ext == ".ch8" || ext == ".c8" || ext == ".rom" || ext == ".sc8" ||
           ext == ".xo8" || ext == ".xo" || ext == ".bin" || ext == ".schip";
}

std::string disassemble(std::uint16_t op) {
    const auto x = (op >> 8) & 15, y = (op >> 4) & 15, n = op & 15;
    const auto vx = "V" + hex(x, 1), vy = "V" + hex(y, 1);
    const auto nn = hex(op & 255, 2), nnn = hex(op & 4095, 3);
    if (op == 0x00E0) return "CLS";
    if (op == 0x00EE) return "RET";
    if (op == 0x00FD) return "EXIT";
    if (op == 0x00FE) return "LOW";
    if (op == 0x00FF) return "HIGH";
    if (op == 0x00FB) return "SCR";
    if (op == 0x00FC) return "SCL";
    if ((op & 0xFFF0u) == 0x00C0u) return "SCD " + hex(n, 1);
    if ((op & 0xFFF0u) == 0x00D0u) return "SCU " + hex(n, 1);
    switch (op >> 12) {
    case 0: return "SYS " + nnn;
    case 1: return "JP " + nnn;
    case 2: return "CALL " + nnn;
    case 3: return "SE " + vx + "," + nn;
    case 4: return "SNE " + vx + "," + nn;
    case 5: if (n == 0) return "SE " + vx + "," + vy; break;
    case 6: return "LD " + vx + "," + nn;
    case 7: return "ADD " + vx + "," + nn;
    case 8: {
        constexpr std::array<std::string_view, 16> names{
            "LD","OR","AND","XOR","ADD","SUB","SHR","SUBN","","","","","","","SHL",""
        };
        if (!names[n].empty()) return std::string(names[n]) + " " + vx + "," + vy;
        break;
    }
    case 9: if (n == 0) return "SNE " + vx + "," + vy; break;
    case 10: return "LD I," + nnn;
    case 11: return "JP+V " + nnn;
    case 12: return "RND " + vx + "," + nn;
    case 13: return "DRW " + vx + "," + vy + "," + hex(n, 1);
    case 14:
        if ((op & 255) == 0x9E) return "SKP " + vx;
        if ((op & 255) == 0xA1) return "SKNP " + vx;
        break;
    case 15:
        switch (op & 255) {
        case 0x07: return "LD " + vx + ",DT";
        case 0x0A: return "LD " + vx + ",K";
        case 0x15: return "LD DT," + vx;
        case 0x18: return "LD ST," + vx;
        case 0x1E: return "ADD I," + vx;
        case 0x29: return "FONT " + vx;
        case 0x30: return "HFONT " + vx;
        case 0x33: return "BCD " + vx;
        case 0x55: return "SAVE V0-" + vx;
        case 0x65: return "LOAD V0-" + vx;
        case 0x75: return "SAVE FLAGS";
        case 0x85: return "LOAD FLAGS";
        case 0x01: return "PLANE " + hex(x, 1);
        case 0x02: return "AUDIO";
        case 0x3A: return "PITCH " + vx;
        case 0x00: return "LD I,LONG";
        default: break;
        }
        break;
    default: break;
    }
    return "DW " + hex(op, 4);
}

class App {
public:
    explicit App(Options options) : options_(std::move(options)), hz_(options_.hz) {}
    ~App() {
        font_.reset();
        if (controller_) SDL_GameControllerClose(controller_);
        if (texture_) SDL_DestroyTexture(texture_);
        if (renderer_) SDL_DestroyRenderer(renderer_);
        if (window_) SDL_DestroyWindow(window_);
    }

    bool init() {
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        if (options_.smoke) SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
        const auto width = std::max(920, options_.scale * 64 + 48);
        const auto height = std::max(580, options_.scale * 32 + 148);
        Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
        if (options_.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        if (options_.smoke) flags |= SDL_WINDOW_HIDDEN;
        window_ = SDL_CreateWindow("CHIP-8", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                   width, height, flags);
        if (!window_) return fail_sdl();
        SDL_SetWindowMinimumSize(window_, 680, 500);
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED);
        if (!renderer_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
        if (!renderer_) return fail_sdl();
        font_ = std::make_unique<ui::Font>(renderer_);
        if (!audio_.open()) std::cerr << "Audio disabled: " << SDL_GetError() << '\n';
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) {
            for (int i = 0; i < SDL_NumJoysticks() && !controller_; ++i) open_controller(i);
        }
        SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
        chip_.set_profile(options_.profile);
        std::error_code ec;
        directory_ = fs::current_path(ec);
        if (ec) directory_ = ".";
        if (fs::is_directory(directory_ / "roms", ec)) directory_ /= "roms";
        if (!options_.rom.empty()) {
            if (!load_rom(options_.rom, options_.profile)) return false;
        } else open_browser();
        reset_clock();
        render();
        return true;
    }

    int run() {
        if (options_.smoke) return smoke();
        int iterations = 0;
        while (running_) {
            const auto loop_start = Clock::now();
            SDL_Event event{};
            for (int count = 0; count < 256 && SDL_PollEvent(&event); ++count) handle(event);
            if (!running_) break;
            advance();
            const auto now = Clock::now();
            if (!notice_.empty() && now >= notice_until_) {
                notice_.clear();
                dirty_ = true;
            }
            if (chip_.poll_draw_flag()) { texture_dirty_ = true; dirty_ = true; }
            if (dirty_) {
                render();
                dirty_ = false;
            }
            if (options_.frames > 0 && ++iterations >= options_.frames) break;
            const int interval = can_run() ? 8 : 24;
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - loop_start).count();
            if (elapsed < interval) SDL_Delay(static_cast<Uint32>(interval - elapsed));
        }
        return 0;
    }

private:
    Options options_;
    Chip8 chip_;
    fs::path rom_, directory_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    SDL_GameController* controller_ = nullptr;
    std::unique_ptr<ui::Font> font_;
    Audio audio_;
    std::array<bool, 16> keyboard_{}, gamepad_{};
    std::vector<std::uint32_t> pixels_;
    unsigned texture_width_ = 0, texture_height_ = 0;
    bool texture_dirty_ = true;
    int width_ = 920, height_ = 580;
    int logical_width_ = 0, logical_height_ = 0;
    bool verify_frame_ = false, frame_ok_ = false;
    const char* screenshot_ = nullptr;
    int mouse_x_ = -1, mouse_y_ = -1;
    int hz_;
    std::size_t palette_ = 0;
    bool running_ = true, paused_ = false, muted_ = false, dirty_ = true;
    bool browser_ = false, help_ = false, debugger_ = false, memory_view_ = false;
    bool breakpoint_edit_ = false;
    std::string breakpoint_input_;
    std::optional<std::uint32_t> breakpoint_;
    bool skip_breakpoint_ = false;
    std::string notice_, filter_;
    Clock::time_point notice_until_{}, last_{}, next_debug_paint_{};
    double cpu_credit_ = 0.0, timer_credit_ = 0.0, history_credit_ = 0.0;
    std::deque<Chip8> history_;
    static constexpr std::size_t HistoryLimit = 180;
    std::vector<Entry> entries_;
    std::vector<std::size_t> matches_;
    std::size_t selected_ = 0, scroll_ = 0;
    SDL_Rect list_rect_{};
    int list_rows_ = 1;
    std::vector<Hit> hits_;
    std::uint32_t memory_address_ = 0;

    bool fail_sdl() const { std::cerr << SDL_GetError() << '\n'; return false; }
    bool has_rom() const { return !rom_.empty(); }
    bool modal() const { return browser_ || help_ || breakpoint_edit_; }
    bool can_run() const { return has_rom() && !paused_ && !chip_.stopped() && !modal(); }

    void notify(std::string text) {
        notice_ = std::move(text);
        notice_until_ = Clock::now() + std::chrono::milliseconds(2500);
        dirty_ = true;
    }

    void reset_clock() {
        last_ = Clock::now();
        cpu_credit_ = timer_credit_ = history_credit_ = 0;
    }

    void clear_input() {
        keyboard_.fill(false);
        gamepad_.fill(false);
        chip_.clear_keys();
    }

    void set_input(unsigned key, bool state, bool controller) {
        auto& inputs = controller ? gamepad_ : keyboard_;
        inputs[key] = state;
        chip_.set_key(key, keyboard_[key] || gamepad_[key]);
    }

    void remember() {
        if (history_.size() == HistoryLimit) history_.pop_front();
        history_.push_back(chip_);
    }

    void load_failed(const fs::path& path) {
        notify("Could not load " + path_text(path.filename()));
        std::cerr << "Could not load ROM: " << path << '\n';
    }

    bool load_rom(const fs::path& path, Profile profile) {
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) { load_failed(path); return false; }
        Chip8 candidate = chip_;
        candidate.set_profile(profile);
        if (!candidate.load_rom(path)) { load_failed(path); return false; }
        chip_ = std::move(candidate);
        rom_ = path;
        history_.clear();
        breakpoint_.reset();
        skip_breakpoint_ = false;
        paused_ = false;
        clear_input();
        close_browser();
        texture_dirty_ = true;
        reset_clock();
        SDL_SetWindowTitle(window_, ("CHIP-8 - " + path_text(rom_.filename())).c_str());
        notify("Loaded " + path_text(rom_.filename()));
        return true;
    }

    fs::path state_path() const { auto path = rom_; path += ".state"; return path; }

    void save_state() {
        if (!has_rom()) return;
        std::string error;
        if (chip_.save_state(state_path(), &error)) notify("State saved");
        else { std::cerr << error << '\n'; notify("Save failed: " + error); }
    }

    void load_state() {
        if (!has_rom()) return;
        std::string error;
        if (chip_.load_state(state_path(), &error)) {
            clear_input();
            history_.clear();
            texture_dirty_ = true;
            reset_clock();
            notify("State loaded");
        } else { std::cerr << error << '\n'; notify("Load failed: " + error); }
    }

    void rewind() {
        if (history_.empty()) { notify("No rewind history"); return; }
        chip_ = std::move(history_.back());
        history_.pop_back();
        paused_ = true;
        clear_input();
        texture_dirty_ = true;
        reset_clock();
        notify("Rewound");
    }

    void step() {
        if (!has_rom() || chip_.stopped()) return;
        paused_ = true;
        remember();
        chip_.cycle();
        if (chip_.poll_draw_flag()) texture_dirty_ = true;
        reset_clock();
        dirty_ = true;
    }

    void timer_step() {
        if (!has_rom() || chip_.stopped()) return;
        paused_ = true;
        remember();
        chip_.tick_timers();
        reset_clock();
        dirty_ = true;
    }

    void toggle_pause() {
        if (!has_rom() || chip_.stopped()) return;
        paused_ = !paused_;
        if (!paused_) skip_breakpoint_ = breakpoint_ && chip_.debug_state().program_counter == *breakpoint_;
        reset_clock();
        dirty_ = true;
    }

    void set_hz(int hz) {
        hz_ = std::clamp(hz, 60, 20000);
        reset_clock();
        notify("CPU " + std::to_string(hz_) + " Hz");
    }

    void advance() {
        const auto now = Clock::now();
        const auto elapsed = std::min(0.10, std::chrono::duration<double>(now - last_).count());
        last_ = now;
        if (can_run()) {
            cpu_credit_ += elapsed;
            timer_credit_ += elapsed;
            history_credit_ += elapsed;
            constexpr double timer_period = 1.0 / 60.0;
            const double cpu_period = 1.0 / static_cast<double>(hz_);
            int cycles = 0;
            // Interleave timers and instructions by their emulated deadlines.
            while (can_run() && (cpu_credit_ >= cpu_period || timer_credit_ >= timer_period)) {
                const bool tick = timer_credit_ >= timer_period &&
                    (cpu_credit_ < cpu_period || timer_credit_ - timer_period > cpu_credit_ - cpu_period);
                if (tick) {
                    timer_credit_ -= timer_period;
                    chip_.tick_timers();
                } else {
                    cpu_credit_ -= cpu_period;
                    if (!skip_breakpoint_ && breakpoint_ && chip_.debug_state().program_counter == *breakpoint_) {
                        paused_ = true;
                        notify("Breakpoint " + hex(*breakpoint_, 4));
                        break;
                    }
                    skip_breakpoint_ = false;
                    chip_.cycle();
                    ++cycles;
                }
            }
            if (history_credit_ >= 1.0 / 15.0) {
                history_credit_ = std::fmod(history_credit_, 1.0 / 15.0);
                remember();
            }
            if (chip_.stopped()) {
                dirty_ = true;
                paused_ = true;
                if (!chip_.fault().empty()) notify(chip_.fault());
                else notify("ROM finished");
            }
            if (debugger_ && cycles && now >= next_debug_paint_) {
                dirty_ = true;
                next_debug_paint_ = now + std::chrono::milliseconds(50);
            }
        } else {
            cpu_credit_ = timer_credit_ = history_credit_ = 0;
        }
        audio_.update(can_run() && !muted_ && chip_.sound_active(),
                      chip_.profile() == Profile::XoChip, chip_.audio_pattern(), chip_.audio_pitch());
    }

    void refresh_browser() {
        entries_.clear();
        std::error_code ec;
        fs::directory_iterator it(directory_, fs::directory_options::skip_permission_denied, ec), end;
        if (ec) notify("Cannot read directory");
        std::size_t visited = 0;
        for (; !ec && it != end && entries_.size() < 4096 && visited < 16384; it.increment(ec), ++visited) {
            std::error_code status_error;
            const bool dir = it->is_directory(status_error);
            if (status_error) continue;
            if (dir || (it->is_regular_file(status_error) && rom_extension(it->path())))
                entries_.push_back({it->path(), dir});
        }
        if (it != end && !ec) notify("Directory listing limited");
        std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
            if (a.directory != b.directory) return a.directory > b.directory;
            return lower(path_text(a.path.filename())) < lower(path_text(b.path.filename()));
        });
        update_matches();
    }

    void update_matches() {
        matches_.clear();
        const auto needle = lower(filter_);
        for (std::size_t i = 0; i < entries_.size(); ++i)
            if (lower(path_text(entries_[i].path.filename())).find(needle) != std::string::npos)
                matches_.push_back(i);
        selected_ = scroll_ = 0;
        dirty_ = true;
    }

    void open_browser() {
        if (has_rom() && rom_.has_parent_path()) directory_ = rom_.parent_path();
        browser_ = true;
        help_ = false;
        filter_.clear();
        refresh_browser();
        clear_input();
        SDL_StartTextInput();
        dirty_ = true;
        reset_clock();
    }

    void close_browser() {
        if (!browser_) return;
        browser_ = false;
        SDL_StopTextInput();
        clear_input();
        reset_clock();
        dirty_ = true;
    }

    void browser_parent() {
        std::error_code ec;
        auto absolute = fs::absolute(directory_, ec);
        if (!ec && absolute.has_parent_path()) directory_ = absolute.parent_path();
        filter_.clear();
        refresh_browser();
    }

    void browser_select(int delta) {
        if (matches_.empty()) return;
        const auto index = static_cast<long long>(selected_) + delta;
        selected_ = static_cast<std::size_t>(std::clamp(index, 0LL,
                    static_cast<long long>(matches_.size() - 1)));
        if (selected_ < scroll_) scroll_ = selected_;
        if (selected_ >= scroll_ + static_cast<std::size_t>(list_rows_))
            scroll_ = selected_ - static_cast<std::size_t>(list_rows_) + 1;
        dirty_ = true;
    }

    void browser_activate() {
        if (selected_ >= matches_.size()) return;
        const Entry entry = entries_[matches_[selected_]];
        if (entry.directory) {
            directory_ = entry.path;
            filter_.clear();
            refresh_browser();
        } else load_rom(entry.path, chip_.profile());
    }

    void browser_key(SDL_Keycode key) {
        if (key == SDLK_ESCAPE) close_browser();
        else if (key == SDLK_UP) browser_select(-1);
        else if (key == SDLK_DOWN) browser_select(1);
        else if (key == SDLK_PAGEUP) browser_select(-list_rows_);
        else if (key == SDLK_PAGEDOWN) browser_select(list_rows_);
        else if (key == SDLK_HOME) browser_select(-4096);
        else if (key == SDLK_END) browser_select(4096);
        else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) browser_activate();
        else if (key == SDLK_BACKSPACE) {
            if (filter_.empty()) browser_parent();
            else {
                do { const auto byte = static_cast<unsigned char>(filter_.back()); filter_.pop_back();
                    if ((byte & 0xC0u) != 0x80u) break;
                } while (!filter_.empty());
                update_matches();
            }
        } else if (key == SDLK_F5) refresh_browser();
    }

    void enter_breakpoint() {
        if (!has_rom()) return;
        breakpoint_edit_ = true;
        breakpoint_input_.clear();
        paused_ = true;
        clear_input();
        SDL_StartTextInput();
        dirty_ = true;
    }

    void finish_breakpoint(bool accept) {
        if (accept) {
            if (breakpoint_input_.empty()) breakpoint_.reset();
            else {
                std::uint32_t value = 0;
                const auto* end = breakpoint_input_.data() + breakpoint_input_.size();
                const auto result = std::from_chars(breakpoint_input_.data(), end, value, 16);
                if (result.ec != std::errc{} || result.ptr != end || value >= chip_.debug_state().memory.size()) {
                    notify("Invalid address");
                    return;
                }
                breakpoint_ = value;
            }
        }
        breakpoint_edit_ = false;
        SDL_StopTextInput();
        dirty_ = true;
    }

    void open_controller(int index) {
        if (!controller_ && SDL_IsGameController(index)) {
            controller_ = SDL_GameControllerOpen(index);
            if (controller_) notify("Controller connected");
        }
    }

    std::optional<unsigned> controller_key(Uint8 button) {
        switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return 2;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return 8;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return 4;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return 6;
        case SDL_CONTROLLER_BUTTON_A: return 5;
        case SDL_CONTROLLER_BUTTON_B: return 0;
        case SDL_CONTROLLER_BUTTON_X: return 0xA;
        case SDL_CONTROLLER_BUTTON_Y: return 0xB;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return 1;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return 3;
        default: return std::nullopt;
        }
    }

    void act(Action action) {
        switch (action) {
        case Action::Open: open_browser(); break;
        case Action::Pause: toggle_pause(); break;
        case Action::Reset: if (has_rom()) load_rom(rom_, chip_.profile()); break;
        case Action::Profile: {
            const auto next = Profiles[(profile_index(chip_.profile()) + 1) % Profiles.size()];
            if (has_rom()) {
                const auto old_path = rom_;
                if (!load_rom(old_path, next)) break;
            } else chip_.set_profile(next);
            notify("Profile " + std::string(ProfileNames[profile_index(chip_.profile())]));
            break;
        }
        case Action::Palette: palette_ = (palette_ + 1) % Palettes.size(); texture_dirty_ = true; notify(std::string(Palettes[palette_].name)); break;
        case Action::Debug: debugger_ = !debugger_; dirty_ = true; break;
        case Action::Fullscreen: {
            const auto flag = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) ? 0u : static_cast<Uint32>(SDL_WINDOW_FULLSCREEN_DESKTOP);
            if (SDL_SetWindowFullscreen(window_, flag) != 0) notify(SDL_GetError());
            dirty_ = true;
            break;
        }
        case Action::Save: save_state(); break;
        case Action::Load: load_state(); break;
        case Action::Step: step(); break;
        case Action::Tick: timer_step(); break;
        case Action::Back: rewind(); break;
        case Action::Breakpoint: enter_breakpoint(); break;
        case Action::Memory: memory_view_ = !memory_view_; memory_address_ = chip_.debug_state().index_register & ~7u; dirty_ = true; break;
        case Action::Help: help_ = !help_; clear_input(); reset_clock(); dirty_ = true; break;
        case Action::Close:
            if (browser_) close_browser();
            else if (breakpoint_edit_) finish_breakpoint(false);
            else { help_ = false; reset_clock(); dirty_ = true; }
            break;
        case Action::Parent: browser_parent(); break;
        case Action::Refresh: refresh_browser(); break;
        }
    }

    void key(const SDL_KeyboardEvent& event) {
        const auto code = event.keysym.sym;
        const bool down = event.type == SDL_KEYDOWN;
        if (!down) {
            const auto it = std::find(KeyMap.begin(), KeyMap.end(), code);
            if (it != KeyMap.end()) set_input(static_cast<unsigned>(it - KeyMap.begin()), false, false);
            return;
        }
        if (browser_) { browser_key(code); return; }
        if (breakpoint_edit_) {
            if (code == SDLK_ESCAPE) finish_breakpoint(false);
            else if (code == SDLK_RETURN) finish_breakpoint(true);
            else if (code == SDLK_BACKSPACE && !breakpoint_input_.empty()) {
                breakpoint_input_.pop_back(); dirty_ = true;
            }
            return;
        }
        if (help_) {
            if (code == SDLK_ESCAPE || code == SDLK_F10) act(Action::Close);
            return;
        }
        if (!event.repeat) {
            if ((event.keysym.mod & KMOD_CTRL) && code == SDLK_o) { act(Action::Open); return; }
            if (code == SDLK_ESCAPE) { running_ = false; return; }
            if (code == SDLK_SPACE) { act(Action::Pause); return; }
            if (code == SDLK_BACKSPACE) { act(Action::Reset); return; }
            if (code == SDLK_n && paused_) { act(Action::Step); return; }
            if (code == SDLK_t && paused_) { act(Action::Tick); return; }
            if (code == SDLK_m) { muted_ = !muted_; notify(muted_ ? "Muted" : "Sound on"); return; }
            if (code == SDLK_PAGEUP) { set_hz(hz_ + 50); return; }
            if (code == SDLK_PAGEDOWN) { set_hz(hz_ - 50); return; }
            if (code >= SDLK_F1 && code <= SDLK_F4) {
                palette_ = static_cast<std::size_t>(code - SDLK_F1);
                texture_dirty_ = true;
                notify(std::string(Palettes[palette_].name)); return;
            }
            if (code == SDLK_F5) { act(Action::Save); return; }
            if (code == SDLK_F6) { act(Action::Profile); return; }
            if (code == SDLK_F7) { act(Action::Back); return; }
            if (code == SDLK_F8) { act(Action::Load); return; }
            if (code == SDLK_F9) { act(Action::Debug); return; }
            if (code == SDLK_F10) { act(Action::Help); return; }
            if (code == SDLK_F11) { act(Action::Fullscreen); return; }
            if (code == SDLK_F12 && debugger_) { act(Action::Breakpoint); return; }
            if (debugger_ && memory_view_ && (code == SDLK_UP || code == SDLK_DOWN)) {
                const auto size = static_cast<std::uint32_t>(chip_.debug_state().memory.size());
                if (code == SDLK_UP) memory_address_ = memory_address_ >= 8 ? memory_address_ - 8 : 0;
                else memory_address_ = std::min(memory_address_ + 8, size >= 8 ? size - 8 : 0u);
                dirty_ = true;
                return;
            }
        }
        if (event.repeat) return;
        const auto it = std::find(KeyMap.begin(), KeyMap.end(), code);
        if (it != KeyMap.end()) set_input(static_cast<unsigned>(it - KeyMap.begin()), true, false);
    }

    void handle(const SDL_Event& event) {
        switch (event.type) {
        case SDL_QUIT: running_ = false; break;
        case SDL_DROPFILE:
            if (event.drop.file) {
                try {
                    const auto path = utf8_path(event.drop.file);
                    load_rom(path, chip_.profile());
                } catch (const fs::filesystem_error&) { notify("Invalid ROM path"); }
                SDL_free(event.drop.file);
            }
            break;
        case SDL_WINDOWEVENT:
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                clear_input();
                if (can_run()) { paused_ = true; reset_clock(); }
            }
            if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                event.window.event == SDL_WINDOWEVENT_EXPOSED ||
                event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) dirty_ = true;
            break;
        case SDL_KEYDOWN: case SDL_KEYUP: key(event.key); break;
        case SDL_TEXTINPUT:
            if (browser_ && filter_.size() < 256) { filter_ += event.text.text; update_matches(); }
            else if (breakpoint_edit_) {
                for (unsigned char c : std::string_view(event.text.text))
                    if (std::isxdigit(c) && breakpoint_input_.size() < 4) breakpoint_input_ += static_cast<char>(c);
                dirty_ = true;
            }
            break;
        case SDL_MOUSEMOTION:
            mouse_x_ = event.motion.x; mouse_y_ = event.motion.y; dirty_ = true; break;
        case SDL_MOUSEBUTTONDOWN:
            if (event.button.button == SDL_BUTTON_LEFT) {
                const int x = event.button.x, y = event.button.y;
                bool handled = false;
                for (const auto& hit : hits_) if (ui::contains(hit.rect, x, y)) {
                    const auto action = hit.action;
                    act(action); handled = true; break;
                }
                if (!handled && browser_ && ui::contains(list_rect_, x, y)) {
                    const auto row = scroll_ + static_cast<std::size_t>((y - list_rect_.y) / 32);
                    if (row < matches_.size()) {
                        selected_ = row; dirty_ = true;
                        if (event.button.clicks >= 2) browser_activate();
                    }
                }
            }
            break;
        case SDL_MOUSEWHEEL:
            if (browser_) browser_select(-event.wheel.y * 3);
            else if (debugger_ && memory_view_) {
                const auto size = static_cast<long long>(chip_.debug_state().memory.size());
                memory_address_ = static_cast<std::uint32_t>(std::clamp(
                    static_cast<long long>(memory_address_) - event.wheel.y * 8LL,
                    0LL, std::max(0LL, size - 8)));
                dirty_ = true;
            }
            break;
        case SDL_CONTROLLERDEVICEADDED: open_controller(event.cdevice.which); break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (controller_ && event.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller_))) {
                SDL_GameControllerClose(controller_); controller_ = nullptr;
                for (unsigned k = 0; k < gamepad_.size(); ++k) set_input(k, false, true);
                notify("Controller disconnected");
            }
            break;
        case SDL_CONTROLLERBUTTONDOWN: case SDL_CONTROLLERBUTTONUP:
            if (controller_ && event.cbutton.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller_))) {
                const bool down = event.type == SDL_CONTROLLERBUTTONDOWN;
                if (!modal() && event.cbutton.button == SDL_CONTROLLER_BUTTON_START && down) toggle_pause();
                else if (const auto k = controller_key(event.cbutton.button); k && (!modal() || !down)) set_input(*k, down, true);
            }
            break;
        case SDL_RENDER_DEVICE_RESET:
        case SDL_RENDER_TARGETS_RESET:
            if (texture_) SDL_DestroyTexture(texture_);
            texture_ = nullptr;
            texture_dirty_ = true;
            font_ = std::make_unique<ui::Font>(renderer_);
            dirty_ = true;
            break;
        default: break;
        }
    }

    void button(SDL_Rect rect, std::string_view label, Action action, bool selected = false) {
        const bool hover = ui::contains(rect, mouse_x_, mouse_y_);
        ui::fill(renderer_, rect, hover || selected ? ui::surface : ui::panel);
        ui::outline(renderer_, rect, selected ? ui::accent : ui::border);
        const int scale = (static_cast<int>(label.size()) * 12 <= rect.w - 12) ? 2 : 1;
        font_->draw(rect.x + 6, rect.y + (rect.h - 7 * scale) / 2, label,
                    selected ? ui::accent : ui::text, scale, rect.w - 12);
        hits_.push_back({rect, action});
    }

    void update_texture() {
        const auto w = chip_.display_width(), h = chip_.display_height();
        if (!texture_ || w != texture_width_ || h != texture_height_) {
            if (texture_) SDL_DestroyTexture(texture_);
            texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING,
                                         static_cast<int>(w), static_cast<int>(h));
            texture_width_ = w; texture_height_ = h;
            pixels_.resize(static_cast<std::size_t>(w) * h);
            texture_dirty_ = true;
        }
        if (!texture_ || !texture_dirty_) return;
        const auto frame = chip_.framebuffer();
        const auto& colors = Palettes[palette_].colors;
        const auto count = std::min(frame.size(), pixels_.size());
        for (std::size_t i = 0; i < count; ++i) pixels_[i] = colors[frame[i] & 3u];
        std::fill(pixels_.begin() + static_cast<std::ptrdiff_t>(count), pixels_.end(), colors[0]);
        SDL_UpdateTexture(texture_, nullptr, pixels_.data(), static_cast<int>(w * sizeof(pixels_[0])));
        texture_dirty_ = false;
    }

    void render_game(SDL_Rect area) {
        ui::fill(renderer_, area, ui::color(0x121418));
        ui::outline(renderer_, area, ui::border);
        if (!has_rom()) {
            font_->draw(area.x + 20, area.y + area.h / 2 - 40, "CHIP-8", ui::text, 4, area.w - 40);
            font_->draw(area.x + 20, area.y + area.h / 2, "Open or drop a ROM to begin", ui::muted, 2, area.w - 40);
            return;
        }
        update_texture();
        const double fit = std::min(static_cast<double>(area.w - 16) / texture_width_,
                                    static_cast<double>(area.h - 16) / texture_height_);
        const double scale = fit >= 1 ? std::floor(fit) : fit;
        const int w = std::max(1, static_cast<int>(texture_width_ * scale));
        const int h = std::max(1, static_cast<int>(texture_height_ * scale));
        const SDL_Rect dest{area.x + (area.w - w) / 2, area.y + (area.h - h) / 2, w, h};
        if (texture_) SDL_RenderCopy(renderer_, texture_, nullptr, &dest);
    }

    void render_debug(SDL_Rect area) {
        ui::fill(renderer_, area, ui::panel);
        ui::outline(renderer_, area, ui::border);
        const int x = area.x + 12, maxw = area.w - 24;
        const auto state = chip_.debug_state();
        font_->draw(x, area.y + 12, "Debugger", ui::accent, 2, maxw);
        font_->draw(x, area.y + 36, "PC " + hex(state.program_counter, 4) + " I " + hex(state.index_register, 4), ui::text, 2, maxw);
        font_->draw(x, area.y + 57, "DT " + hex(state.delay_timer, 2) + " ST " + hex(state.sound_timer, 2) + " SP " + hex(state.stack_pointer, 2), ui::muted, 2, maxw);
        const int colw = maxw / 4;
        for (unsigned v = 0; v < 16; ++v)
            font_->draw(x + static_cast<int>(v % 4) * colw, area.y + 81 + static_cast<int>(v / 4) * 17,
                        hex(v, 1) + ":" + hex(state.registers[v], 2), ui::text, 2, colw - 2);
        const int bw = (maxw - 16) / 3;
        button({x, area.y + 155, bw, 29}, "Step", Action::Step);
        button({x + bw + 8, area.y + 155, bw, 29}, "Tick", Action::Tick);
        button({x + 2 * (bw + 8), area.y + 155, maxw - 2 * (bw + 8), 29}, "Back", Action::Back);
        button({x, area.y + 192, maxw, 29}, breakpoint_ ? "BP " + hex(*breakpoint_, 4) : "Breakpoint", Action::Breakpoint, breakpoint_.has_value());
        button({x, area.y + 229, maxw, 29}, memory_view_ ? "Show code" : "Show memory", Action::Memory, memory_view_);
        const int row_height = memory_view_ ? 16 : 20;
        int y = area.y + 272;
        const auto limit = area.y + area.h - 12;
        if (memory_view_) {
            font_->draw(x, y, "HEX MEMORY  UP/DOWN", ui::muted, 1, maxw);
            y += 19;
            for (std::uint32_t address = memory_address_; address < state.memory.size() && y + row_height < limit; address += 8) {
                std::string row = hex(address, 4) + " ";
                for (unsigned i = 0; i < 8 && address + i < state.memory.size(); ++i) row += hex(state.memory[address + i], 2) + " ";
                font_->draw(x, y, row, ui::text, 1, maxw);
                y += row_height;
            }
        } else {
            font_->draw(x, y, "NEXT INSTRUCTIONS", ui::muted, 1, maxw);
            y += 19;
            for (std::uint32_t address = state.program_counter; address + 1 < state.memory.size() && y + row_height < limit; address += 2) {
                const auto op = static_cast<std::uint16_t>(state.memory[address] << 8 | state.memory[address + 1]);
                const auto row = hex(address, 4) + " " + hex(op, 4) + " " + disassemble(op);
                const bool current = address == state.program_counter;
                if (current) ui::fill(renderer_, {x - 4, y - 3, maxw + 8, row_height}, ui::surface);
                font_->draw(x, y, row, current ? ui::accent : ui::text, 2, maxw);
                y += row_height;
                if (op == 0xF000 && chip_.profile() == Profile::XoChip) address += 2;
            }
        }
    }

    void render_browser() {
        ui::fill(renderer_, {0, 0, width_, height_}, ui::background);
        hits_.clear();
        const int margin = 22;
        font_->draw(margin, 20, "Open ROM", ui::text, 3, width_ - 160);
        button({width_ - 100, 13, 78, 34}, "Close", Action::Close);
        button({margin, 61, 56, 32}, "Up", Action::Parent);
        button({width_ - 130, 61, 108, 32}, "Refresh", Action::Refresh);
        ui::fill(renderer_, {margin + 64, 61, width_ - margin * 2 - 180, 32}, ui::panel);
        font_->draw(margin + 74, 70, path_text(directory_), ui::muted, 2, width_ - 248);
        ui::fill(renderer_, {margin, 101, width_ - 2 * margin, 34}, ui::panel);
        font_->draw(margin + 10, 111, filter_.empty() ? "Type to filter..." : filter_,
                    filter_.empty() ? ui::muted : ui::text, 2, width_ - 2 * margin - 20);
        list_rows_ = std::max(1, (height_ - 200) / 32);
        list_rect_ = {margin, 145, width_ - 2 * margin, list_rows_ * 32};
        if (selected_ >= scroll_ + static_cast<std::size_t>(list_rows_))
            scroll_ = selected_ - static_cast<std::size_t>(list_rows_) + 1;
        ui::fill(renderer_, list_rect_, ui::panel);
        for (int i = 0; i < list_rows_; ++i) {
            const auto index = scroll_ + static_cast<std::size_t>(i);
            if (index >= matches_.size()) break;
            const auto& item = entries_[matches_[index]];
            SDL_Rect row{list_rect_.x, list_rect_.y + i * 32, list_rect_.w, 32};
            if (index == selected_) { ui::fill(renderer_, row, ui::surface); ui::outline(renderer_, row, ui::accent); }
            font_->draw(row.x + 10, row.y + 9, item.directory ? "[DIR]" : " ROM ", item.directory ? ui::accent : ui::muted, 2);
            font_->draw(row.x + 92, row.y + 9, path_text(item.path.filename()), ui::text, 2, row.w - 102);
        }
        if (matches_.empty()) font_->draw(list_rect_.x + 14, list_rect_.y + 15, "No ROMs or folders found", ui::muted, 2, list_rect_.w - 28);
        font_->draw(margin, height_ - 32, "Enter / double click: open   Backspace: up   Esc: close", ui::muted, 1, width_ - 2 * margin);
    }

    void render_help() {
        ui::fill(renderer_, {0, 0, width_, height_}, ui::background);
        hits_.clear();
        font_->draw(24, 22, "Controls", ui::text, 3);
        button({width_ - 100, 13, 78, 34}, "Close", Action::Close);
        constexpr std::array<std::string_view, 11> lines{
            "CTRL+O OPEN ROM     SPACE PAUSE",
            "BACKSPACE RESET    N STEP / T TICK",
            "F1-F4 PALETTES     F5 SAVE STATE",
            "F6 PROFILE         F7 REWIND",
            "F8 LOAD STATE      F9 DEBUGGER",
            "F10 HELP           F11 FULLSCREEN",
            "F12 BREAKPOINT     M MUTE",
            "PGUP/PGDN CPU SPEED   ESC EXIT",
            "KEYPAD: 1 2 3 4 / Q W E R / A S D F / Z X C V",
            "PAD D-PAD: 2 8 4 6  A/B/X/Y: 5 0 A B",
            "PAD LB/RB: 1 3   START: PAUSE"
        };
        int y = 77;
        for (const auto line : lines) {
            font_->draw(24, y, line, ui::text, 2, width_ - 48);
            y += 27;
        }
    }

    void render() {
        SDL_GetWindowSize(window_, &width_, &height_);
        if (logical_width_ != width_ || logical_height_ != height_) {
            SDL_RenderSetLogicalSize(renderer_, width_, height_);
            logical_width_ = width_; logical_height_ = height_;
        }
        ui::fill(renderer_, {0, 0, width_, height_}, ui::background);
        hits_.clear();
        if (browser_) render_browser();
        else if (help_) render_help();
        else {
            font_->draw(16, 16, "CHIP-8", ui::text, 3);
            font_->draw(152, 21, has_rom() ? path_text(rom_.filename()) : "No ROM", ui::muted, 2, width_ - 166);
            int x = 16;
            auto toolbar = [&](int w, std::string_view title, Action action, bool active = false) {
                button({x, 49, w, 34}, title, action, active); x += w + 7;
            };
            toolbar(72, "Open", Action::Open);
            toolbar(90, paused_ ? "Resume" : "Pause", Action::Pause, paused_);
            toolbar(79, "Reset", Action::Reset);
            toolbar(124, ProfileNames[profile_index(chip_.profile())], Action::Profile);
            toolbar(96, "Palette", Action::Palette);
            toolbar(79, "Debug", Action::Debug, debugger_);
            toolbar(66, "Help", Action::Help);
            const int debug_width = debugger_ ? std::clamp(width_ / 3, 270, 400) : 0;
            const SDL_Rect area{16, 95, width_ - 32 - (debugger_ ? debug_width + 12 : 0), height_ - 155};
            render_game(area);
            if (debugger_) render_debug({area.x + area.w + 12, area.y, debug_width, area.h});
            const int controls_y = height_ - 52;
            button({16, controls_y, 72, 28}, "Save", Action::Save);
            button({95, controls_y, 72, 28}, "Load", Action::Load);
            button({174, controls_y, 150, 28}, "Full screen", Action::Fullscreen);
            const std::string status = !has_rom() ? "READY" : chip_.stopped() ? "HALTED" : paused_ ? "PAUSED" : "RUNNING";
            const std::string status_text = status + " / " + std::to_string(hz_) + " HZ / " +
                         std::to_string(chip_.display_width()) + "X" + std::to_string(chip_.display_height()) +
                         (muted_ ? " / MUTED" : "");
            font_->draw(340, controls_y + 9, notice_.empty() ? status_text : notice_,
                         notice_.empty() ? (paused_ ? ui::muted : ui::green) : ui::accent,
                         1, width_ - 356);
            font_->draw(16, height_ - 14, "CTRL+O ROM  F5/F8 SAVE/LOAD  F7 REWIND  F9 DEBUG  F11 FULLSCREEN", ui::muted, 1, width_ - 32);
            if (breakpoint_edit_) {
                hits_.clear();
                SDL_Rect box{width_ / 2 - 160, height_ / 2 - 64, 320, 128};
                ui::fill(renderer_, box, ui::panel); ui::outline(renderer_, box, ui::accent);
                font_->draw(box.x + 16, box.y + 16, "Breakpoint address", ui::text, 2);
                font_->draw(box.x + 16, box.y + 48, breakpoint_input_.empty() ? "----" : breakpoint_input_, ui::accent, 3);
                font_->draw(box.x + 16, box.y + 90, "Enter to set / empty to clear / Esc", ui::muted, 1);
            }
        }
        if (!notice_.empty() && modal()) {
            const int maxw = std::max(100, std::min(width_ - 32, 580));
            const SDL_Rect bubble{width_ - maxw - 16, height_ - 92, maxw, 31};
            ui::fill(renderer_, bubble, ui::surface);
            ui::outline(renderer_, bubble, ui::border);
            font_->draw(bubble.x + 9, bubble.y + 9, notice_, ui::text, 2, bubble.w - 18);
        }
        if (verify_frame_) {
            frame_ok_ = read_frame();
            verify_frame_ = false;
        }
        SDL_RenderPresent(renderer_);
    }

    bool read_frame() {
        int w = 0, h = 0;
        if (SDL_GetRendererOutputSize(renderer_, &w, &h) != 0 || w <= 0 || h <= 0) return false;
        auto* surface = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA8888);
        if (!surface) return false;
        bool good = SDL_RenderReadPixels(renderer_, nullptr, surface->format->format,
                                        surface->pixels, surface->pitch) == 0;
        if (good) {
            const auto first = *static_cast<const std::uint32_t*>(surface->pixels);
            bool different = false;
            for (int y = 0; y < h && !different; ++y) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(
                    static_cast<const std::uint8_t*>(surface->pixels) + y * surface->pitch);
                for (int x = 0; x < w; ++x) if (row[x] != first) { different = true; break; }
            }
            good = different;
            if (good && screenshot_) good = SDL_SaveBMP(surface, screenshot_) == 0;
        }
        SDL_FreeSurface(surface);
        return good;
    }

    int smoke() {
        if (has_rom()) {
            for (int i = 0; i < 40; ++i) {
                chip_.cycle();
                if (i % 10 == 0) chip_.tick_timers();
            }
            texture_dirty_ = true;
            debugger_ = true;
            verify_frame_ = true;
            screenshot_ = std::getenv("CHIP8_SMOKE_SCREENSHOT");
            render();
            screenshot_ = nullptr;
            if (!frame_ok_ || !texture_ || texture_width_ != chip_.display_width() ||
                texture_height_ != chip_.display_height() || texture_dirty_) return 3;
            if (!chip_.stopped()) {
                const auto before = chip_.debug_state();
                step();
                if (history_.empty()) return 3;
                rewind();
                const auto after = chip_.debug_state();
                if (after.program_counter != before.program_counter || after.registers != before.registers ||
                    after.delay_timer != before.delay_timer || after.sound_timer != before.sound_timer) return 3;
            }
        }
        open_browser();
        verify_frame_ = true;
        render();
        if (!browser_ || !frame_ok_ || list_rect_.h <= 0) return 3;
        close_browser();
        verify_frame_ = true;
        render();
        if (browser_ || !frame_ok_) return 3;
        std::cout << "SDL frontend smoke OK\n";
        return 0;
    }
};
} // namespace

int main(int argc, char** argv) {
    Options options;
    std::string error;
    if (!parse_options(argc, argv, options, error)) {
        std::cerr << error << '\n';
        return 2;
    }
    if (options.help) { usage(argv[0]); return 0; }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        std::cerr << "SDL: " << SDL_GetError() << '\n';
        return 1;
    }
    int status = 1;
    {
        App app(std::move(options));
        if (app.init()) status = app.run();
    }
    SDL_Quit();
    return status;
}
