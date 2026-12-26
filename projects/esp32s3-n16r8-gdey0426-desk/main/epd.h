/*
 * 模块：GDEY0426T82 / SSD1677，按佳显示例的刷新。
 * 全刷和底图都是重新初始化，同一幅写入 0x24 和 0x26，再 0xF7。
 * 全刷之后深睡眠。底图不睡眠，留给紧接着的数字局刷。
 * 数字局刷只开那一块窗口：上一帧写入 0x26，新帧写入 0x24，再 0xFF。不重发整屏栅极。
 * 控制器横坐标和画面相反，窗口要换算过去。
 * 接线 BUSY=9 CS=10 MOSI=11 SCK=12 DC=13 RST=14。
 */
#pragma once

#include <stdint.h>

void epd_hw_init(void);
void epd_full(const uint8_t *fb);
/* 和全刷同一序列，但不睡眠。进入番茄钟和按下开始时建立底图。 */
void epd_base(const uint8_t *fb);
/* 已经 0x10 深睡眠。数字局刷不能从睡眠直接开始。 */
int epd_asleep(void);

/* 先把屏上这一帧写入旧缓冲，再把新帧写入新缓冲，用局部波形只推动有变化的点。 */
void epd_stage_previous(const uint8_t *previous);
void epd_commit_next(const uint8_t *next);
/* 菜单和天气的整屏局刷。会重装整屏寄存器。 */
void epd_partial_rect(const uint8_t *previous, const uint8_t *next, int x, int y, int w, int h);
/* 官方窗口局刷。旧图写入 0x26，新图写入 0x24，只限这块矩形。调用前须醒着。 */
void epd_partial_window(const uint8_t *previous, const uint8_t *next, int x, int y, int w, int h);
