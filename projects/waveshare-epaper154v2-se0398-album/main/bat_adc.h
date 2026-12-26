/*
 * 模块：锂电池电压采样（GPIO4 / BAT_ADC，200K/200K，VBAT = Vadc×2）
 * 对齐书法相册与微雪 ESP32-S3-ePaper-1.54。
 */
#pragma once

#include "esp_err.h"
#include <stdbool.h>

esp_err_t bat_adc_init(void);

/** 多次采样取中位后换算电池电压（mV）。失败返回错误且 *out_mv 不变。 */
esp_err_t bat_adc_read_mv(int *out_mv);

/**
 * 临界低电判定（带滞回）：
 * - 跌破 BAT_CRITICAL_MV → 进入低电
 * - 已低电时需升到 BAT_RECOVER_MV 才恢复
 */
bool bat_adc_is_critical(int mv);

bool bat_adc_low_icon_shown(void);
esp_err_t bat_adc_set_low_icon_shown(bool shown);
