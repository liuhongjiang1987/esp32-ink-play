/*
 * 模块：2bpp 帧缓冲绘图（色码 0黑 1白 2黄 3红）
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

void ui_fb_clear_white(uint8_t *fb, size_t len);
void ui_fb_set_pixel(uint8_t *fb, int x, int y, uint8_t color);
void ui_fb_fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t color);
void ui_fb_hline(uint8_t *fb, int x, int y, int w, uint8_t color);
void ui_fb_vline(uint8_t *fb, int x, int y, int h, uint8_t color);
int ui_fb_font_height(int scale);
int ui_fb_text_width(const char *text, int scale);
int ui_fb_draw_text(uint8_t *fb, int x, int y, const char *text, int scale);
int ui_fb_draw_text_color(uint8_t *fb, int x, int y, const char *text, int scale, uint8_t color);
