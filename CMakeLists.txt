cmake_minimum_required(VERSION 3.16)

# Tell CMake where our custom components live
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(tu_csit_web)

# Build a LittleFS image from the littlefs/ folder and flash it automatically
# with idf.py flash. The label "littlefs" must match partitions.csv column 1.
littlefs_create_partition_image(littlefs ${CMAKE_CURRENT_SOURCE_DIR}/littlefs FLASH_IN_PROJECT)
