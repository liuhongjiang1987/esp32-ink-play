/*
 * 模块：GDEY0426T82 的全刷和局刷。
 * 横向扫描和稿子相反，写入前每一行左右翻转，所以控制器 X=0 是画面右沿。
 * 全刷和底图：硬复位、0x12、初始化、同一幅写入 0x24 和 0x26、0xF7。全刷再 0x10。
 * 数字局刷走示例的窗口 0xFF：短复位，不重发整屏栅极，只写这一块的 0x24。
 * EPD_ROTATE_180：先把逻辑帧缓冲旋转 180°，再走原有控制器坐标换算。
 */
#include "epd.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PIN_BUSY 9
#define PIN_CS 10
#define PIN_MOSI 11
#define PIN_SCK 12
#define PIN_DC 13
#define PIN_RST 14

#define EPD_W 800
#define EPD_H 480
#define ROW_BYTES (EPD_W / 8)

#ifndef EPD_ROTATE_180
#define EPD_ROTATE_180 1
#endif

static const char *TAG = "desk-epd";
static spi_device_handle_t s_spi;

static void epd_send(int dc, const uint8_t *buf, size_t len)
{
    gpio_set_level(PIN_DC, dc);
    spi_transaction_t t = {.length = len * 8, .tx_buffer = buf};
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
}

static void epd_cmd(uint8_t c)
{
    epd_send(0, &c, 1);
}

static void epd_data(const uint8_t *d, size_t n)
{
    epd_send(1, d, n);
}

#define EPD_CMD_DATA(c, ...)                    \
    do {                                        \
        const uint8_t _d[] = {__VA_ARGS__};     \
        epd_cmd(c);                             \
        epd_data(_d, sizeof(_d));               \
    } while (0)

/* 复位之后 BUSY 可能已经是低。只等它落下，不等上升沿。 */
static void epd_wait_low(const char *what)
{
    TickType_t t0 = xTaskGetTickCount();
    while (gpio_get_level(PIN_BUSY) == 1) {
        if (xTaskGetTickCount() - t0 > pdMS_TO_TICKS(20000)) {
            ESP_LOGE(TAG, "%s：BUSY 超时", what);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGI(TAG, "%s 完成，用时 %lu ms", what,
             (unsigned long)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS));
}

/* 0x20 之后 BUSY 会先高再低。若一进来就是低，不能当成已经结束。 */
static void epd_wait_active(const char *what)
{
    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(PIN_BUSY) == 0) {
        if (esp_timer_get_time() - t0 > 100000) {
            ESP_LOGW(TAG, "%s：BUSY 没有拉高", what);
            return;
        }
    }
    while (gpio_get_level(PIN_BUSY) == 1) {
        if (esp_timer_get_time() - t0 > 20000000) {
            ESP_LOGE(TAG, "%s：BUSY 超时", what);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGI(TAG, "%s 完成，用时 %ld ms", what, (long)((esp_timer_get_time() - t0) / 1000));
}

static void epd_drive(uint8_t seq, const char *what)
{
    EPD_CMD_DATA(0x22, seq);
    epd_cmd(0x20);
    epd_wait_active(what);
}

static void epd_reset_pulse(void)
{
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
}

/* 控制器 X=0 在画面右沿。逻辑矩形要换成控制器窗口，数据入口仍是 X+、Y+。 */
static void epd_set_window(int x, int y, int w, int h)
{
    int cx0 = EPD_W - (x + w);
    int cx1 = EPD_W - x - 1;
    int cy1 = y + h - 1;
    EPD_CMD_DATA(0x11, 0x03);
    EPD_CMD_DATA(0x44, cx0 & 0xFF, (cx0 >> 8) & 0x03, cx1 & 0xFF, (cx1 >> 8) & 0x03);
    EPD_CMD_DATA(0x45, y & 0xFF, (y >> 8) & 0xFF, cy1 & 0xFF, (cy1 >> 8) & 0xFF);
}

/* 官方全刷初始化里的寄存器。border 全刷是 0x01，局刷是 0x80。这一步不驱动玻璃。 */
static void epd_load_regs(uint8_t border)
{
    EPD_CMD_DATA(0x18, 0x80);
    EPD_CMD_DATA(0x0C, 0xAE, 0xC7, 0xC3, 0xC0, 0x80);
    EPD_CMD_DATA(0x01, (EPD_H - 1) & 0xFF, (EPD_H - 1) >> 8, 0x02);
    EPD_CMD_DATA(0x3C, border);
    epd_set_window(0, 0, EPD_W, EPD_H);
    EPD_CMD_DATA(0x4E, 0x00, 0x00);
    EPD_CMD_DATA(0x4F, 0x00, 0x00);
}

/* 每次全刷都重新做一遍。深睡眠之后只能靠这次硬复位唤醒。 */
static void epd_init_full(void)
{
    epd_reset_pulse();
    epd_wait_low("硬复位");
    epd_cmd(0x12);
    epd_wait_active("软复位");
    epd_load_regs(0x01);
    epd_wait_low("窗口");
}

static uint8_t rev_bits(uint8_t b)
{
    b = (uint8_t)((b & 0xF0) >> 4 | (b & 0x0F) << 4);
    b = (uint8_t)((b & 0xCC) >> 2 | (b & 0x33) << 2);
    b = (uint8_t)((b & 0xAA) >> 1 | (b & 0x55) << 1);
    return b;
}

#if EPD_ROTATE_180
/* 逻辑坐标 → 旋转后坐标；帧缓冲单独转一份再交给原写入路径。 */
static uint8_t s_orient_fb[EPD_H * ROW_BYTES];

static const uint8_t *epd_orient_fb(const uint8_t *fb)
{
    for (int y = 0; y < EPD_H; y++) {
        const uint8_t *src = fb + (EPD_H - 1 - y) * ROW_BYTES;
        uint8_t *dst = s_orient_fb + y * ROW_BYTES;
        for (int xb = 0; xb < ROW_BYTES; xb++) {
            dst[xb] = rev_bits(src[ROW_BYTES - 1 - xb]);
        }
    }
    return s_orient_fb;
}

static void epd_orient_rect(int *x, int *y, int *w, int *h)
{
    int nx = EPD_W - (*x + *w);
    int ny = EPD_H - (*y + *h);
    *x = nx;
    *y = ny;
}
#else
static const uint8_t *epd_orient_fb(const uint8_t *fb)
{
    return fb;
}

static void epd_orient_rect(int *x, int *y, int *w, int *h)
{
    (void)x;
    (void)y;
    (void)w;
    (void)h;
}
#endif

static void epd_write_frame(const uint8_t *fb, uint8_t ram_cmd)
{
    uint8_t row[ROW_BYTES];
    epd_set_window(0, 0, EPD_W, EPD_H);
    EPD_CMD_DATA(0x4E, 0x00, 0x00);
    EPD_CMD_DATA(0x4F, 0x00, 0x00);
    epd_cmd(ram_cmd);
    for (int y = 0; y < EPD_H; y++) {
        const uint8_t *src = fb + y * ROW_BYTES;
        for (int xb = 0; xb < ROW_BYTES; xb++) {
            row[xb] = rev_bits(src[ROW_BYTES - 1 - xb]);
        }
        epd_data(row, ROW_BYTES);
    }
}

void epd_hw_init(void)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_RST) | (1ULL << PIN_DC),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&out));

    gpio_config_t in = {
        .pin_bit_mask = 1ULL << PIN_BUSY,
        .mode = GPIO_MODE_INPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&in));

    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = ROW_BYTES,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev = {
        .clock_speed_hz = 4 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_CS,
        .queue_size = 1,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &s_spi));
}

