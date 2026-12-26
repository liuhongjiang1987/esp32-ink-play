/*
 * 模块：连上 Wi-Fi，用 SNTP 把系统时间拨到北京时间。
 * 没对上时，画面继续用样例日期，不把 1970 年画上去。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* 先连 Wi-Fi，时间无效时再 SNTP。最多等约 20 秒。时间可用时返回 true。 */
bool clock_sync(void);

/* 已对时才写入「2026年12月1日」和「23:45」。 */
bool clock_format(char *date, size_t date_n, char *hm, size_t hm_n);

/* 北京时间的小时 0–23。还没对上时返回 -1。 */
int clock_hour(void);

/* 深睡前断开并停掉 Wi-Fi。下次 clock_sync 会重新打开。 */
void clock_radio_stop(void);
