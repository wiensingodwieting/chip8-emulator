#include "Chip8.hpp"

#include <algorithm>
#include <cstddef>
#include <cerrno>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <span>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
constexpr std::uint16_t FontAddress = 0x50;
constexpr std::uint16_t ProgramAddress = 0x200;
constexpr std::array<std::uint8_t, 8> StateMagic = {'C', '8', 'S', 'T', 'A', 'T', 'E', '\0'};
constexpr std::uint32_t StateVersion = 3;
constexpr std::size_t StateHeaderSize = StateMagic.size() + 3 * sizeof(std::uint32_t);
constexpr std::size_t MaxStateFileSize = 1024 * 1024;
constexpr std::uint32_t MaxRngStateSize = 64 * 1024;
constexpr std::array<std::uint8_t, 80> Font = {
    0xF0,0x90,0x90,0x90,0xF0, 0x20,0x60,0x20,0x20,0x70,
    0xF0,0x10,0xF0,0x80,0xF0, 0xF0,0x10,0xF0,0x10,0xF0,
    0x90,0x90,0xF0,0x10,0x10, 0xF0,0x80,0xF0,0x10,0xF0,
    0xF0,0x80,0xF0,0x90,0xF0, 0xF0,0x10,0x20,0x40,0x40,
    0xF0,0x90,0xF0,0x90,0xF0, 0xF0,0x90,0xF0,0x10,0xF0,
    0xF0,0x90,0xF0,0x90,0x90, 0xE0,0x90,0xE0,0x90,0xE0,
    0xF0,0x80,0x80,0x80,0xF0, 0xE0,0x90,0x90,0x90,0xE0,
    0xF0,0x80,0xF0,0x80,0xF0, 0xF0,0x80,0xF0,0x80,0x80,
};

void set_state_error(std::string* error, std::string message) {
    if (error) *error = std::move(message);
}

bool read_regular_file(const std::filesystem::path& path, std::size_t limit,
                       std::vector<std::uint8_t>& bytes, std::string* error = nullptr) {
    auto reject = [&](const char* message) { set_state_error(error, message); return false; };
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec)
        return reject("input must be an existing regular file");

#ifdef _WIN32
    struct FileHandle {
        HANDLE handle;
        ~FileHandle() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    } file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                       OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.handle == INVALID_HANDLE_VALUE) return reject("cannot open input file");
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    if (GetFileType(file.handle) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(file.handle, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        !GetFileSizeEx(file.handle, &size) || size.QuadPart < 0)
        return reject("input must be a regular disk file");
    if (static_cast<std::uintmax_t>(size.QuadPart) > limit) return reject("input file is too large");
    bytes.resize(static_cast<std::size_t>(size.QuadPart));
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        DWORD count{};
        if (!ReadFile(file.handle, bytes.data() + offset, static_cast<DWORD>(bytes.size() - offset), &count, nullptr) ||
            count == 0) return reject("input file was truncated or read failed");
        offset += count;
    }
    std::uint8_t extra{};
    DWORD count{};
    if (!ReadFile(file.handle, &extra, 1, &count, nullptr) || count != 0)
        return reject("input file changed or read failed");
#else
    struct FileHandle {
        int fd;
        ~FileHandle() { if (fd >= 0) close(fd); }
    } file{open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOCTTY)};
    if (file.fd < 0) return reject("cannot open input file");
    struct stat info{};
    if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0)
        return reject("input must be a regular file");
    if (static_cast<std::uintmax_t>(info.st_size) > limit) return reject("input file is too large");
    bytes.resize(static_cast<std::size_t>(info.st_size));
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = read(file.fd, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return reject("input file was truncated or read failed");
        offset += static_cast<std::size_t>(count);
    }
    std::uint8_t extra{};
    ssize_t count{};
    do { count = read(file.fd, &extra, 1); } while (count < 0 && errno == EINTR);
    if (count != 0) return reject("input file changed or read failed");
#endif
    return true;
}

template <typename T>
void append_little_endian(std::vector<std::uint8_t>& output, T value) {
    static_assert(std::is_unsigned_v<T>, "state values must be unsigned integers");
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        output.push_back(static_cast<std::uint8_t>((value >> (i * 8)) & 0xFFu));
    }
}

