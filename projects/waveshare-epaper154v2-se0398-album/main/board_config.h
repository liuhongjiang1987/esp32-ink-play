/*
 * 模块：板级引脚 —— 微雪 ESP32-S3-ePaper-1.54 V2 + 外接 SE0398 A0
 * 24pin 插座沿用原 EPD SPI/控制脚；电源脚与 calligraphy-album 一致。
 */
#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "hal/adc_types.h"

/* 华为 SE0398 可视区：768×552，2bpp 四色 */
#define EPD_WIDTH           768
#define EPD_HEIGHT          552
#define EPD_ROW_BYTES       (EPD_WIDTH / 4)
#define EPD_FRAME_BYTES     (EPD_ROW_BYTES * EPD_HEIGHT)

#define EPD_SPI_HOST        SPI2_HOST
#define EPD_SPI_HZ          (500 * 1000)  /* 转接排线宜偏低速 */

#define EPD_PIN_DC          GPIO_NUM_10
#define EPD_PIN_CS          GPIO_NUM_11
#define EPD_PIN_SCK         GPIO_NUM_12
#define EPD_PIN_MOSI        GPIO_NUM_13
#define EPD_PIN_RST         GPIO_NUM_9
#define EPD_PIN_BUSY        GPIO_NUM_8

/* EPD 3V3：低开；VBAT：高开（USB 供电时也打开，避免锁存异常） */
#define EPD_PIN_PWR         GPIO_NUM_6
#define VBAT_PIN_PWR        GPIO_NUM_17
#define AUDIO_PIN_PWR       GPIO_NUM_42

/* 电池电压：GPIO4 / ADC1_CH3，分压 200K/200K → VBAT = Vadc × 2 */
#define BAT_ADC_PIN         GPIO_NUM_4
#define BAT_ADC_CHANNEL     ADC_CHANNEL_3
#define BAT_ADC_DIVIDER_RATIO 2
#define BAT_CRITICAL_MV     3400
#define BAT_RECOVER_MV      3600

/* 板载 TF：1-bit SDMMC（微雪文档 SD_CLK/CMD/D0） */
#define SD_PIN_CLK          GPIO_NUM_39
#define SD_PIN_CMD          GPIO_NUM_41 /* 丝印 SD_MOSI */
#define SD_PIN_D0           GPIO_NUM_40 /* 丝印 SD_MISO */

/* BOOT 键：低有效，内部上拉 */
#define BOOT_PIN            GPIO_NUM_0

/* A0 像素码：本屏实测 2=黄、3=红（教父大红底曾被编成 2 却显示为黄） */
#define EPD_BLACK           0
#define EPD_WHITE           1
#define EPD_YELLOW          2
#define EPD_RED             3

/* SD 图库：照片只在卡上；Flash 仅嵌 2 张状态保底帧
 * 布局与 NAS published 一致：photoframe/<album_id>/<frame_id>.bin */
#define GALLERY_MOUNT       "/sdcard"
#define GALLERY_DIR         GALLERY_MOUNT "/epd"           /* legacy 连续编号 */
#define GALLERY_MAX         32
#define PF_ROOT_DIR         GALLERY_MOUNT "/photoframe"
#define PF_MANIFEST_PATH    PF_ROOT_DIR "/manifest.json"   /* 同步用；翻页不读 */
#define PF_ALBUMS_LIST_PATH PF_ROOT_DIR "/albums.lst"      /* 切专辑用；一行一个 album id */
#define PF_FRAMES_DIR       PF_ROOT_DIR "/frames"          /* 旧扁平布局回退 */
/* 本地帧：photoframe/<album>/0000.bin …（与 NAS manifest 数组顺序一致） */

/* 电源/交互：白天 9:00～18:00 每 30 分钟自动下一张；其余时段不自动翻 */
#define GALLERY_AUTO_SEC        1800   /* 白天自动翻页间隔（秒） */
#define GALLERY_INTERACTIVE_MS  30000  /* 按键后保持可交互 */

/* BOOT：短按/双击看松开；双击窗 0.4s；长按按住 ≥ 此时长 */
#define BTN_DOUBLE_MS       400
#define BTN_LONG_MS         900
#define BTN_LISTEN_MS       1200
