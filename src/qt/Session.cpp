#include "Session.hpp"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <utility>

namespace {
std::filesystem::path nativePath(const QString& value) {
#ifdef _WIN32
    return std::filesystem::path(value.toStdWString());
#else
    const auto bytes = QFile::encodeName(value);
    return std::filesystem::path(std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())));
#endif
}

std::filesystem::path statePath(const QString& rom) {
    auto path = nativePath(rom);
    path += ".state";
    return path;
}

bool validProfile(Chip8Profile profile) {
    switch (profile) {
    case Chip8Profile::Original:
    case Chip8Profile::Modern:
    case Chip8Profile::SuperChip:
    case Chip8Profile::XoChip: return true;
    }
    return false;
}

constexpr std::array<std::pair<SDL_GameControllerButton, unsigned>, 10> ControllerMap{{
    {SDL_CONTROLLER_BUTTON_DPAD_UP, 2}, {SDL_CONTROLLER_BUTTON_DPAD_DOWN, 8},
    {SDL_CONTROLLER_BUTTON_DPAD_LEFT, 4}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 6},
    {SDL_CONTROLLER_BUTTON_A, 5}, {SDL_CONTROLLER_BUTTON_B, 0},
    {SDL_CONTROLLER_BUTTON_X, 0xA}, {SDL_CONTROLLER_BUTTON_Y, 0xB},
    {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 1}, {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 3}
}};
}

struct Session::Devices {
    explicit Devices(bool enabled) {
        if (!enabled) return;
        SDL_SetMainReady();
        audioInitialized = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
        if (audioInitialized) {
            SDL_AudioSpec desired{};
            desired.freq = 44100;
            desired.format = AUDIO_S16SYS;
            desired.channels = 1;
            desired.samples = 512;
            desired.callback = audioCallback;
            desired.userdata = this;
            audio = SDL_OpenAudioDevice(nullptr, 0, &desired, &actual, 0);
            if (audio) SDL_PauseAudioDevice(audio, 0);
        }
        controllerInitialized = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0;
        if (controllerInitialized) {
            SDL_GameControllerEventState(SDL_IGNORE);
            SDL_JoystickEventState(SDL_IGNORE);
        }
    }

