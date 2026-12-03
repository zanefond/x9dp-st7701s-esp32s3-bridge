cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32s3_st7701_bridge)

# 若已生成中文字库 fonts/font.bin，则 `idf.py flash` 时一并烧录到 "font" 分区 (0x200000)
if(EXISTS ${CMAKE_SOURCE_DIR}/fonts/font.bin)
    esptool_py_flash_to_partition(flash "font" ${CMAKE_SOURCE_DIR}/fonts/font.bin)
endif()
