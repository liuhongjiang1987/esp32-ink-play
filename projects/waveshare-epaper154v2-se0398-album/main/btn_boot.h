/*
 * 模块：BOOT 手势
 *   短按 → 下一张；双击 → 上一张；长按 → 下一专辑
 *   深睡唤醒：叫醒那一次短按不翻页，可紧接着再按
 */
#pragma once

typedef enum {
    BTN_GESTURE_NONE = 0,
    BTN_GESTURE_SHORT_NEXT,
    BTN_GESTURE_DOUBLE_PREV,
    BTN_GESTURE_LONG_NEXT_ALBUM,
} btn_gesture_t;

typedef enum {
    BTN_WAKE_NONE = 0,
    BTN_WAKE_BOOT,
} btn_wake_src_t;

/** listen 行为：默认松开短按立即返回；WAIT_DOUBLE 则等双击窗再确认短按 */
typedef enum {
    BTN_LISTEN_DEFAULT = 0,
    BTN_LISTEN_WAIT_DOUBLE = 1,
} btn_listen_mode_t;

/** 在 listen_ms 内听 BOOT；wake=BTN_WAKE_BOOT 表示由深睡 BOOT 唤醒后继续辨手势 */
btn_gesture_t btn_boot_listen(int listen_ms, btn_wake_src_t wake);

/** 同上，可指定是否为双击等待短按 */
btn_gesture_t btn_boot_listen_ex(int listen_ms, btn_wake_src_t wake, btn_listen_mode_t mode);
