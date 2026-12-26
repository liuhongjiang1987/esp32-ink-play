# 点阵

由本机字体用 `lv_font_conv` 转成 1-bit、不压缩的 LVGL 字模。完整 TTF 不在仓库里。这些文件含 `lvgl.h`，靠 `main/lvgl_compat` 编译，不接完整 LVGL。

- `fz_xiaobiaosong_56.c`：方正小标宋简体 56px，画面上只有「成都」。商用字，只有这个子集。
- `fz_xiaobiaosong_28.c`：方正小标宋 28px，菜单名和番茄钟三档。
- `oppo_light_144.c`：OPPOSans Light 144px，番茄钟剩余时间。
- `oppo_light_108.c`：OPPOSans Light 108px，数字、负号、小数点。当前气温。
- `oppo_regular_20.c`、`oppo_regular_22.c`、`oppo_regular_24.c`：OPPOSans Regular。逐小时标签 20px，其余小字 22px，两个标题 24px。
- `oppo_bold_22.c`：OPPOSans Bold 22px，农历、最高、最低。
