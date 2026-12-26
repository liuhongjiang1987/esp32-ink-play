# 模块：USB MSC 主程序（板载 TF / SDMMC）
idf_component_register(
    SRCS "usb_tf_disk_main.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        fatfs
        esp_driver_sdmmc
        esp_driver_gpio
)
