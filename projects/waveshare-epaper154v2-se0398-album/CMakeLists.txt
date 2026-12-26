# 微雪 ESP32-S3-ePaper-1.54 V2 + 华为 SE0398 A0 四色相框相册
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# 需要 json(cJSON) 解析 manifest；勿开 MINIMAL_BUILD
project(epd398-photo-frame)
