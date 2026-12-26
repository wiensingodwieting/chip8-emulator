#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <random>
#include <span>
#include <string>
#include <vector>

enum class Chip8Profile : std::uint8_t { Original, Modern, SuperChip, XoChip };

struct Quirks {
    bool shift_uses_vy = false;
    bool memory_increments_i = false;
    bool logic_resets_vf = false;
    bool draw_wraps = false;
    bool add_i_sets_vf = false;
    bool jump_uses_vx = true;
    bool display_wait = false;
};

struct DebugState {
    std::span<const std::uint8_t> memory;
    std::array<std::uint8_t, 16> registers;
    std::uint16_t index_register;
    std::uint32_t program_counter;
    std::uint8_t stack_pointer;
    std::array<std::uint16_t, 16> stack;
    std::uint8_t delay_timer, sound_timer;
    std::uint16_t opcode;
};

class Chip8 {
public:
    static constexpr unsigned VIDEO_WIDTH = 64;
    static constexpr unsigned VIDEO_HEIGHT = 32;
    static constexpr unsigned MAX_VIDEO_WIDTH = 128;
    static constexpr unsigned MAX_VIDEO_HEIGHT = 64;

    Chip8();
    void reset();
    bool load_rom(const std::filesystem::path& path);
    bool save_state(const std::filesystem::path& path, std::string* error = nullptr) const;
    bool load_state(const std::filesystem::path& path, std::string* error = nullptr);
    void cycle();
    void tick_timers();
    [[nodiscard]] bool sound_active() const;
    [[nodiscard]] Quirks quirks() const { return quirks_; }
    void set_quirks(Quirks quirks) { quirks_ = quirks; }
    void set_profile(Chip8Profile profile);
    [[nodiscard]] Chip8Profile profile() const { return profile_; }
    [[nodiscard]] unsigned display_width() const { return hires_ ? MAX_VIDEO_WIDTH : VIDEO_WIDTH; }
    [[nodiscard]] unsigned display_height() const { return hires_ ? MAX_VIDEO_HEIGHT : VIDEO_HEIGHT; }
    [[nodiscard]] std::span<const std::uint32_t> framebuffer() const;
    [[nodiscard]] std::array<std::uint8_t, 16>& keypad();
    void set_key(unsigned key, bool pressed);
    void clear_keys();
    bool poll_draw_flag();
    [[nodiscard]] bool stopped() const { return stopped_; }
    [[nodiscard]] const std::string& fault() const { return fault_; }
    [[nodiscard]] DebugState debug_state() const;
    [[nodiscard]] const std::array<std::uint8_t, 16>& audio_pattern() const { return audio_; }
    [[nodiscard]] std::uint8_t audio_pitch() const { return pitch_; }

private:
    std::vector<std::uint8_t> memory;
    std::array<std::uint8_t, 16> registers{};
    std::uint16_t index_register{};
    std::uint32_t program_counter{0x200};
    std::uint8_t stack_pointer{};
    std::array<std::uint16_t, 16> stack{};
    std::uint8_t delay_timer{}, sound_timer{};
    std::vector<std::uint32_t> graphics;
    std::array<std::uint8_t, 16> keys{}, previous_keys{};
    std::array<std::uint8_t, 16> rpl{}, audio_{};
    std::uint8_t pitch_{64};
    bool draw_requested{true}, hires_{false}, drew_this_tick_{false}, stopped_{false};
    std::uint8_t planes_{1};
    int waiting_reg_{-1}, waiting_key_{-1};
    std::uint16_t last_opcode_{};
    std::size_t rom_size_{};
    std::uint64_t rom_identity_{};
    Chip8Profile profile_{Chip8Profile::Modern};
    Quirks quirks_{};
    std::string fault_;
    std::mt19937 rng;

    [[nodiscard]] bool extended() const { return profile_ == Chip8Profile::SuperChip || xo(); }
    [[nodiscard]] bool xo() const { return profile_ == Chip8Profile::XoChip; }
    [[nodiscard]] std::size_t memory_size() const { return memory.size(); }
    [[nodiscard]] bool range_ok(std::size_t address, std::size_t count) const;
    void fail(std::string message);
    void execute(std::uint16_t opcode);
    void skip();
    void scroll(int dx, int dy);
    void draw_sprite(unsigned x, unsigned y, unsigned rows);
    void clear_display(bool all_planes = false);
    void update_key_wait();
};
