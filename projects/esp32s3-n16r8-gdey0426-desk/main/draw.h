/*
 * 模块：800×480 黑白缓冲区上的画点、字、图标和疏密灰。
 * 极性与屏幕一致：1 为白，0 为黑，字节内高位是左边的点。
 */
#pragma once

#include <stdint.h>

#include "lvgl/lvgl.h"

#define FB_W 800
#define FB_H 480
#define FB_STRIDE (FB_W / 8)
#define FB_BYTES (FB_STRIDE * FB_H)

extern const lv_font_t oppo_regular_20;
extern const lv_font_t oppo_regular_22;
extern const lv_font_t oppo_regular_24;
extern const lv_font_t oppo_bold_22;
extern const lv_font_t oppo_light_108;
extern const lv_font_t oppo_light_144;
extern const lv_font_t fz_xiaobiaosong_56;
extern const lv_font_t fz_xiaobiaosong_28;

void fb_clear(uint8_t *fb);
int fb_text(uint8_t *fb, const lv_font_t *font, int x, int y_top, const char *utf8);
/* white 为 1 时把字画成白，用在已经铺黑的按钮上。 */
int fb_text_ink(uint8_t *fb, const lv_font_t *font, int x, int y_top, const char *utf8, int white);
int fb_text_width(const lv_font_t *font, const char *utf8);
void fb_fill(uint8_t *fb, int x, int y, int w, int h, int black);
/* 把矩形里的墨和纸对调。选中的菜单格用它反白。 */
void fb_invert_rect(uint8_t *fb, int x, int y, int w, int h);
void fb_rect(uint8_t *fb, int x, int y, int w, int h);
void fb_ring(uint8_t *fb, int x, int y, int diameter, int stroke);
void fb_disc(uint8_t *fb, int cx, int cy, int r);
/* 整幅 C1B1 等比缩进矩形，不裁切。只铺墨，纸保持缓冲区里原来的白。 */
void fb_c1b1_fit(uint8_t *fb, const uint8_t *bin, unsigned len, int x, int y, int w, int h);
/* 把 C1B1 拉满矩形。获焦笔触要盖住字，不能留白边。 */
void fb_c1b1_fill(uint8_t *fb, const uint8_t *bin, unsigned len, int x, int y, int w, int h);
void fb_icon(uint8_t *fb, int x, int y, int side, const uint8_t *bits24);
void fb_pill(uint8_t *fb, int x, int y, int w, int h, int solid, int thresh);
void fb_calligraphy(uint8_t *fb, const uint8_t *bin, unsigned len);
