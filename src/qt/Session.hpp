#pragma once

#include "../Chip8.hpp"

#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>

class Session final : public QObject {
    Q_OBJECT

public:
    explicit Session(QObject* parent = nullptr, bool autoStart = true, bool openDevices = true);
    ~Session() override;

    [[nodiscard]] const Chip8& chip() const { return chip_; }
    [[nodiscard]] QString romPath() const { return rom_; }
    [[nodiscard]] bool hasRom() const { return !rom_.isEmpty(); }
    [[nodiscard]] bool paused() const { return paused_; }
    [[nodiscard]] bool muted() const { return muted_; }
    [[nodiscard]] bool running() const { return hasRom() && !paused_ && !suspended_ && !chip_.stopped(); }
    [[nodiscard]] int speed() const { return speed_; }
    [[nodiscard]] Chip8Profile profile() const { return chip_.profile(); }
    [[nodiscard]] std::size_t historySize() const { return history_.size(); }
    [[nodiscard]] std::optional<std::uint32_t> breakpoint() const { return breakpoint_; }
    [[nodiscard]] bool audioAvailable() const;
    [[nodiscard]] QString controllerName() const;
    [[nodiscard]] bool keyPressed(unsigned key) const;

    bool loadRom(const QString& path, Chip8Profile profile = Chip8Profile::Modern);
    bool reset();
    bool setProfile(Chip8Profile profile);
    bool saveState();
    bool loadState();

    void setPaused(bool paused);
    void togglePause();
    void step();
    void tick();
    void rewind();
    void setMuted(bool muted);
    void setSpeed(int hz);
    void setBreakpoint(std::optional<std::uint32_t> address);
    void setKey(unsigned key, bool pressed);
    void setControllerKey(unsigned key, bool pressed);
    void clearInput();
    void setInputSuspended(bool suspended);
    void advanceForTest(double seconds);

signals:
    void changed();
    void frameChanged();
    void message(const QString& text);
    void romChanged(const QString& path);

private:
    struct Devices;
    using Clock = std::chrono::steady_clock;
    static constexpr std::size_t HistoryLimit = 180;

    void pulse();
    void advance(double seconds);
    void resetClock();
    void updateAudio();
    void updateInterval();
    void pollController(double seconds);
    void remember();
    void publish(bool forceFrame = false);
    void notify(const QString& text);
    void applyKey(unsigned key, bool pressed, bool controller);

    Chip8 chip_;
    QString rom_;
    QTimer timer_;
    std::unique_ptr<Devices> devices_;
    Clock::time_point last_ = Clock::now();
    std::array<bool, 16> keyboard_{}, gamepad_{}, controllerBlocked_{};
    std::deque<Chip8> history_;
    std::optional<std::uint32_t> breakpoint_;
    std::optional<std::uint32_t> stoppedAtBreakpoint_;
    bool skipBreakpoint_ = false;
    bool paused_ = true, muted_ = false, suspended_ = false;
    bool startHeld_ = false, startBlocked_ = true;
    int speed_ = 700;
    double cpuCredit_ = 0, timerCredit_ = 0, historyCredit_ = 0, uiCredit_ = 0;
    double controllerProbeCredit_ = 1;
};
