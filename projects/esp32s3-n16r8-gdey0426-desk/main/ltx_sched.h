/*
 * 模块：书法换字的时刻计算。每天 7 点到 20 点（含）的每个整点算一步，其余时刻不算。
 * 不碰时钟硬件，方便在电脑上对一下跨天、缺号窗口和长时间断电。
 */
#pragma once

#include <stdint.h>

/* 1970-01-01 起的天数。 */
int ltx_civil_days(int year, int month, int day);

/* 窗口内返回「天数 * 24 + 小时」，窗口外返回 0。 */
uint32_t ltx_slot(int year, int month, int day, int hour);

/*
 * 从上次记下的整点走到现在，数中间经过的窗口整点。
 * prev 为 0、now 不比 prev 晚、或间隔超过 400 天时返回 0，由调用方另作处理。
 */
int ltx_steps(uint32_t prev, uint32_t now);