    ~Devices() {
        if (controller) SDL_GameControllerClose(controller);
        if (audio) SDL_CloseAudioDevice(audio);
        if (controllerInitialized) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
        if (audioInitialized) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    void updateSound(bool nextActive, bool nextXo, const std::array<std::uint8_t, 16>& nextPattern,
                     std::uint8_t pitch) {
        if (!audio) return;
        if (nextActive == sentActive && nextXo == sentXo &&
            (!nextXo || (nextPattern == sentPattern && pitch == sentPitch))) return;
        sentActive = nextActive;
        sentXo = nextXo;
        sentPattern = nextPattern;
        sentPitch = pitch;
        SDL_LockAudioDevice(audio);
        if ((nextActive && !active) || nextXo != xo) phase = 0;
        active = nextActive;
        xo = nextXo;
        pattern = nextPattern;
        rate = xo ? 4000.0 * std::exp2((static_cast<double>(pitch) - 64.0) / 48.0) : 440.0;
        SDL_UnlockAudioDevice(audio);
    }

    static void audioCallback(void* userdata, Uint8* bytes, int len) {
        auto& d = *static_cast<Devices*>(userdata);
        if (!d.active || d.actual.freq <= 0) {
            std::memset(bytes, 0, static_cast<std::size_t>(len));
            return;
        }
        auto* output = reinterpret_cast<std::int16_t*>(bytes);
        const int count = len / static_cast<int>(sizeof(*output));
        const double delta = d.rate / d.actual.freq;
        for (int i = 0; i < count; ++i) {
            bool high;
            if (d.xo) {
                const unsigned bit = static_cast<unsigned>(d.phase) % 128u;
                high = (d.pattern[bit / 8] & (0x80u >> (bit % 8))) != 0;
                d.phase += delta;
                if (d.phase >= 128.0) d.phase = std::fmod(d.phase, 128.0);
            } else {
                high = d.phase < 0.5;
                d.phase += delta;
                if (d.phase >= 1.0) d.phase -= 1.0;
            }
            output[i] = high ? 3500 : -3500;
        }
        if (len % static_cast<int>(sizeof(*output))) bytes[len - 1] = 0;
    }

    bool audioInitialized = false, controllerInitialized = false;
    SDL_AudioDeviceID audio = 0;
    SDL_AudioSpec actual{};
    SDL_GameController* controller = nullptr;
    bool active = false, xo = false, sentActive = false, sentXo = false;
    double phase = 0, rate = 440;
    std::array<std::uint8_t, 16> pattern{}, sentPattern{};
    std::uint8_t sentPitch = 64;
};

Session::Session(QObject* parent, bool autoStart, bool openDevices)
    : QObject(parent), devices_(std::make_unique<Devices>(openDevices)) {
    controllerBlocked_.fill(true);
    timer_.setTimerType(Qt::PreciseTimer);
    timer_.setInterval(50);
    connect(&timer_, &QTimer::timeout, this, &Session::pulse);
    resetClock();
    if (autoStart) timer_.start();
}

Session::~Session() {
    timer_.stop();
    devices_.reset();
}

bool Session::audioAvailable() const { return devices_ && devices_->audio != 0; }

QString Session::controllerName() const {
    if (!devices_ || !devices_->controller) return {};
    const char* name = SDL_GameControllerName(devices_->controller);
    return name ? QString::fromUtf8(name) : QStringLiteral("Game controller");
}

bool Session::keyPressed(unsigned key) const {
    return key < keyboard_.size() && (keyboard_[key] || gamepad_[key]);
}

bool Session::loadRom(const QString& path, Chip8Profile profile) {
    if (path.isEmpty() || path.contains(QChar(u'\0')) || !validProfile(profile)) {
        notify(tr("Invalid ROM path or profile."));
        return false;
    }
    try {
        auto candidate = chip_;
        candidate.set_profile(profile);
        const auto absolute = QFileInfo(path).absoluteFilePath();
        if (!candidate.load_rom(nativePath(absolute))) {
            notify(tr("Could not load ROM: %1").arg(QFileInfo(path).fileName()));
            return false;
        }
        chip_ = std::move(candidate);
        rom_ = absolute;
    } catch (const std::exception&) {
        notify(tr("Could not read the selected ROM."));
        return false;
    }
    history_.clear();
    breakpoint_.reset();
    stoppedAtBreakpoint_.reset();
    skipBreakpoint_ = false;
    paused_ = false;
    clearInput();
    resetClock();
    updateAudio();
    updateInterval();
    emit romChanged(rom_);
    publish(true);
    notify(tr("Loaded %1").arg(QFileInfo(rom_).fileName()));
    return true;
}

bool Session::reset() {
    return hasRom() && loadRom(rom_, profile());
}

bool Session::setProfile(Chip8Profile profile) {
    if (!validProfile(profile)) return false;
    if (profile == chip_.profile()) return true;
    if (hasRom()) return loadRom(rom_, profile);
    chip_.set_profile(profile);
    history_.clear();
    breakpoint_.reset();
    stoppedAtBreakpoint_.reset();
    skipBreakpoint_ = false;
    clearInput();
    resetClock();
    updateAudio();
    publish(true);
    return true;
}

bool Session::saveState() {
    if (!hasRom()) return false;
    std::string error;
    bool saved = false;
    try { saved = chip_.save_state(statePath(rom_), &error); }
    catch (const std::exception&) { error = "Could not write the state file."; }
    if (saved) notify(tr("State saved"));
    else notify(tr("Save failed: %1").arg(QString::fromStdString(error)));
    return saved;
}

bool Session::loadState() {
    if (!hasRom()) return false;
    std::string error;
    bool loaded = false;
    try {
        auto candidate = chip_;
        loaded = candidate.load_state(statePath(rom_), &error);
        if (loaded) chip_ = std::move(candidate);
    } catch (const std::exception&) { error = "Could not read the state file."; }
    if (!loaded) {
        notify(tr("Load failed: %1").arg(QString::fromStdString(error)));
        return false;
    }
    history_.clear();
    if (breakpoint_ && *breakpoint_ >= chip_.debug_state().memory.size()) breakpoint_.reset();
    stoppedAtBreakpoint_.reset();
    skipBreakpoint_ = false;
    if (chip_.stopped()) paused_ = true;
    clearInput();
    resetClock();
    updateAudio();
    updateInterval();
    publish(true);
    notify(tr("State loaded"));
    return true;
}

void Session::setPaused(bool value) {
    if (!hasRom() || chip_.stopped() || paused_ == value) return;
    paused_ = value;
    skipBreakpoint_ = !value && stoppedAtBreakpoint_ && breakpoint_ &&
        *stoppedAtBreakpoint_ == *breakpoint_ &&
        chip_.debug_state().program_counter == *breakpoint_;
    if (!value) stoppedAtBreakpoint_.reset();
    resetClock();
    updateAudio();
    updateInterval();
    publish();
}

void Session::togglePause() { setPaused(!paused_); }

void Session::step() {
    if (!hasRom() || chip_.stopped() || suspended_) return;
    paused_ = true;
    stoppedAtBreakpoint_.reset();
    skipBreakpoint_ = false;
    remember();
    chip_.cycle();
    resetClock();
    updateAudio();
    updateInterval();
    publish();
    if (chip_.stopped()) {
        notify(chip_.fault().empty() ? tr("ROM finished")
                                     : tr("Emulation stopped: %1").arg(QString::fromStdString(chip_.fault())));
    }
}

void Session::tick() {
    if (!hasRom() || chip_.stopped() || suspended_) return;
    paused_ = true;
    remember();
    chip_.tick_timers();
    resetClock();
    updateAudio();
    updateInterval();
    publish();
}

void Session::rewind() {
    if (history_.empty() || suspended_) return;
    chip_ = std::move(history_.back());
    history_.pop_back();
    paused_ = true;
    stoppedAtBreakpoint_.reset();
    skipBreakpoint_ = false;
    clearInput();
    resetClock();
    updateAudio();
    updateInterval();
    publish(true);
    notify(tr("Rewound"));
}

void Session::setMuted(bool muted) {
    if (muted_ == muted) return;
    muted_ = muted;
    updateAudio();
    emit changed();
}

void Session::setSpeed(int hz) {
    const auto value = std::clamp(hz, 60, 20000);
    if (speed_ == value) return;
    speed_ = value;
    resetClock();
    emit changed();
}

void Session::setBreakpoint(std::optional<std::uint32_t> address) {
    if (address && *address >= chip_.debug_state().memory.size()) {
        notify(tr("Breakpoint address is outside memory."));
        return;
    }
    if (breakpoint_ == address) return;
    breakpoint_ = address;
    stoppedAtBreakpoint_.reset();
    skipBreakpoint_ = false;
    emit changed();
}

void Session::setKey(unsigned key, bool pressed) { applyKey(key, pressed, false); }

void Session::setControllerKey(unsigned key, bool pressed) { applyKey(key, pressed, true); }

void Session::applyKey(unsigned key, bool pressed, bool controller) {
    if (key >= keyboard_.size() || (pressed && (suspended_ || !hasRom()))) return;
    auto& source = controller ? gamepad_ : keyboard_;
    if (source[key] == pressed) return;
    const bool before = keyPressed(key);
    source[key] = pressed;
    const bool after = keyPressed(key);
    if (before != after) chip_.set_key(key, after);
    if (!running()) emit changed();
}

void Session::clearInput() {
    keyboard_.fill(false);
    gamepad_.fill(false);
    controllerBlocked_.fill(true);
    startHeld_ = false;
    startBlocked_ = true;
    chip_.clear_keys();
}

void Session::setInputSuspended(bool suspended) {
    if (suspended_ == suspended) return;
    suspended_ = suspended;
    clearInput();
    resetClock();
    updateAudio();
    updateInterval();
    emit changed();
}

void Session::advanceForTest(double seconds) { advance(seconds); }

void Session::pulse() {
    const auto now = Clock::now();
    const double elapsed = std::chrono::duration<double>(now - last_).count();
    last_ = now;
    const bool wasRunning = running();
    pollController(elapsed);
    advance(wasRunning == running() ? elapsed : 0.0);
}

void Session::advance(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0 || !running()) {
        updateAudio();
        return;
    }

