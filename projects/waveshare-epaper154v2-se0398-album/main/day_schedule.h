/*
 * 模块：白天自动翻页时段（北京时间 9:00～18:00，每 30 分钟）
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/** 设置 TZ=CST-8；系统时间是否已可用（年份 ≥ 2024） */
bool day_schedule_time_valid(void);

/** 当前是否在自动翻页窗口 [9:00, 18:00) */
bool day_schedule_auto_flip_allowed(void);

/**
 * 距下次应醒来的秒数：
 * - 窗口内：最多 GALLERY_AUTO_SEC，且不超过 18:00
 * - 窗口外：睡到下一个 9:00
 * - 无可靠时钟：回退 GALLERY_AUTO_SEC
 */
uint32_t day_schedule_sleep_sec(void);