template <typename T, std::size_t Size>
void append_array(std::vector<std::uint8_t>& output, const std::array<T, Size>& values) {
    for (const auto value : values) append_little_endian(output, value);
}

std::uint32_t state_checksum(std::span<const std::uint8_t> bytes) {
    std::uint32_t hash = 2166136261u; // FNV-1a
    for (const auto byte : bytes) {
        hash ^= byte;
        hash *= 16777619u;
    }
    return hash;
}

std::uint64_t rom_hash(std::span<const std::uint8_t> bytes) {
    std::uint64_t hash = 1469598103934665603ULL; // Preserve version 2 ROM hash compatibility.
    for (const auto byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return hash;
}

class StateReader {
public:
    explicit StateReader(std::span<const std::uint8_t> data) : data_(data) {}

    template <typename T>
    bool read(T& value) {
        static_assert(std::is_unsigned_v<T>, "state values must be unsigned integers");
        if (!ok_ || remaining() < sizeof(T)) { ok_ = false; return false; }
        value = 0;
        for (std::size_t i = 0; i < sizeof(T); ++i) {
            value = static_cast<T>(value | (static_cast<T>(data_[position_++]) << (i * 8)));
        }
        return true;
    }

    template <typename T, std::size_t Size>
    bool read_array(std::array<T, Size>& values) {
        for (auto& value : values) {
            if (!read(value)) return false;
        }
        return true;
    }

    bool read_string(std::string& value, std::size_t size) {
        if (!ok_ || remaining() < size) { ok_ = false; return false; }
        value.assign(reinterpret_cast<const char*>(data_.data() + position_), size);
        position_ += size;
        return true;
    }

    bool read_bytes(std::span<std::uint8_t> bytes) {
        if (!ok_ || remaining() < bytes.size()) { ok_ = false; return false; }
        std::copy_n(data_.begin() + static_cast<std::ptrdiff_t>(position_), bytes.size(), bytes.begin());
        position_ += bytes.size();
        return true;
    }

    [[nodiscard]] bool ok() const { return ok_; }
    [[nodiscard]] bool at_end() const { return position_ == data_.size(); }

private:
    [[nodiscard]] std::size_t remaining() const { return data_.size() - position_; }

    std::span<const std::uint8_t> data_;
    std::size_t position_{};
    bool ok_{true};
};
constexpr std::uint16_t BigFontAddress = FontAddress + Font.size();

constexpr std::uint8_t pack_quirks(Quirks q) {
    return static_cast<std::uint8_t>((q.shift_uses_vy ? 1 : 0) |
        (q.memory_increments_i ? 2 : 0) | (q.logic_resets_vf ? 4 : 0) |
        (q.draw_wraps ? 8 : 0) | (q.add_i_sets_vf ? 16 : 0) |
        (q.jump_uses_vx ? 32 : 0) | (q.display_wait ? 64 : 0));
}

constexpr Quirks unpack_quirks(std::uint8_t q) {
    return {bool(q & 1), bool(q & 2), bool(q & 4), bool(q & 8),
            bool(q & 16), bool(q & 32), bool(q & 64)};
}

constexpr Quirks profile_quirks(Chip8Profile p) {
    switch (p) {
    case Chip8Profile::Original: return {true, true, true, false, false, false, true};
    case Chip8Profile::Modern:
    case Chip8Profile::SuperChip: return {false, false, false, false, false, true, false};
    case Chip8Profile::XoChip: return {true, true, false, true, false, false, false};
    }
    return {};
}
}

Chip8::Chip8() {
    reset();
}

void Chip8::set_profile(Chip8Profile profile) {
    if (profile_ == profile) {
        quirks_ = profile_quirks(profile);
        return;
    }
    profile_ = profile;
    quirks_ = profile_quirks(profile);
    reset();
}

