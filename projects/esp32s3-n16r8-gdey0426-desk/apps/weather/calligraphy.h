/*
 * 模块：从 ltx 分区读兰亭序单字，7:00–20:00 每个整点换下一个。
 * 缺号不在字库里，序号往下走就会跳过。序号和上次整点记在 NVS，重启后续着换。
 * 窗口之外保持当前这个字。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 读出当前字，并在整点已过时前进一步。字没准备好时指针为空。 */
void calligraphy_prepare(void);

const uint8_t *calligraphy_bits(void);
unsigned calligraphy_len(void);

/* 整点到了就换字并重新解码。返回 true 时调用方要全刷。 */
bool calligraphy_poll(void);