    const double elapsed = std::min(seconds, 0.10);
    constexpr double timerPeriod = 1.0 / 60.0;
    constexpr double historyPeriod = 1.0 / 15.0;
    constexpr double uiPeriod = 1.0 / 20.0;
    const double cpuPeriod = 1.0 / speed_;
    cpuCredit_ += elapsed;
    timerCredit_ += elapsed;
    historyCredit_ += elapsed;
    uiCredit_ += elapsed;
    bool halt = false;
    QString reason;

    while (running() && (cpuCredit_ >= cpuPeriod || timerCredit_ >= timerPeriod)) {
        const bool timerFirst = timerCredit_ >= timerPeriod &&
            (cpuCredit_ < cpuPeriod || timerCredit_ - timerPeriod > cpuCredit_ - cpuPeriod);
        if (timerFirst) {
            timerCredit_ -= timerPeriod;
            chip_.tick_timers();
        } else {
            cpuCredit_ -= cpuPeriod;
            if (!skipBreakpoint_ && breakpoint_ && chip_.debug_state().program_counter == *breakpoint_) {
                paused_ = true;
                stoppedAtBreakpoint_ = breakpoint_;
                reason = tr("Breakpoint at 0x%1").arg(*breakpoint_, 4, 16, QChar(u'0')).toUpper();
                halt = true;
                break;
            }
            skipBreakpoint_ = false;
            chip_.cycle();
        }
    }