void Chip8::reset() {
    memory.assign(xo() ? 65536 : 4096, 0);
    registers.fill(0);
    index_register = 0;
    program_counter = ProgramAddress;
    stack_pointer = 0;
    stack.fill(0);
    delay_timer = sound_timer = 0;
    graphics.assign(VIDEO_WIDTH * VIDEO_HEIGHT, 0);
    keys.fill(0);
    previous_keys.fill(0);
    audio_.fill(0);
    pitch_ = 64;
    planes_ = 1;
    draw_requested = true;
    hires_ = drew_this_tick_ = stopped_ = false;
    waiting_reg_ = waiting_key_ = -1;
    last_opcode_ = 0;
    fault_.clear();
    rom_size_ = 0;
    rom_identity_ = 0;
    rng.seed(std::random_device{}());
    std::copy(Font.begin(), Font.end(), memory.begin() + FontAddress);
    for (unsigned digit = 0; digit < 16; ++digit) {
        for (unsigned row = 0; row < 5; ++row) {
            const auto source = Font[digit * 5 + row];
            std::uint8_t doubled = 0;
            for (unsigned col = 0; col < 4; ++col)
                if (source & (0x80 >> col)) doubled |= static_cast<std::uint8_t>(0xC0 >> (col * 2));
            memory[BigFontAddress + digit * 10 + row * 2] = doubled;
            memory[BigFontAddress + digit * 10 + row * 2 + 1] = doubled;
        }
    }
}

bool Chip8::load_rom(const std::filesystem::path& path) {
    std::vector<std::uint8_t> bytes;
    if (!read_regular_file(path, memory_size() - ProgramAddress, bytes) || bytes.empty()) return false;
    const auto next_hash = rom_hash(bytes);
    if (rom_identity_ != next_hash || rom_size_ != bytes.size()) rpl.fill(0);
    reset();
    std::copy(bytes.begin(), bytes.end(), memory.begin() + ProgramAddress);
    rom_size_ = bytes.size();
    rom_identity_ = next_hash;
    return true;
}

bool Chip8::save_state(const std::filesystem::path& path, std::string* error) const {
    if (!rom_size_) {
        set_state_error(error, "no ROM loaded");
        return false;
    }
    std::error_code status_error;
    const auto target_status = std::filesystem::symlink_status(path, status_error);
    if ((status_error && status_error != std::errc::no_such_file_or_directory) ||
        (target_status.type() != std::filesystem::file_type::not_found &&
         !std::filesystem::is_regular_file(target_status))) {
        set_state_error(error, "state target must be a regular file or a new path");
        return false;
    }
    std::ostringstream rng_state;
    rng_state << rng;
    const std::string rng_text = rng_state.str();
    if (rng_text.size() > MaxRngStateSize) {
        set_state_error(error, "internal RNG state is unexpectedly large");
        return false;
    }
    std::vector<std::uint8_t> payload;
    payload.reserve(memory_size() + graphics.size() + rng_text.size() + 128);
    append_little_endian(payload, static_cast<std::uint8_t>(profile_));
    append_little_endian(payload, pack_quirks(quirks_));
    append_little_endian(payload, static_cast<std::uint32_t>(rom_size_));
    append_little_endian(payload, rom_identity_);
    payload.insert(payload.end(), memory.begin(), memory.begin() + static_cast<std::ptrdiff_t>(memory_size()));
    append_array(payload, registers);
    append_little_endian(payload, index_register);
    append_little_endian(payload, program_counter);
    append_little_endian(payload, stack_pointer);
    append_array(payload, stack);
    append_little_endian(payload, delay_timer);
    append_little_endian(payload, sound_timer);
    append_little_endian(payload, static_cast<std::uint8_t>(hires_));
    append_little_endian(payload, planes_);
    append_little_endian(payload, static_cast<std::uint8_t>(drew_this_tick_));
    append_little_endian(payload, static_cast<std::uint8_t>(stopped_));
    append_little_endian(payload, static_cast<std::uint8_t>(waiting_reg_ + 1));
    append_little_endian(payload, static_cast<std::uint8_t>(waiting_key_ + 1));
    append_little_endian(payload, last_opcode_);
    for (auto pixel : framebuffer()) append_little_endian(payload, static_cast<std::uint8_t>(pixel));
    append_array(payload, keys);
    append_array(payload, previous_keys);
    append_array(payload, rpl);
    append_array(payload, audio_);
    append_little_endian(payload, pitch_);
    append_little_endian(payload, static_cast<std::uint32_t>(fault_.size()));
    payload.insert(payload.end(), fault_.begin(), fault_.end());
    append_little_endian(payload, static_cast<std::uint32_t>(rng_text.size()));
    payload.insert(payload.end(), rng_text.begin(), rng_text.end());

    std::vector<std::uint8_t> file;
    file.reserve(StateHeaderSize + payload.size());
    file.insert(file.end(), StateMagic.begin(), StateMagic.end());
    append_little_endian(file, StateVersion);
    append_little_endian(file, static_cast<std::uint32_t>(payload.size()));
    append_little_endian(file, state_checksum(payload));
    file.insert(file.end(), payload.begin(), payload.end());

    auto temporary = path;
    temporary += ".tmp-" + std::to_string(std::random_device{}()) + "-" + std::to_string(std::random_device{}());
    std::error_code ec;
    // The exclusive mode also rejects a pre-existing symbolic link.
#ifdef _WIN32
    auto* output = _wfopen(temporary.c_str(), L"wbx");
#else
    auto* output = std::fopen(temporary.c_str(), "wbx");
#endif
    if (!output) {
        set_state_error(error, "cannot create temporary state file");
        return false;
    }
    const bool written = std::fwrite(file.data(), 1, file.size(), output) == file.size();
    const bool closed = std::fclose(output) == 0;
    if (!written || !closed) {
        std::filesystem::remove(temporary, ec);
        set_state_error(error, "write failed");
        return false;
    }
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        const auto message = ec.message();
        std::filesystem::remove(temporary, ec);
        set_state_error(error, "cannot replace state file: " + message);
        return false;
    }
    return true;
}

