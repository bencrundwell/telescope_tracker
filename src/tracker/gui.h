#pragma once
// Gemma's Telescope Tracker: OLED graphics (64x32 SSD1306).

#include <U8g2lib.h>

namespace gui {

// Start-up animation: stars appear and twinkle, a shooting star crosses, the title,
// then a beating heart with "Love Benjam". About 10 s. Returns early if skip() returns true.
void playSplash(U8G2 &d, bool (*skip)());

// Small drawing helpers shared with the main screens
void drawStar(U8G2 &d, int x, int y, bool big);   // 1 px or a small 5 px twinkle
void drawHeart(U8G2 &d, int cx, int cy, int r);  // r = lobe radius (2..4)
void drawTwinklingSky(U8G2 &d, uint32_t frame, int count);  // background star field

}  // namespace gui
