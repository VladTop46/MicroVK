#pragma once
#include <cstdint>
#include <cstdio>
namespace mvk {
// Tiny on-screen text for RGB565 framebuffers: 3x5 font (digits, F P S), integer scale, opaque black box behind the text.
static inline uint16_t overlayGlyph(char c) {
    switch (c) {
    case '-':
        return 0b000000111000000;
    case '.':
        return 0b000000000000010;
    case '0':
        return 0b111101101101111;
    case '1':
        return 0b010110010010111;
    case '2':
        return 0b111001111100111;
    case '3':
        return 0b111001111001111;
    case '4':
        return 0b101101111001001;
    case '5':
        return 0b111100111001111;
    case '6':
        return 0b111100111101111;
    case '7':
        return 0b111001010010010;
    case '8':
        return 0b111101111101111;
    case '9':
        return 0b111101111001111;
    case 'F':
        return 0b111100110100100;
    case 'P':
        return 0b111101111100100;
    case 'S':
        return 0b111100111001111;
    default:
        return 0;
    }
}
// Draws s at (x,y); returns the width in pixels. Clipped to the framebuffer.
static inline int overlayText(uint16_t *fb, int w, int h, int x, int y, const char *s,
                              int scale = 2, uint16_t fg = 0xFFFF, uint16_t bg = 0x0000) {
    int n = 0;
    while (s[n])
        ++n;
    const int cw = (3 + 1) * scale, tw = n * cw + scale, th = 5 * scale + 2 * scale;
    for (int j = 0; j < th; ++j) {
        const int py = y + j;
        if (py < 0 || py >= h)
            continue;
        for (int i = 0; i < tw; ++i) {
            const int px = x + i;
            if (px >= 0 && px < w)
                fb[py * w + px] = bg;
        }
    }
    for (int k = 0; k < n; ++k) {
        const uint16_t g = overlayGlyph(s[k]);
        for (int r = 0; r < 5; ++r)
            for (int c = 0; c < 3; ++c)
                if (g >> (14 - (r * 3 + c)) & 1)
                    for (int dy = 0; dy < scale; ++dy)
                        for (int dx = 0; dx < scale; ++dx) {
                            const int px = x + scale + k * cw + c * scale + dx,
                                      py = y + scale + r * scale + dy;
                            if (px >= 0 && px < w && py >= 0 && py < h)
                                fb[py * w + px] = fg;
                        }
    }
    return tw;
}
static inline void overlayFps(uint16_t *fb, int w, int h, float fps) {
    char b[16];
    if (fps < 10.f)
        std::snprintf(b, sizeof b, "%.1f FPS", double(fps));
    else
        std::snprintf(b, sizeof b, "%d FPS", int(fps + .5f));
    overlayText(fb, w, h, 0, 0, b);
}
}