bool Chip8::load_state(const std::filesystem::path& path, std::string* error) {
    auto reject = [&](std::string message) { set_state_error(error, std::move(message)); return false; };
    if (!rom_size_) return reject("no ROM loaded");
    std::vector<std::uint8_t> file;
    if (!read_regular_file(path, MaxStateFileSize, file, error)) return false;
    if (file.size() < StateHeaderSize) return reject("file is too short");
    if (!std::equal(StateMagic.begin(), StateMagic.end(), file.begin()))
        return reject("not a CHIP-8 state file (bad magic)");
    const std::span<const std::uint8_t> file_span(file);
    StateReader header(file_span.subspan(StateMagic.size(), StateHeaderSize - StateMagic.size()));
    std::uint32_t version{}, payload_size{}, stored_checksum{};
    if (!header.read(version) || !header.read(payload_size) || !header.read(stored_checksum))
        return reject("state header is truncated");
    if (version != StateVersion && version != 2) return reject("unsupported state version " + std::to_string(version));
    if (payload_size != file.size() - StateHeaderSize) return reject("state file is truncated or corrupt");
    const auto payload = file_span.subspan(StateHeaderSize);
    if (state_checksum(payload) != stored_checksum) return reject("checksum mismatch");
    StateReader reader(payload);
    Chip8 candidate = *this;
    candidate.reset();
    std::uint32_t size{}, rng_size{}, fault_size{};
    std::uint64_t hash{};
    if (version == 2) {
        if (xo()) return reject("legacy state requires a 4 KiB CHIP-8 profile");
        std::uint16_t pc{};
        if (!reader.read_bytes(std::span(candidate.memory).first(4096)) ||
            !reader.read_array(candidate.registers) || !reader.read(candidate.index_register) ||
            !reader.read(pc) || !reader.read(candidate.stack_pointer) ||
            !reader.read_array(candidate.stack) || !reader.read(candidate.delay_timer) ||
            !reader.read(candidate.sound_timer)) return reject("legacy state data is truncated");
        candidate.program_counter = pc;
        for (std::size_t i = 0; i < VIDEO_WIDTH * VIDEO_HEIGHT; ++i) {
            std::uint32_t pixel{};
            if (!reader.read(pixel) || (pixel != 0 && pixel != 0xFFFFFFFFu))
                return reject("invalid legacy state pixel");
            candidate.graphics[i] = pixel ? 1u : 0u;
        }
        if (!reader.read_array(candidate.keys) || !reader.read(size) || !reader.read(hash))
            return reject("legacy state data is truncated");
        candidate.previous_keys = candidate.keys;
    } else {
        std::uint8_t profile{}, quirks_bits{}, hires{}, drew{}, stopped{}, wait_reg{}, wait_key{};
        if (!reader.read(profile) || !reader.read(quirks_bits) || !reader.read(size) || !reader.read(hash))
            return reject("state data is truncated");
        if (profile > static_cast<unsigned>(Chip8Profile::XoChip) || quirks_bits > 127)
            return reject("invalid profile in state");
        candidate.set_profile(static_cast<Chip8Profile>(profile));
        candidate.quirks_ = unpack_quirks(quirks_bits);
        if (!reader.read_bytes(std::span(candidate.memory).first(candidate.memory_size())) ||
            !reader.read_array(candidate.registers) || !reader.read(candidate.index_register) ||
            !reader.read(candidate.program_counter) || !reader.read(candidate.stack_pointer) ||
            !reader.read_array(candidate.stack) || !reader.read(candidate.delay_timer) ||
            !reader.read(candidate.sound_timer) || !reader.read(hires) ||
            !reader.read(candidate.planes_) || !reader.read(drew) || !reader.read(stopped) ||
            !reader.read(wait_reg) || !reader.read(wait_key) || !reader.read(candidate.last_opcode_))
            return reject("state data is truncated");
        if (hires > 1 || drew > 1 || stopped > 1 || wait_reg > 16 || wait_key > 16 ||
            (wait_key && !wait_reg) || (hires && !candidate.extended()) ||
            candidate.planes_ > 3 || (!candidate.xo() && candidate.planes_ != 1))
            return reject("invalid execution state");
        candidate.hires_ = hires != 0;
        candidate.drew_this_tick_ = drew != 0;
        candidate.stopped_ = stopped != 0;
        candidate.waiting_reg_ = static_cast<int>(wait_reg) - 1;
        candidate.waiting_key_ = static_cast<int>(wait_key) - 1;
        const unsigned pixels = candidate.display_width() * candidate.display_height();
        candidate.graphics.assign(pixels, 0);
        for (unsigned i = 0; i < pixels; ++i) {
            std::uint8_t pixel{};
            if (!reader.read(pixel) || pixel > (candidate.xo() ? 3 : 1)) return reject("invalid state pixel");
            candidate.graphics[i] = pixel;
        }
        if (!reader.read_array(candidate.keys) || !reader.read_array(candidate.previous_keys) ||
            !reader.read_array(candidate.rpl) || !reader.read_array(candidate.audio_) ||
            !reader.read(candidate.pitch_) || !reader.read(fault_size) || fault_size > 1024 ||
            !reader.read_string(candidate.fault_, fault_size))
            return reject("invalid state data");
    }
    if (size != rom_size_ || hash != rom_identity_ || size > candidate.memory_size() - ProgramAddress)
        return reject("state belongs to a different ROM");
    if (candidate.program_counter > std::max<std::size_t>(candidate.memory_size(), 0xFFFu + 0xFFu) || candidate.stack_pointer > candidate.stack.size())
        return reject("invalid program counter or stack pointer");
    for (std::size_t i = 0; i < candidate.stack_pointer; ++i)
        if (candidate.stack[i] >= candidate.memory_size()) return reject("invalid stack address");
    if (std::any_of(candidate.keys.begin(), candidate.keys.end(), [](auto key){ return key > 1; }) ||
        std::any_of(candidate.previous_keys.begin(), candidate.previous_keys.end(), [](auto key){ return key > 1; }))
        return reject("invalid keypad state");
    std::string rng_text;
    if (!reader.read(rng_size) || rng_size > MaxRngStateSize ||
        !reader.read_string(rng_text, rng_size) || !reader.at_end()) return reject("invalid RNG state length");
    std::istringstream rng_input(rng_text);
    if (!(rng_input >> candidate.rng)) return reject("invalid RNG state");
    rng_input >> std::ws;
    if (!rng_input.eof()) return reject("invalid RNG state trailing data");
    candidate.rom_size_ = size;
    candidate.rom_identity_ = hash;
    candidate.draw_requested = true;
    *this = std::move(candidate);
    return true;
}

