#include "gui.h"

#include <Arduino.h>

namespace gui {

namespace {

// Hand-placed star field for a 64x32 screen
struct Pt {
    int8_t x, y;
};
const Pt kStars[] = {{3, 4},   {11, 22}, {17, 9},  {24, 28}, {29, 3},  {36, 17}, {41, 26},
                     {46, 6},  {52, 14}, {58, 3},  {61, 24}, {7, 15},  {33, 10}, {55, 29},
                     {20, 18}, {49, 21}, {14, 2},  {39, 1}};
constexpr int kStarCount = sizeof kStars / sizeof kStars[0];

constexpr uint32_t kFrameMs = 40;  // 25 frames a second

bool frameWait(uint32_t start, uint32_t frame, bool (*skip)())
{
    while (millis() - start < frame * kFrameMs) {
        if (skip && skip()) {
            return true;
        }
        delay(5);
    }
    return skip && skip();
}

// Twinkle pattern: each star flares briefly on its own rhythm
bool twinkles(int i, uint32_t frame) { return ((frame + i * 7) % (17 + i % 5)) < 3; }

void drawShootingStar(U8G2 &d, float hx, float hy, float dx, float dy)
{
    // Head
    d.drawPixel(static_cast<int>(hx), static_cast<int>(hy));
    d.drawPixel(static_cast<int>(hx) + 1, static_cast<int>(hy));
    d.drawPixel(static_cast<int>(hx), static_cast<int>(hy) + 1);
    // Tail: solid near the head, thinning out further back
    for (int k = 1; k <= 14; k++) {
        if (k > 6 && (k % 2)) {
            continue;
        }
        if (k > 10 && (k % 4)) {
            continue;
        }
        d.drawPixel(static_cast<int>(hx - dx * k), static_cast<int>(hy - dy * k));
    }
}

void centreStr(U8G2 &d, int y, const char *s)
{
    d.drawStr((64 - d.getStrWidth(s)) / 2, y, s);
}

}  // namespace

void drawStar(U8G2 &d, int x, int y, bool big)
{
    d.drawPixel(x, y);
    if (big) {
        d.drawPixel(x - 1, y);
        d.drawPixel(x + 1, y);
        d.drawPixel(x, y - 1);
        d.drawPixel(x, y + 1);
    }
}

void drawHeart(U8G2 &d, int cx, int cy, int r)
{
    d.drawDisc(cx - r, cy, r);
    d.drawDisc(cx + r, cy, r);
    d.drawTriangle(cx - 2 * r - 1, cy + 1, cx + 2 * r + 1, cy + 1, cx, cy + 2 * r + 3);
}

void drawTwinklingSky(U8G2 &d, uint32_t frame, int count)
{
    for (int i = 0; i < count && i < kStarCount; i++) {
        drawStar(d, kStars[i].x, kStars[i].y, twinkles(i, frame));
    }
}

void playSplash(U8G2 &d, bool (*skip)())
{
    const uint32_t start = millis();
    uint32_t f = 0;

    // 1. Stars appear one by one and start to twinkle (~2.4 s)
    for (; f < 60; f++) {
        d.clearBuffer();
        drawTwinklingSky(d, f, 1 + static_cast<int>(f / 3));
        d.sendBuffer();
        if (frameWait(start, f + 1, skip)) return;
    }

    // 2. Shooting star from top right to bottom left (~1 s), then a sparkle
    const float x0 = 70, y0 = -3, x1 = -12, y1 = 30;
    const int steps = 24;
    const float dx = (x1 - x0) / steps, dy = (y1 - y0) / steps;
    for (int s = 0; s <= steps + 8; s++, f++) {
        d.clearBuffer();
        drawTwinklingSky(d, f, kStarCount);
        if (s <= steps) {
            drawShootingStar(d, x0 + dx * s, y0 + dy * s, dx / 2.0f, dy / 2.0f);
        }
        d.sendBuffer();
        if (frameWait(start, f + 1, skip)) return;
    }

    // 3. Title over the twinkling sky (~3.2 s)
    for (int s = 0; s < 80; s++, f++) {
        d.clearBuffer();
        drawTwinklingSky(d, f, kStarCount);
        d.setDrawColor(0);
        d.drawBox(6, 0, 52, 32);  // clear a panel behind the text
        d.setDrawColor(1);
        d.setFont(u8g2_font_helvB08_tr);
        centreStr(d, 9, "Gemma's");
        d.setFont(u8g2_font_5x7_tr);
        centreStr(d, 20, "Telescope");
        centreStr(d, 29, "Tracker");
        d.sendBuffer();
        if (frameWait(start, f + 1, skip)) return;
    }

    // 4. Beating heart and "Love Benjam" (~3 s)
    for (int s = 0; s < 75; s++, f++) {
        d.clearBuffer();
        drawTwinklingSky(d, f, kStarCount);
        d.setDrawColor(0);
        d.drawBox(3, 0, 58, 32);
        d.setDrawColor(1);
        const bool beat = (s % 20) < 4 || ((s % 20) >= 6 && (s % 20) < 9);  // lub-dub
        drawHeart(d, 32, 6, beat ? 4 : 3);
        d.setFont(u8g2_font_5x8_tf);
        centreStr(d, 29, "Love Benjam");
        d.sendBuffer();
        if (frameWait(start, f + 1, skip)) return;
    }
}

}  // namespace gui