/* s_asleep 表示已经 0x10 深睡眠。局刷的 0xFF 会关升压，但不是深睡眠。 */
static int s_asleep = 1;

static void epd_sleep(void)
{
    EPD_CMD_DATA(0x10, 0x01);
    vTaskDelay(pdMS_TO_TICKS(100));
    s_asleep = 1;
    ESP_LOGI(TAG, "画面已保持");
}

/* 同一幅写入两块显存再全刷。到点时旧显存里不能留着上一秒。 */
static void epd_refresh_both(const uint8_t *fb)
{
    fb = epd_orient_fb(fb);
    epd_init_full();
    epd_write_frame(fb, 0x24);
    epd_write_frame(fb, 0x26);
    epd_drive(0xF7, "全刷");
}

void epd_full(const uint8_t *fb)
{
    ESP_LOGI(TAG, "全刷，BUSY=%d 醒着=%d rotate180=%d", gpio_get_level(PIN_BUSY), !s_asleep,
             EPD_ROTATE_180);
    epd_refresh_both(fb);
    epd_sleep();
}

void epd_base(const uint8_t *fb)
{
    ESP_LOGI(TAG, "底图，BUSY=%d 醒着=%d rotate180=%d", gpio_get_level(PIN_BUSY), !s_asleep,
             EPD_ROTATE_180);
    epd_refresh_both(fb);
    s_asleep = 0;
    ESP_LOGI(TAG, "底图已建立");
}

int epd_asleep(void)
{
    return s_asleep;
}

void epd_stage_previous(const uint8_t *previous)
{
    previous = epd_orient_fb(previous);
    epd_init_full();
    epd_write_frame(previous, 0x26);
    s_asleep = 0;
}