bool Chip8::range_ok(std::size_t address, std::size_t count) const {
    return address <= memory_size() && count <= memory_size() - address;
}

void Chip8::fail(std::string message) {
    fault_ = std::move(message);
    stopped_ = true;
    sound_timer = 0;
}

void Chip8::tick_timers() {
    if (delay_timer) --delay_timer;
    if (sound_timer) --sound_timer;
    drew_this_tick_ = false;
}

bool Chip8::sound_active() const { return !stopped_ && sound_timer != 0; }
std::span<const std::uint32_t> Chip8::framebuffer() const {
    return std::span(graphics).first(display_width() * display_height());
}
std::array<std::uint8_t, 16>& Chip8::keypad() { return keys; }

void Chip8::set_key(unsigned key, bool pressed) {
    if (key >= keys.size()) return;
    previous_keys[key] = keys[key];
    keys[key] = static_cast<std::uint8_t>(pressed);
    if (waiting_reg_ >= 0) update_key_wait();
    previous_keys[key] = keys[key];
}

void Chip8::clear_keys() {
    keys.fill(0);
    previous_keys.fill(0);
    waiting_key_ = -1;
}

void Chip8::update_key_wait() {
    if (waiting_key_ < 0) {
        for (unsigned key = 0; key < keys.size(); ++key) {
            if (keys[key] && !previous_keys[key]) {
                waiting_key_ = static_cast<int>(key);
                break;
            }
        }
    } else if (!keys[static_cast<unsigned>(waiting_key_)]) {
        registers[static_cast<unsigned>(waiting_reg_)] = static_cast<std::uint8_t>(waiting_key_);
        waiting_reg_ = waiting_key_ = -1;
        program_counter += 2;
    }
}

