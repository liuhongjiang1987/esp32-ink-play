# ESP32-S3-N16R8 + GDEY0426T82 桌面墨水屏。
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(desk-epd)

# 兰亭序单字压成 ltx 分区。idf.py flash 会一并写入。
set(ltx_src "${CMAKE_SOURCE_DIR}/assets/calligraphy/兰亭序单字")
file(GLOB ltx_bins CONFIGURE_DEPENDS "${ltx_src}/LTX_*.bin")
set(ltx_pack "${CMAKE_BINARY_DIR}/ltx_pack.bin")
add_custom_command(
    OUTPUT "${ltx_pack}"
    COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/tools/pack_ltx.py" "${ltx_src}" "${ltx_pack}"
    DEPENDS "${CMAKE_SOURCE_DIR}/tools/pack_ltx.py" ${ltx_bins}
    VERBATIM
)
add_custom_target(ltx_pack_bin DEPENDS "${ltx_pack}")
esp_partition_register_target(ltx "${ltx_pack}" DEPENDS ltx_pack_bin FLASH_IN_PROJECT)
