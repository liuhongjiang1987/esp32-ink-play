/*
 * 模块：SE0398 2bpp 绘图（Public Domain font8x8_basic）
 */
#include "ui_text.h"

#include <string.h>

#include "board_config.h"
#include "font8x8.inc"

void ui_fb_clear_white(uint8_t *fb, size_t len)
{
    if (fb && len) {
        memset(fb, 0x55, len);
    }
}

void ui_fb_set_pixel(uint8_t *fb, int x, int y, uint8_t color)
{
    if (!fb || x < 0 || y < 0 || x >= EPD_WIDTH || y >= EPD_HEIGHT) {
        return;
    }
    const size_t i = (size_t)y * EPD_ROW_BYTES + (size_t)(x / 4);
    const int shift = 6 - 2 * (x % 4);
    fb[i] = (uint8_t)((fb[i] & ~(0x3u << shift)) | ((color & 0x3u) << shift));
}

void ui_fb_fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t color)
{
    if (!fb || w <= 0 || h <= 0) {
        return;
    }
    for (int yy = y; yy < y + h; ++yy) {
        for (int xx = x; xx < x + w; ++xx) {
            ui_fb_set_pixel(fb, xx, yy, color);
        }
    }
}

void ui_fb_hline(uint8_t *fb, int x, int y, int w, uint8_t color)
{
    ui_fb_fill_rect(fb, x, y, w, 1, color);
}

void ui_fb_vline(uint8_t *fb, int x, int y, int h, uint8_t color)
{
    ui_fb_fill_rect(fb, x, y, 1, h, color);
}

int ui_fb_font_height(int scale)
{
    if (scale < 1) {
        scale = 1;
    }
    return 8 * scale;
}

int ui_fb_text_width(const char *text, int scale)
{
    if (!text) {
        return 0;
    }
    if (scale < 1) {
        scale = 1;
    }
    int max_w = 0;
    int line_w = 0;
    const int advance = 8 * scale;
    for (const char *p = text; *p; ++p) {
        if (*p == '\n') {
            if (line_w > max_w) {
                max_w = line_w;
            }
            line_w = 0;
            continue;
        }
        line_w += advance;
    }
    return line_w > max_w ? line_w : max_w;
}

static void draw_char(uint8_t *fb, int x, int y, char c, int scale, uint8_t color)
{
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const uint8_t *g = FONT8X8[c - 0x20];
    for (int row = 0; row < 8; row++) {
        const uint8_t bits = g[row];
        for (int col = 0; col < 8; col++) {
            if (bits & (0x80 >> col)) {
                for (int sy = 0; sy < scale; sy++) {
                    for (int sx = 0; sx < scale; sx++) {
                        ui_fb_set_pixel(fb, x + col * scale + sx, y + row * scale + sy, color);
                    }
                }
            }
        }
    }
}

int ui_fb_draw_text_color(uint8_t *fb, int x, int y, const char *text, int scale, uint8_t color)
{
    if (!fb || !text) {
        return x;
    }
    if (scale < 1) {
        scale = 1;
    }
    int cx = x;
    const int advance = 8 * scale;
    for (const char *p = text; *p; p++) {
        if (*p == '\n') {
            cx = x;
            y += ui_fb_font_height(scale) + scale;
            continue;
        }
        draw_char(fb, cx, y, *p, scale, color);
        cx += advance;
    }
    return cx;
}

int ui_fb_draw_text(uint8_t *fb, int x, int y, const char *text, int scale)
{
    return ui_fb_draw_text_color(fb, x, y, text, scale, EPD_BLACK);
}