bool Chip8::poll_draw_flag() { return std::exchange(draw_requested, false); }

DebugState Chip8::debug_state() const {
    const auto opcode = range_ok(program_counter, 2)
        ? static_cast<std::uint16_t>((memory[program_counter] << 8) | memory[program_counter + 1]) : last_opcode_;
    return {std::span(memory).first(memory_size()), registers, index_register, program_counter,
            stack_pointer, stack, delay_timer, sound_timer, opcode};
}

void Chip8::cycle() {
    if (stopped_) return;
    if (waiting_reg_ >= 0) {
        update_key_wait();
        previous_keys = keys;
        return;
    }
    previous_keys = keys;
    if (!range_ok(program_counter, 2)) { fail("program counter outside memory"); return; }
    const auto opcode = static_cast<std::uint16_t>((memory[program_counter] << 8) | memory[program_counter + 1]);
    if ((opcode & 0xF000) == 0xD000 && quirks_.display_wait && drew_this_tick_) return;
    last_opcode_ = opcode;
    program_counter += 2;
    execute(opcode);
}

void Chip8::skip() {
    if (!range_ok(program_counter, 2)) { fail("skip outside memory"); return; }
    const auto next = static_cast<std::uint16_t>((memory[program_counter] << 8) | memory[program_counter + 1]);
    const unsigned length = xo() && next == 0xF000 ? 4 : 2;
    if (!range_ok(program_counter, length)) { fail("skip outside memory"); return; }
    program_counter += length;
}

void Chip8::clear_display(bool all_planes) {
    if (all_planes) graphics.assign(display_width() * display_height(), 0);
    else for (unsigned i = 0; i < display_width() * display_height(); ++i) graphics[i] &= ~static_cast<std::uint32_t>(planes_);
    draw_requested = true;
}

void Chip8::scroll(int dx, int dy) {
    const auto width = static_cast<int>(display_width()), height = static_cast<int>(display_height());
    // The traversal direction keeps source pixels intact during an in-place scroll.
    for (int row = 0; row < height; ++row) {
        const int y = dy > 0 ? height - 1 - row : row;
        for (int column = 0; column < width; ++column) {
            const int x = dx > 0 ? width - 1 - column : column;
            const int sx = x - dx, sy = y - dy;
            const auto source = (sx >= 0 && sx < width && sy >= 0 && sy < height)
                ? graphics[static_cast<unsigned>(sy * width + sx)] : 0u;
            auto& destination = graphics[static_cast<unsigned>(y * width + x)];
            destination = (destination & ~static_cast<std::uint32_t>(planes_)) | (source & planes_);
        }
    }
    draw_requested = true;
}

