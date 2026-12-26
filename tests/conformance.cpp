#include "Chip8.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string_view>

namespace {
struct Case {
    std::string_view rom;
    unsigned cycles;
    std::uint64_t expected;
};

// Framebuffer hashes of the reference images from Timendus test suite,
// revision ab58fc1ff757972f7822249830ef59eab135cc85 (GPL-3.0).
constexpr std::array cases {
    Case{"1-chip8-logo.ch8", 39, 0xc5ca8a7e88b3f661ULL},
    Case{"2-ibm-logo.ch8", 20, 0xa48d06336f5310e5ULL},
    Case{"3-corax+.ch8", 50000, 0x15cae05dbf56943eULL},
    Case{"4-flags.ch8", 50000, 0x8c3a92476f56a73aULL},
};

std::uint64_t framebuffer_hash(const Chip8& chip) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto pixel : chip.framebuffer()) {
        hash ^= (pixel != 0);
        hash *= 1099511628211ULL;
    }
    return hash;
}
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: chip8_conformance <suite bin directory>\n";
        return 2;
    }

    bool ok = true;
    for (const auto& test : cases) {
        Chip8 chip;
        const auto path = std::filesystem::path{argv[1]} / test.rom;
        if (!chip.load_rom(path)) {
            std::cerr << "Cannot load " << path << '\n';
            ok = false;
            continue;
        }
        for (unsigned i = 0; i < test.cycles && !chip.stopped(); ++i) {
            chip.cycle();
            if (i % 20 == 19) chip.tick_timers();
        }
        const bool passed = chip.fault().empty() && chip.display_width() == 64 &&
            chip.display_height() == 32 && framebuffer_hash(chip) == test.expected;
        std::cout << (passed ? "PASS " : "FAIL ") << test.rom << '\n';
        if (!passed && !chip.fault().empty()) std::cerr << chip.fault() << '\n';
        ok &= passed;
    }
    return ok ? 0 : 1;
}