    if (!halt && !chip_.stopped() && historyCredit_ >= historyPeriod) {
        historyCredit_ = std::fmod(historyCredit_, historyPeriod);
        remember();
    }

    if (chip_.stopped()) {
        paused_ = true;
        halt = true;
        reason = chip_.fault().empty() ? tr("ROM finished")
                                      : tr("Emulation stopped: %1").arg(QString::fromStdString(chip_.fault()));
    }
    if (halt) {
        resetClock();
        updateInterval();
    }

    updateAudio();
    if (chip_.poll_draw_flag()) emit frameChanged();
    if (halt || uiCredit_ >= uiPeriod) {
        uiCredit_ = std::fmod(uiCredit_, uiPeriod);
        emit changed();
    }
    if (!reason.isEmpty()) notify(reason);
}

void Session::resetClock() {
    last_ = Clock::now();
    cpuCredit_ = timerCredit_ = historyCredit_ = uiCredit_ = 0;
}

void Session::updateAudio() {
    devices_->updateSound(running() && !muted_ && chip_.sound_active(),
                          chip_.profile() == Chip8Profile::XoChip, chip_.audio_pattern(), chip_.audio_pitch());
}

void Session::updateInterval() {
    const int interval = running() ? 8 : 50;
    if (timer_.interval() != interval) timer_.setInterval(interval);
}

void Session::pollController(double seconds) {
    if (!devices_->controllerInitialized) return;
    SDL_GameControllerUpdate();
    if (devices_->controller && !SDL_GameControllerGetAttached(devices_->controller)) {
        SDL_GameControllerClose(devices_->controller);
        devices_->controller = nullptr;
        for (unsigned key = 0; key < gamepad_.size(); ++key) setControllerKey(key, false);
        startHeld_ = false;
        startBlocked_ = true;
        notify(tr("Controller disconnected"));
        emit changed();
        controllerProbeCredit_ = 1;
    }
    if (!devices_->controller) {
        controllerProbeCredit_ += std::clamp(seconds, 0.0, 1.0);
        if (controllerProbeCredit_ >= 1) {
            controllerProbeCredit_ = 0;
            for (int i = 0, count = SDL_NumJoysticks(); i < count; ++i) {
                if (!SDL_IsGameController(i)) continue;
                devices_->controller = SDL_GameControllerOpen(i);
                if (devices_->controller) {
                    controllerBlocked_.fill(true);
                    startBlocked_ = true;
                    notify(tr("Controller connected: %1").arg(controllerName()));
                    emit changed();
                    break;
                }
            }
        }
    }
    if (!devices_->controller) return;

    for (const auto& [button, key] : ControllerMap) {
        const bool pressed = SDL_GameControllerGetButton(devices_->controller, button) != 0;
        if (!pressed) controllerBlocked_[key] = false;
        setControllerKey(key, pressed && !controllerBlocked_[key] && !suspended_);
    }

    const bool start = SDL_GameControllerGetButton(devices_->controller, SDL_CONTROLLER_BUTTON_START) != 0;
    if (!start) startBlocked_ = false;
    if (start && !startHeld_ && !startBlocked_ && !suspended_) togglePause();
    startHeld_ = start;
}

void Session::remember() {
    if (history_.size() == HistoryLimit) history_.pop_front();
    history_.push_back(chip_);
}

void Session::publish(bool forceFrame) {
    const auto drew = chip_.poll_draw_flag();
    if (forceFrame || drew) emit frameChanged();
    emit changed();
}

void Session::notify(const QString& text) { emit message(text); }
