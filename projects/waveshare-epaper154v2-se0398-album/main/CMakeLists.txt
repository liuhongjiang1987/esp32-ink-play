# 模块：SE0398 A0 四色相框相册（多专辑 + BOOT 菜单 + 深睡）
idf_component_register(
    SRCS
        "app_main.c"
        "bat_adc.c"
        "btn_boot.c"
        "day_schedule.c"
        "gallery_store.c"
        "nas_sync.c"
        "power_sleep.c"
        "ui_text.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        esp_driver_gpio
        esp_driver_spi
        esp_driver_sdmmc
        esp_timer
        esp_adc
        fatfs
        nvs_flash
        esp_wifi
        esp_netif
        esp_event
        esp_http_client
    EMBED_FILES
        "gallery/status_low_battery.bin"
        "gallery/status_sd_error.bin"
)
