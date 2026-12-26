/*
 * 模块：从 NAS HTTP 拉取 published/ 到 TF（与 Web 同结构）
 */
#pragma once

#include "esp_err.h"
#include <stdbool.h>

/** 连接 Wi-Fi，按 manifest 增量下载缺帧，写本地 manifest；失败不毁掉已有图库。
 *  同步中若 BOOT 按下则尽快中止（ESP_ERR_INVALID_STATE），以便立刻响应翻页。 */
esp_err_t nas_sync_run(void);

/** 距上次成功同步是否已超过 interval_sec（无记录视为需要同步）。 */
bool nas_sync_due(unsigned interval_sec);
