/*
 * 模块：锁屏后的主控深睡。
 * 画面由墨水屏自己保持。定时醒来换卡，编码器任一脚变化则醒来回菜单。
 */
#pragma once

#include <stdint.h>

/* 记下这次是从锁屏睡下去的，并保存当前卡号。深睡醒来后还能读到。 */
void power_lock_mark(int card_id);
/* 清掉锁屏深睡标记。回到菜单或冷启动走普通流程时调用。 */
void power_lock_clear(void);
/* 上次是从锁屏深睡醒来。 */
int power_lock_armed(void);
/* 深睡前保存的卡号，没有则 0。 */
int power_lock_card_id(void);

/* 定时醒来，并且不是编码器把机器叫醒。 */
int power_woke_timer(void);
/* 编码器转动或按下把机器叫醒。 */
int power_woke_encoder(void);

/*
 * 关掉射频后进入深睡。sleep_us 为定时醒来间隔。
 * 编码器 CLK/DT/SW 空闲为高时，任一脚拉低即醒。函数不返回。
 */
void power_lock_sleep(uint64_t sleep_us);
