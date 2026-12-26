/*
 * 模块：菜单闲置后的锁屏画面。公开版只用板上的兜底卡。
 */
#pragma once

#include <stdint.h>

/* 公开版不向外部取卡。始终返回 0，画面走兜底卡。 */
int slide_fetch(int except_id);
/* 把当前锁屏画面铺进整屏。 */
void slide_draw(uint8_t *fb);
/* 当前卡编号。兜底卡记为 0。 */
int slide_id(void);
