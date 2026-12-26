/*
 * 模块：番茄钟画面。
 * 左侧是整幅番茄海报。右侧是一块：上面三档分段条，下面剩余时间。
 * 选中项黑底白字。没有进度条。
 */
#pragma once

#include <stdint.h>

/* mode：0 专注 25 分钟，1 短休 5 分钟，2 长休 15 分钟。seconds 是要画的剩余秒。 */
void pomodoro_draw(uint8_t *fb, int mode, int seconds);
/* 数字占用的固定矩形。倒计时只局部刷新这块。 */
void pomodoro_time_bounds(int *x, int *y, int *w, int *h);
/* 三档和数字一起的矩形。换档只局部刷新这块，不碰左侧插图。 */
void pomodoro_ui_bounds(int *x, int *y, int *w, int *h);