void epd_commit_next(const uint8_t *next)
{
    next = epd_orient_fb(next);
    epd_write_frame(next, 0x24);
    epd_set_window(0, 0, EPD_W, EPD_H);
    epd_drive(0xFF, "局部刷新");
    epd_write_frame(next, 0x26);
    s_asleep = 0;
}

void epd_partial_rect(const uint8_t *previous, const uint8_t *next, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > EPD_W) {
        w = EPD_W - x;
    }
    if (y + h > EPD_H) {
        h = EPD_H - y;
    }
    int x1 = (x + w + 7) & ~7;
    x &= ~7;
    if (x1 > EPD_W) {
        x1 = EPD_W;
    }
    w = x1 - x;
    if (w <= 0 || h <= 0) {
        return;
    }
    epd_orient_rect(&x, &y, &w, &h);
    /* 0xFF 结束时时钟和升压都关掉。下一次要先做官方那种短复位，再重写寄存器。
     * 从深睡眠醒来还要补 0x12，否则复位后的寄存器是空的。 */
    epd_reset_pulse();
    if (s_asleep) {
        epd_wait_low("唤醒");
        epd_cmd(0x12);
        epd_wait_active("软复位");
    } else {
        epd_wait_low("局刷复位");
    }
    epd_load_regs(0x80);
    epd_write_frame(epd_orient_fb(previous), 0x26);
    epd_write_frame(epd_orient_fb(next), 0x24);
    /* 显存里是整幅，驱动窗口收成这块矩形。矩形外的像素不进这次波形。 */
    epd_set_window(x, y, w, h);
    static int s_wx = -1;
    static int s_wy = -1;
    static int s_ww = -1;
    static int s_wh = -1;
    if (x != s_wx || y != s_wy || w != s_ww || h != s_wh) {
        ESP_LOGI(TAG, "局刷窗口 %d,%d %dx%d", x, y, w, h);
        s_wx = x;
        s_wy = y;
        s_ww = w;
        s_wh = h;
    }
    epd_drive(0xFF, "局部刷新");
    s_asleep = 0;
}

/* 只写窗口里的字节。控制器横坐标从右往左，字节内位序和整屏写入相同。 */
static void epd_write_window(const uint8_t *fb, int x, int y, int w, int h, uint8_t ram)
{
    int cx0 = EPD_W - (x + w);
    int cx1 = EPD_W - x - 1;
    int cy1 = y + h - 1;
    int n = w / 8;
    int byte0 = x / 8;
    uint8_t row[ROW_BYTES];

    EPD_CMD_DATA(0x44, cx0 & 0xFF, (cx0 >> 8) & 0x03, cx1 & 0xFF, (cx1 >> 8) & 0x03);
    EPD_CMD_DATA(0x45, y & 0xFF, (y >> 8) & 0xFF, cy1 & 0xFF, (cy1 >> 8) & 0xFF);
    EPD_CMD_DATA(0x4E, cx0 & 0xFF, (cx0 >> 8) & 0x03);
    EPD_CMD_DATA(0x4F, y & 0xFF, (y >> 8) & 0xFF);
    epd_cmd(ram);
    for (int yy = y; yy < y + h; yy++) {
        const uint8_t *src = fb + yy * ROW_BYTES + byte0;
        for (int b = 0; b < n; b++) {
            row[b] = rev_bits(src[n - 1 - b]);
        }
        epd_data(row, (size_t)n);
    }
}

void epd_partial_window(const uint8_t *previous, const uint8_t *next, int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > EPD_W) {
        w = EPD_W - x;
    }
    if (y + h > EPD_H) {
        h = EPD_H - y;
    }
    int x1 = (x + w + 7) & ~7;
    x &= ~7;
    if (x1 > EPD_W) {
        x1 = EPD_W;
    }
    w = x1 - x;
    if (w <= 0 || h <= 0) {
        return;
    }
    epd_orient_rect(&x, &y, &w, &h);
    /* 官方局刷：短复位，不重发 0x01 / 0x0C / 0x12，只打开这一块。 */
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    EPD_CMD_DATA(0x18, 0x80);
    EPD_CMD_DATA(0x3C, 0x80);
    /* 上一秒进旧显存，这一秒进当前显存。旋转缓冲只有一份，必须写完再转下一帧。 */
    epd_write_window(epd_orient_fb(previous), x, y, w, h, 0x26);
    epd_write_window(epd_orient_fb(next), x, y, w, h, 0x24);
    static int s_dx = -1;
    static int s_dy = -1;
    static int s_dw = -1;
    static int s_dh = -1;
    if (x != s_dx || y != s_dy || w != s_dw || h != s_dh) {
        ESP_LOGI(TAG, "数字窗口 %d,%d %dx%d", x, y, w, h);
        s_dx = x;
        s_dy = y;
        s_dw = w;
        s_dh = h;
    }
    epd_drive(0xFF, "数字局刷");
    s_asleep = 0;
}
