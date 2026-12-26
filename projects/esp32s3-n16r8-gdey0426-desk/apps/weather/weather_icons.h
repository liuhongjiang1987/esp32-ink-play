/*
 * 模块：按天气图标代码取 24×24 点阵。日落是版式自己的一枚，不在代码表里。
 */
#pragma once

#include <stdint.h>

const uint8_t *weather_icon_bits(int code);
const uint8_t *weather_icon_sunset(void);