void Chip8::draw_sprite(unsigned x, unsigned y, unsigned rows) {
    const auto width = display_width(), height = display_height();
    const unsigned px = registers[x] % width, py = registers[y] % height;
    unsigned bytes_per_row = 1;
    if (!rows && extended()) { rows = 16; bytes_per_row = 2; }
    const unsigned sprite_size = rows * bytes_per_row;
    const unsigned selected = static_cast<unsigned>(planes_ & 1) + static_cast<unsigned>((planes_ >> 1) & 1);
    if (!range_ok(index_register, sprite_size * selected)) { fail("sprite outside memory"); return; }
    bool collision = false;
    unsigned offset = index_register;
    for (unsigned plane = 1; plane <= 2; plane <<= 1) {
        if (!(planes_ & plane)) continue;
        for (unsigned row = 0; row < rows; ++row) {
            const auto dy = py + row;
            if (!quirks_.draw_wraps && dy >= height) continue;
            for (unsigned column = 0; column < bytes_per_row * 8; ++column) {
                if (!(memory[offset + row * bytes_per_row + column / 8] & (0x80 >> (column % 8)))) continue;
                const auto dx = px + column;
                if (!quirks_.draw_wraps && dx >= width) continue;
                auto& pixel = graphics[(dy % height) * width + dx % width];
                collision |= (pixel & plane) != 0;
                pixel ^= plane;
            }
        }
        offset += sprite_size;
    }
    registers[0xF] = static_cast<std::uint8_t>(collision);
    draw_requested = true;
    drew_this_tick_ = true;
}

