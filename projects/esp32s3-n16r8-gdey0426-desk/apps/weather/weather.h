/*
 * 模块：待机天气这一屏。画面从一份天气数据画出，数据来自 NAS 的 JSON。
 */
#pragma once

#include <stdint.h>

/* 开机后在后台对时并读农历。天气等进入天气页再向 NAS 要。 */
void weather_warm(void);
/* 后台这一轮已经结束。失败也算结束。 */
int weather_warm_done(void);

/* 读取 NAS 上的 weather.json。1 表示内容变了，0 表示没变，-1 表示失败并保持原画面。 */
int weather_fetch(void);

/* 按板子当前时间向 UAPI 要农历月日和节日。失败时保留上一次的文字。 */
void weather_lunar_fetch(void);

void weather_draw(uint8_t *fb, const uint8_t *ltx, unsigned ltx_len,
                  const char *date, const char *hm);
