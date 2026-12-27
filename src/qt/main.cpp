#include "MainWindow.hpp"
#include <QApplication>
#include <QString>
#include <QTimer>
#include <algorithm>
#include <charconv>
#include <iostream>
#include <optional>
#include <string_view>

namespace {
struct Options {
    QString rom;
    std::optional<Chip8Profile> profile;
    std::optional<int> scale, speed;
    int frames = 0;
    bool fullscreen = false, help = false, smoke = false;
};

bool number(std::string_view text, int& value, int low, int high) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() && value >= low && value <= high;
}

std::optional<Chip8Profile> profile(QString value) {
    value = value.toLower();
    if (value == "original") return Chip8Profile::Original;
    if (value == "modern") return Chip8Profile::Modern;
    if (value == "superchip" || value == "super-chip" || value == "schip") return Chip8Profile::SuperChip;
    if (value == "xochip" || value == "xo-chip" || value == "xo") return Chip8Profile::XoChip;
    return {};
}

bool parse(int argc, char** argv, Options& options, std::string& error) {
    bool positional = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (!positional && arg == "--") { positional = true; continue; }
        if (!positional && (arg == "--help" || arg == "-h")) { options.help = true; continue; }
        if (!positional && arg == "--fullscreen") { options.fullscreen = true; continue; }
        if (!positional && arg == "--smoke-test") { options.smoke = true; continue; }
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
            int n = 0;
            if (key == "--profile") {
                options.profile = profile(QString::fromStdString(value));
                if (!options.profile) { error = "Unknown profile: " + value; return false; }
            } else if (key == "--scale") {
                if (!number(value, n, 1, 32)) { error = "Scale must be an integer from 1 to 32"; return false; }
                options.scale = n;
            } else if (key == "--speed") {
                if (!number(value, n, 60, 20000)) { error = "Speed must be an integer from 60 to 20000"; return false; }
                options.speed = n;
            } else {
                if (!number(value, n, 1, 100000)) { error = "Frames must be an integer from 1 to 100000"; return false; }
                options.frames = n;
            }
        } else {
            if (!options.rom.isEmpty() || arg.empty()) { error = "Only one ROM path may be supplied"; return false; }
            options.rom = QString::fromLocal8Bit(arg.data(), int(arg.size()));
        }
    }
    return true;
}

void usage(const char* name) {
    std::cout << "Usage: " << name << " [options] [ROM]\n"
              << "  --profile modern|original|superchip|xochip\n"
              << "  --scale N      initial scale (1-32)\n"
              << "  --speed N      CPU frequency (60-20000 Hz)\n"
              << "  --frames N     exit after N update iterations (testing)\n"
              << "  --fullscreen  open ROM in fullscreen mode\n"
              << "  --help         print usage\n";
}
}

int main(int argc, char** argv) {
    Options options;
    std::string error;
    if (!parse(argc, argv, options, error)) { std::cerr << error << '\n'; return 2; }
    if (options.help) { usage(argv[0]); return 0; }
    QApplication app(argc, argv);
    app.setApplicationName("CHIP-8");
    app.setOrganizationName("Chip8");
    applyDesktopAppearance();
    Session session(nullptr, !options.smoke, !options.smoke);
    MainWindow window(session, !options.smoke && options.frames == 0);
    if (options.profile) session.setProfile(*options.profile);
    if (options.speed) session.setSpeed(*options.speed);
    if (options.scale) window.resize(std::max(600, 64 * (*options.scale) + 32),
                                     std::max(400, 32 * (*options.scale) + 148));
    if (options.smoke) {
        const bool passed = window.runSmoke(options.rom, qEnvironmentVariable("CHIP8_QT_SMOKE_DIR"));
        std::cout << (passed ? "Qt smoke passed\n" : "Qt smoke failed\n");
        return passed ? 0 : 1;
    }
    if (!options.rom.isEmpty() && !window.openRom(options.rom, false)) {
        std::cerr << "Unable to load ROM\n";
        return 1;
    }
    window.show();
    if (options.fullscreen) window.setFullscreen(true);
    QTimer frames;
    if (options.frames > 0) {
        QObject::connect(&frames, &QTimer::timeout, &app, [&] {
            if (--options.frames == 0) app.quit();
        });
        frames.start(8);
    }
    return app.exec();
}