void Chip8::execute(std::uint16_t opcode) {
    const unsigned x = (opcode >> 8) & 0xF, y = (opcode >> 4) & 0xF;
    const unsigned n = opcode & 0xF, nn = opcode & 0xFF, nnn = opcode & 0xFFF;
    const unsigned vx = registers[x], vy = registers[y];
    auto invalid = [&] {
        std::ostringstream message;
        message << "unsupported opcode 0x" << std::hex << std::uppercase << std::setw(4)
                << std::setfill('0') << opcode << " at 0x" << (program_counter - 2);
        fail(message.str());
    };

    switch (opcode & 0xF000) {
    case 0x0000:
        if (opcode == 0x00E0) clear_display();
        else if (opcode == 0x00EE) {
            if (!stack_pointer) fail("stack underflow");
            else program_counter = stack[--stack_pointer];
        } else if (extended() && (opcode & 0xFFF0) == 0x00C0) scroll(0, static_cast<int>(n));
        else if (xo() && (opcode & 0xFFF0) == 0x00D0) scroll(0, -static_cast<int>(n));
        else if (extended() && opcode == 0x00FB) scroll(4, 0);
        else if (extended() && opcode == 0x00FC) scroll(-4, 0);
        else if (extended() && opcode == 0x00FD) { stopped_ = true; sound_timer = 0; }
        else if (extended() && (opcode == 0x00FE || opcode == 0x00FF)) {
            hires_ = opcode == 0x00FF;
            clear_display(true);
        } else if (opcode == 0x0000) { stopped_ = true; sound_timer = 0; }
        else invalid();
        break;
    case 0x1000: program_counter = nnn; break;
    case 0x2000:
        if (stack_pointer >= stack.size() || !range_ok(program_counter, 2)) fail("stack overflow or invalid return address");
        else { stack[stack_pointer++] = static_cast<std::uint16_t>(program_counter); program_counter = nnn; }
        break;
    case 0x3000: if (vx == nn) skip(); break;
    case 0x4000: if (vx != nn) skip(); break;
    case 0x5000:
        if (n == 0) { if (vx == vy) skip(); }
        else if (xo() && (n == 2 || n == 3)) {
            const unsigned count = x < y ? y - x + 1 : x - y + 1;
            if (!range_ok(index_register, count)) { fail("register transfer outside memory"); break; }
            for (unsigned i = 0; i < count; ++i) {
                const auto reg = x <= y ? x + i : x - i;
                if (n == 2) memory[index_register + i] = registers[reg];
                else registers[reg] = memory[index_register + i];
            }
        } else invalid();
        break;
    case 0x6000: registers[x] = static_cast<std::uint8_t>(nn); break;
    case 0x7000: registers[x] = static_cast<std::uint8_t>(vx + nn); break;
    case 0x8000:
        switch (n) {
        case 0: registers[x] = static_cast<std::uint8_t>(vy); break;
        case 1: case 2: case 3:
            registers[x] = static_cast<std::uint8_t>(n == 1 ? vx | vy : n == 2 ? vx & vy : vx ^ vy);
            if (quirks_.logic_resets_vf) registers[0xF] = 0;
            break;
        case 4: registers[x] = static_cast<std::uint8_t>(vx + vy); registers[0xF] = vx + vy > 255; break;
        case 5: registers[x] = static_cast<std::uint8_t>(vx - vy); registers[0xF] = vx >= vy; break;
        case 6: {
            const unsigned value = quirks_.shift_uses_vy ? vy : vx;
            registers[x] = static_cast<std::uint8_t>(value >> 1);
            registers[0xF] = static_cast<std::uint8_t>(value & 1);
            break;
        }
        case 7: registers[x] = static_cast<std::uint8_t>(vy - vx); registers[0xF] = vy >= vx; break;
        case 0xE: {
            const unsigned value = quirks_.shift_uses_vy ? vy : vx;
            registers[x] = static_cast<std::uint8_t>(value << 1);
            registers[0xF] = static_cast<std::uint8_t>(value >> 7);
            break;
        }
        default: invalid(); break;
        }
        break;
    case 0x9000: if (n != 0) invalid(); else if (vx != vy) skip(); break;
    case 0xA000: index_register = static_cast<std::uint16_t>(nnn); break;
    case 0xB000: program_counter = nnn + registers[quirks_.jump_uses_vx ? x : 0]; break;
    case 0xC000: registers[x] = static_cast<std::uint8_t>((rng() >> 24) & nn); break;
    case 0xD000: draw_sprite(x, y, n); break;
    case 0xE000:
        if (nn == 0x9E) { if (keys[vx & 0xF]) skip(); }
        else if (nn == 0xA1) { if (!keys[vx & 0xF]) skip(); }
        else invalid();
        break;
    case 0xF000:
        switch (nn) {
        case 0x00:
            if (!xo() || x != 0) invalid();
            else if (!range_ok(program_counter, 2)) fail("truncated long index instruction");
            else {
                index_register = static_cast<std::uint16_t>((memory[program_counter] << 8) | memory[program_counter + 1]);
                program_counter += 2;
            }
            break;
        case 0x01:
            if (!xo() || x > 3) invalid();
            else planes_ = static_cast<std::uint8_t>(x);
            break;
        case 0x02:
            if (!xo() || x != 0) invalid();
            else if (!range_ok(index_register, audio_.size())) fail("audio pattern outside memory");
            else std::copy_n(memory.begin() + index_register, audio_.size(), audio_.begin());
            break;
        case 0x07: registers[x] = delay_timer; break;
        case 0x0A:
            waiting_reg_ = static_cast<int>(x);
            waiting_key_ = -1;
            previous_keys = keys;
            program_counter -= 2;
            break;
        case 0x15: delay_timer = static_cast<std::uint8_t>(vx); break;
        case 0x18: sound_timer = static_cast<std::uint8_t>(vx); break;
        case 0x1E:
            if (quirks_.add_i_sets_vf) registers[0xF] = index_register + vx > 0xFFF;
            index_register = static_cast<std::uint16_t>(index_register + vx);
            break;
        case 0x29: index_register = static_cast<std::uint16_t>(FontAddress + (vx & 0xF) * 5); break;
        case 0x30:
            if (!extended()) invalid();
            else index_register = static_cast<std::uint16_t>(BigFontAddress + (vx & 0xF) * 10);
            break;
        case 0x33:
            if (!range_ok(index_register, 3)) fail("BCD store outside memory");
            else {
                memory[index_register] = static_cast<std::uint8_t>(vx / 100);
                memory[index_register + 1] = static_cast<std::uint8_t>(vx / 10 % 10);
                memory[index_register + 2] = static_cast<std::uint8_t>(vx % 10);
            }
            break;
        case 0x3A:
            if (!xo()) invalid();
            else pitch_ = static_cast<std::uint8_t>(vx);
            break;
        case 0x55: case 0x65:
            if (!range_ok(index_register, x + 1)) { fail("register transfer outside memory"); break; }
            for (unsigned i = 0; i <= x; ++i) {
                if (nn == 0x55) memory[index_register + i] = registers[i];
                else registers[i] = memory[index_register + i];
            }
            if (quirks_.memory_increments_i) index_register = static_cast<std::uint16_t>(index_register + x + 1);
            break;
        case 0x75: case 0x85:
            if (!extended() || (!xo() && x > 7)) invalid();
            else if (nn == 0x75) std::copy_n(registers.begin(), x + 1, rpl.begin());
            else std::copy_n(rpl.begin(), x + 1, registers.begin());
            break;
        default: invalid(); break;
        }
        break;
    default: invalid(); break;
    }
}
