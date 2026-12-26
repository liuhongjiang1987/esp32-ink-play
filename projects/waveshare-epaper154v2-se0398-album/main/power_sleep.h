/*
 * 模块：睡眠（对齐书法相册）
 * - 日常：深睡 + 定时自动翻页 + BOOT 唤醒
 * - 低电：深睡 / 切 VBAT
 */
#pragma once

#include <stdint.h>

/** 深睡；sleep_us=0 仅 BOOT 唤醒，>0 另加定时 */
void power_sleep_enter_deep(uint64_t sleep_us);
