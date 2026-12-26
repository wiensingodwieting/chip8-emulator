#pragma once

#include <SDL.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace ui {

using Color = SDL_Color;
constexpr Color background{22, 24, 28, 255};
constexpr Color panel{30, 33, 38, 255};
constexpr Color surface{39, 43, 49, 255};
constexpr Color border{55, 59, 66, 255};
constexpr Color text{230, 233, 238, 255};
constexpr Color muted{151, 159, 171, 255};
constexpr Color accent{126, 184, 245, 255};
constexpr Color green{128, 205, 168, 255};
constexpr Color red{246, 148, 139, 255};

inline Color color(std::uint32_t rgb) {
    return {static_cast<Uint8>(rgb >> 16), static_cast<Uint8>(rgb >> 8),
            static_cast<Uint8>(rgb), 255};
}

inline void fill(SDL_Renderer* renderer, SDL_Rect rect, Color c) {
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(renderer, &rect);
}

inline void outline(SDL_Renderer* renderer, SDL_Rect rect, Color c) {
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderDrawRect(renderer, &rect);
}

inline bool contains(SDL_Rect rect, int x, int y) {
    return x >= rect.x && x < rect.x + rect.w && y >= rect.y && y < rect.y + rect.h;
}

inline std::array<std::uint8_t, 7> glyph(unsigned char ch) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char>(ch - 'a' + 'A');
    switch (ch) {
    case 'A': return {14,17,17,31,17,17,17};
    case 'B': return {30,17,17,30,17,17,30};
    case 'C': return {14,17,16,16,16,17,14};
    case 'D': return {30,17,17,17,17,17,30};
    case 'E': return {31,16,16,30,16,16,31};
    case 'F': return {31,16,16,30,16,16,16};
    case 'G': return {14,17,16,23,17,17,14};
    case 'H': return {17,17,17,31,17,17,17};
    case 'I': return {14,4,4,4,4,4,14};
    case 'J': return {7,2,2,2,18,18,12};
    case 'K': return {17,18,20,24,20,18,17};
    case 'L': return {16,16,16,16,16,16,31};
    case 'M': return {17,27,21,21,17,17,17};
    case 'N': return {17,25,21,19,17,17,17};
    case 'O': return {14,17,17,17,17,17,14};
    case 'P': return {30,17,17,30,16,16,16};
    case 'Q': return {14,17,17,17,21,18,13};
    case 'R': return {30,17,17,30,20,18,17};
    case 'S': return {15,16,16,14,1,1,30};
    case 'T': return {31,4,4,4,4,4,4};
    case 'U': return {17,17,17,17,17,17,14};
    case 'V': return {17,17,17,17,17,10,4};
    case 'W': return {17,17,17,21,21,21,10};
    case 'X': return {17,17,10,4,10,17,17};
    case 'Y': return {17,17,10,4,4,4,4};
    case 'Z': return {31,1,2,4,8,16,31};
    case '0': return {14,17,19,21,25,17,14};
    case '1': return {4,12,4,4,4,4,14};
    case '2': return {14,17,1,2,4,8,31};
    case '3': return {30,1,1,14,1,1,30};
    case '4': return {2,6,10,18,31,2,2};
    case '5': return {31,16,16,30,1,1,30};
    case '6': return {6,8,16,30,17,17,14};
    case '7': return {31,1,2,4,8,8,8};
    case '8': return {14,17,17,14,17,17,14};
    case '9': return {14,17,17,15,1,2,12};
    case ' ': return {};
    case ':': return {0,4,4,0,4,4,0};
    case ';': return {0,4,4,0,4,4,8};
    case '.': return {0,0,0,0,0,6,6};
    case ',': return {0,0,0,0,0,6,4};
    case '/': return {1,2,2,4,8,8,16};
    case '\\': return {16,8,8,4,2,2,1};
    case '-': return {0,0,0,31,0,0,0};
    case '_': return {0,0,0,0,0,0,31};
    case '+': return {0,4,4,31,4,4,0};
    case '=': return {0,0,31,0,31,0,0};
    case '*': return {0,21,14,31,14,21,0};
    case '!': return {4,4,4,4,4,0,4};
    case '[': return {14,8,8,8,8,8,14};
    case ']': return {14,2,2,2,2,2,14};
    case '(': return {2,4,8,8,8,4,2};
    case ')': return {8,4,2,2,2,4,8};
    case '<': return {2,4,8,16,8,4,2};
    case '>': return {8,4,2,1,2,4,8};
    case '#': return {10,31,10,10,31,10,0};
    case '%': return {17,2,4,8,16,17,0};
    case '@': return {14,17,23,21,23,16,14};
    default: return {14,17,1,2,4,0,4};
    }
}

inline std::string displayable(std::string_view value) {
    std::string result;
    for (unsigned char c : value) {
        if (c < 128) result += c;
        else if ((c & 0xC0u) != 0x80u) result += '?';
    }
    return result;
}

class Font {
public:
    explicit Font(SDL_Renderer* renderer) : renderer_(renderer) {
        constexpr int width = 96 * 6;
        std::array<std::uint32_t, width * 8> pixels{};
        for (unsigned int c = 32; c < 128; ++c) {
            const auto rows = glyph(static_cast<unsigned char>(c));
            for (int y = 0; y < 7; ++y)
                for (int x = 0; x < 5; ++x)
                    if (rows[y] & (1u << (4 - x)))
                        pixels[y * width + (c - 32) * 6 + x] = 0xFFFFFFFFu;
        }
        atlas_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888,
                                   SDL_TEXTUREACCESS_STATIC, width, 8);
        if (atlas_) {
            SDL_UpdateTexture(atlas_, nullptr, pixels.data(), width * sizeof(pixels[0]));
            SDL_SetTextureBlendMode(atlas_, SDL_BLENDMODE_BLEND);
        }
    }
    ~Font() { if (atlas_) SDL_DestroyTexture(atlas_); }
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    void draw(int x, int y, std::string_view value, Color c = text,
              int scale = 2, int max_width = 0) const {
        auto s = displayable(value);
        if (max_width > 0) {
            const auto cap = static_cast<std::size_t>(max_width / (6 * scale));
            if (s.size() > cap) {
                s.resize(cap);
                if (cap >= 3) s.replace(cap - 3, 3, "...");
            }
        }
        if (atlas_) SDL_SetTextureColorMod(atlas_, c.r, c.g, c.b);
        for (unsigned char ch : s) {
            if (ch < 32 || ch > 127) ch = '?';
            if (atlas_) {
                const SDL_Rect source{(ch - 32) * 6, 0, 5, 7};
                const SDL_Rect dest{x, y, 5 * scale, 7 * scale};
                SDL_RenderCopy(renderer_, atlas_, &source, &dest);
            } else {
                const auto rows = glyph(ch);
                for (int row = 0; row < 7; ++row)
                    for (int col = 0; col < 5; ++col)
                        if (rows[row] & (1u << (4 - col)))
                            fill(renderer_, {x + col * scale, y + row * scale, scale, scale}, c);
            }
            x += 6 * scale;
        }
    }
private:
    SDL_Renderer* renderer_;
    SDL_Texture* atlas_ = nullptr;
};

} // namespace ui
