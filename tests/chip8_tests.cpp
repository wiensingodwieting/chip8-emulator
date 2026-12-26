#include "Chip8.hpp"

#include <filesystem>
#include <array>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {
int failures = 0;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

bool write_rom(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(output);
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return {};
    const auto size = input.tellg();
    input.seekg(0);
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    if (!data.empty()) input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return data;
}

void write_file(const std::filesystem::path& path, const std::vector<std::uint8_t>& data) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

Chip8 chip8_with_rom(const std::filesystem::path& rom_path, const std::vector<std::uint8_t>& rom) {
    Chip8 chip8;
    if (!write_rom(rom_path, rom)) {
        expect(false, "write test ROM " + rom_path.string());
        return chip8;
    }
    expect(chip8.load_rom(rom_path), "load test ROM " + rom_path.string());
    return chip8;
}

bool any_pixel_on(const Chip8& chip8) {
    for (const auto pixel : chip8.framebuffer()) {
        if (pixel != 0) return true;
    }
    return false;
}
}

int main() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path{"chip8-test-work"};
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);

    // Draw the built-in '0' sprite at 0,0 and verify the framebuffer changes.
    {
        Chip8 chip8 = chip8_with_rom(dir / "draw.ch8", {0x00, 0xE0, 0x60, 0x00, 0x61, 0x00, 0xA0, 0x50, 0xD0, 0x15, 0x12, 0x0A});
        for (int i = 0; i < 10; ++i) chip8.cycle();
        expect(any_pixel_on(chip8), "Dxyn draws pixels");
    }

    // Setting the sound timer makes sound_active() true until it ticks down.
    {
        Chip8 chip8 = chip8_with_rom(dir / "sound.ch8", {0x60, 0x02, 0xF0, 0x18, 0x12, 0x04});
        chip8.cycle();
        chip8.cycle();
        expect(chip8.sound_active(), "Fx18 activates sound timer");
        chip8.tick_timers();
        expect(chip8.sound_active(), "sound timer still active after one tick");
        chip8.tick_timers();
        expect(!chip8.sound_active(), "sound timer expires after two ticks");
    }

    // Reset returns the emulator to a clean state and reloads the ROM.
    {
        Chip8 chip8 = chip8_with_rom(dir / "reset.ch8", {0x60, 0xFF, 0xF0, 0x18, 0x12, 0x04});
        chip8.cycle();
        chip8.cycle();
        expect(chip8.sound_active(), "sound active before reset");
        chip8.reset();
        expect(!chip8.sound_active(), "reset clears sound timer");
        expect(chip8.load_rom(dir / "reset.ch8"), "reload ROM after reset");
    }

    // Save/load roundtrip preserves the whole observable state byte-for-byte.
    {
        Chip8 chip8 = chip8_with_rom(dir / "state.ch8", {0x00, 0xE0, 0x60, 0x00, 0x61, 0x00, 0xA0, 0x50, 0xD0, 0x15, 0x12, 0x0A});
        for (int i = 0; i < 100; ++i) chip8.cycle();
        chip8.keypad()[0x5] = 1;
        const auto state_path = dir / "state.ch8.state";
        std::string error;
        expect(chip8.save_state(state_path, &error), "save state: " + error);
        const auto original = read_file(state_path);
        expect(!original.empty(), "saved state is not empty");

        for (int i = 0; i < 100; ++i) chip8.cycle();
        chip8.keypad().fill(0);
        expect(chip8.load_state(state_path, &error), "load state: " + error);
        expect(chip8.keypad()[0x5] == 1, "keypad restored from state");

        const auto roundtrip_path = dir / "roundtrip.state";
        expect(chip8.save_state(roundtrip_path, &error), "save after load: " + error);
        expect(read_file(roundtrip_path) == original, "state identical after save/load/save");

        // A state saved for one ROM must be rejected by a different ROM.
        Chip8 other = chip8_with_rom(dir / "other.ch8", {0x60, 0x01, 0x12, 0x00});
        std::string wrong_rom_error;
        expect(!other.load_state(state_path, &wrong_rom_error), "state for another ROM is rejected");
        expect(!wrong_rom_error.empty(), "wrong-ROM state has an error message");

        // Missing/corrupt/truncated/bad-magic states fail cleanly and do not mutate state.
        const auto before_bad = read_file(roundtrip_path);
        std::string missing_error;
        expect(!chip8.load_state(dir / "missing.state", &missing_error), "missing state is rejected");
        expect(!missing_error.empty(), "missing state has an error message");

        auto corrupt = original;
        corrupt[corrupt.size() / 2] ^= 0xFF;
        const auto corrupt_path = dir / "corrupt.state";
        write_file(corrupt_path, corrupt);
        std::string corrupt_error;
        expect(!chip8.load_state(corrupt_path, &corrupt_error), "corrupt state is rejected");
        expect(!corrupt_error.empty(), "corrupt state has an error message");

        auto truncated = original;
        truncated.resize(truncated.size() / 2);
        const auto truncated_path = dir / "truncated.state";
        write_file(truncated_path, truncated);
        std::string truncated_error;
        expect(!chip8.load_state(truncated_path, &truncated_error), "truncated state is rejected");
        expect(!truncated_error.empty(), "truncated state has an error message");

        auto bad_magic = original;
        bad_magic[0] = 'X';
        const auto bad_magic_path = dir / "bad-magic.state";
        write_file(bad_magic_path, bad_magic);
        std::string magic_error;
        expect(!chip8.load_state(bad_magic_path, &magic_error), "bad-magic state is rejected");
        expect(!magic_error.empty(), "bad-magic state has an error message");

        const auto after_bad_path = dir / "after-bad.state";
        expect(chip8.save_state(after_bad_path, &error), "save after failed loads: " + error);
        expect(read_file(after_bad_path) == before_bad, "failed loads do not mutate state");
    }

    {
        // VF is read before arithmetic and written after the result, even when aliased.
        auto chip8 = chip8_with_rom(dir / "flags.ch8", {
            0x60,0x09, 0x6F,0x04, 0x80,0xF5,
            0x6F,0x04, 0x81,0xF0, 0x61,0x09, 0x8F,0x15,
            0x6F,0x03, 0x60,0x06, 0x80,0xF7,
            0x6F,0x05, 0x6F,0x05, 0x8F,0xF5});
        for (int i = 0; i < 3; ++i) chip8.cycle();
        expect(chip8.debug_state().registers[0] == 5 && chip8.debug_state().registers[15] == 1,
               "subtract VF operand");
        for (int i = 0; i < 4; ++i) chip8.cycle();
        expect(chip8.debug_state().registers[15] == 0, "subtract VF destination leaves flag");
        for (int i = 0; i < 3; ++i) chip8.cycle();
        expect(chip8.debug_state().registers[0] == 253 && chip8.debug_state().registers[15] == 0,
               "reverse subtract VF operand");
        for (int i = 0; i < 3; ++i) chip8.cycle();
        expect(chip8.debug_state().registers[15] == 1, "equal subtraction has no borrow");
    }
    {
        const auto path = dir / "self-modify.ch8";
        auto chip8 = chip8_with_rom(path, {0x60,0x42, 0xA2,0x00, 0xF0,0x55, 0x12,0x06});
        const auto state = dir / "self-modify.state";
        for (int i = 0; i < 3; ++i) chip8.cycle();
        expect(chip8.debug_state().memory[0x200] == 0x42, "ROM can modify its loaded program");
        expect(chip8.save_state(state), "save self-modified ROM");
        const auto before = chip8.debug_state();
        expect(!chip8.load_rom(dir / "missing.ch8"), "missing ROM rejected");
        expect(chip8.debug_state().program_counter == before.program_counter &&
               chip8.debug_state().memory[0x200] == 0x42, "failed ROM load preserves running machine");
        expect(chip8.load_rom(path), "reload original ROM");
        expect(chip8.debug_state().memory[0x200] == 0x60 && chip8.debug_state().registers[0] == 0,
               "successful ROM load starts clean");
        expect(chip8.load_state(state), "stable ROM identity accepts self-modified state");
        expect(chip8.debug_state().memory[0x200] == 0x42, "self-modified memory restored");
        expect(chip8.save_state(state), "atomic replacement of existing state");
    }
    {
        auto chip8 = chip8_with_rom(dir / "key.ch8", {0xF0,0x0A, 0x70,0x01, 0x12,0x04});
        chip8.set_key(2, true);
        chip8.cycle();
        chip8.cycle();
        expect(chip8.debug_state().program_counter == 0x200, "wait ignores a previously held key");
        chip8.set_key(2, false);
        chip8.set_key(4, true);
        expect(chip8.debug_state().program_counter == 0x200, "wait requires release");
        chip8.set_key(4, false);
        expect(chip8.debug_state().program_counter == 0x202 &&
               chip8.debug_state().registers[0] == 4, "fresh pressed and released key accepted");
        chip8.cycle();
        expect(chip8.debug_state().registers[0] == 5, "CPU resumes after key release");
    }
    {
        Chip8 chip8;
        chip8.set_profile(Chip8Profile::Original);
        const auto path = dir / "vblank.ch8";
        expect(write_rom(path,{0x60,0x00,0x61,0x00,0xA0,0x50,0xD0,0x15,0xD0,0x15,0x12,0x0A}), "write vblank ROM");
        expect(chip8.load_rom(path), "load original profile ROM");
        for (int i = 0; i < 5; ++i) chip8.cycle();
        expect(any_pixel_on(chip8) && chip8.debug_state().program_counter == 0x208,
               "second draw waits for display refresh");
        chip8.tick_timers();
        chip8.cycle();
        expect(!any_pixel_on(chip8) && chip8.debug_state().registers[15] == 1, "display wait releases at timer tick");
    }
    {
        Chip8 chip8;
        chip8.set_profile(Chip8Profile::SuperChip);
        const auto path = dir / "schip.ch8";
        expect(write_rom(path,{0x00,0xFF,0x60,0x00,0x61,0x00,0xA2,0x18,0xD0,0x10,0x00,0xFB,
                               0x00,0xC2,0x00,0xFC,0x62,0x42,0xF2,0x75,0x62,0x00,0xF2,0x85,
                               0x80,0x00,0x00,0xFD,
                               0x80,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
                               0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
                               0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}), "write SCHIP ROM");
        expect(chip8.load_rom(path), "load SCHIP ROM");
        for (int i = 0; i < 5; ++i) chip8.cycle();
        expect(chip8.display_width() == 128 && chip8.display_height() == 64 && chip8.framebuffer()[0] == 1,
               "SCHIP high-res wide sprite");
        chip8.cycle();
        expect(chip8.framebuffer()[4] == 1 && chip8.framebuffer()[0] == 0, "scroll right");
        chip8.cycle();
        expect(chip8.framebuffer()[2*128 + 4] == 1, "scroll down");
        chip8.cycle();
        expect(chip8.framebuffer()[2*128] == 1, "scroll left");
        for (int i = 0; i < 4; ++i) chip8.cycle();
        expect(chip8.debug_state().registers[2] == 0x42, "RPL user flags restored");
        const auto state = dir / "schip.state";
        expect(chip8.save_state(state), "save SCHIP state");
        expect(chip8.load_rom(path) && chip8.load_state(state), "load SCHIP state");
        expect(chip8.display_width() == 128 && chip8.framebuffer()[2*128] == 1, "SCHIP display survives state load");
        chip8.cycle();
        chip8.cycle();
        expect(chip8.stopped() && chip8.fault().empty(), "SCHIP normal exit");
    }
    {
        Chip8 chip8;
        chip8.set_profile(Chip8Profile::XoChip);
        const auto path = dir / "xo.ch8";
        expect(write_rom(path,{0xF0,0x00,0xFF,0xE0,0x60,0x80,0x61,0x40,0x50,0x12,0x60,0x00,
                               0x61,0x00,0xF3,0x01,0xD0,0x11,0xF0,0x02,0x62,0x70,0xF2,0x3A,
                               0x30,0x00,0xF0,0x00,0x12,0x34,0x62,0x42,0xF2,0x75,0x00,0xFD}), "write XO ROM");
        expect(chip8.load_rom(path), "load XO ROM");
        for (int i = 0; i < 7; ++i) chip8.cycle();
        expect(chip8.debug_state().memory.size() == 65536 &&
               chip8.debug_state().memory[0xFFE0] == 0x80 &&
               chip8.debug_state().memory[0xFFE1] == 0x40, "XO extended memory and range store");
        chip8.cycle();
        expect(chip8.framebuffer()[0] == 1 && chip8.framebuffer()[1] == 2, "XO independent display planes");
        for (int i = 0; i < 5; ++i) chip8.cycle();
        expect(chip8.audio_pattern()[0] == 0x80 && chip8.audio_pattern()[1] == 0x40 && chip8.audio_pitch() == 0x70,
               "XO waveform and pitch");
        expect(chip8.debug_state().index_register == 0xFFE0 && chip8.debug_state().registers[2] == 0x42,
               "conditional skip skips full XO long I instruction");
        const auto state = dir / "xo.state";
        expect(chip8.save_state(state), "save XO state");
        expect(chip8.load_rom(path) && chip8.load_state(state), "restore XO state");
        expect(chip8.framebuffer()[1] == 2 && chip8.audio_pitch() == 0x70, "XO graphics and audio persist");
    }
    {
        auto chip8 = chip8_with_rom(dir / "fault.ch8", {0x00,0xEE});
        chip8.cycle();
        expect(chip8.stopped() && !chip8.fault().empty(), "stack underflow reports a fault");
        auto malformed = chip8_with_rom(dir / "unknown.ch8", {0x91,0x22});
        malformed.cycle();
        expect(malformed.stopped() && !malformed.fault().empty(), "unknown opcode reports a fault");
        auto bad_jump = chip8_with_rom(dir / "bad-jump.ch8", {0x6F,0xFF,0xBF,0xFF});
        bad_jump.cycle();
        bad_jump.cycle();
        expect(bad_jump.debug_state().program_counter == 0x10FE, "jump may leave RAM");
        const auto state = dir / "bad-jump.state";
        expect(bad_jump.save_state(state) && bad_jump.load_state(state), "faulting PC roundtrips before fault");
        bad_jump.cycle();
        expect(bad_jump.stopped() && !bad_jump.fault().empty(), "out-of-range PC faults");
        expect(bad_jump.save_state(state) && bad_jump.load_state(state) && bad_jump.stopped(),
               "faulted machine can restore its own snapshot");
    }

    {
        const auto path = dir / "nonregular.ch8";
        auto chip8 = chip8_with_rom(path, {0x60,0x01,0x12,0x02});
        chip8.cycle();
        const auto before = chip8.debug_state();
        const auto directory = dir / "directory";
        fs::create_directory(directory);
        expect(!chip8.load_rom(directory), "directory is not a ROM");
        expect(!chip8.load_state(directory), "directory is not a state");
        expect(!chip8.save_state(directory), "state cannot overwrite a directory");
#ifndef _WIN32
        const auto fifo = dir / "fifo";
        expect(mkfifo(fifo.c_str(), 0600) == 0, "create FIFO");
        expect(!chip8.load_rom(fifo), "FIFO ROM rejected without blocking");
        expect(!chip8.load_state(fifo), "FIFO state rejected without blocking");
        expect(!chip8.save_state(fifo) && fs::is_fifo(fifo), "FIFO state target not replaced");
        expect(!chip8.load_rom("/dev/null") && !chip8.load_state("/dev/null"),
               "device input rejected");
        const auto link = dir / "rom-link";
        fs::create_symlink(fs::absolute(path), link, ec);
        if (!ec) {
            expect(!chip8.save_state(link) && fs::is_symlink(link), "state cannot replace symbolic link");
            expect(read_file(path) == std::vector<std::uint8_t>{0x60,0x01,0x12,0x02},
                   "state cannot overwrite symlink target");
        }
        ec.clear();
#endif
        expect(chip8.debug_state().program_counter == before.program_counter &&
               chip8.debug_state().registers[0] == before.registers[0],
               "invalid paths leave loaded machine intact");
    }
    fs::remove_all(dir, ec);
    if (failures != 0) {
        std::cerr << failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "all chip8 tests passed\n";
    return 0;
}
