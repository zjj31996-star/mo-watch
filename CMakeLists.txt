cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME hal_freertos_u8g2)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# -O0 Debug build overflows the 64 KB flash; keep symbols but optimize for size
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(CMAKE_C_FLAGS_DEBUG "-Os -g3")
    set(CMAKE_CXX_FLAGS_DEBUG "-Os -g3")
endif()

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    driver/driver_dht11.c
    driver/driver_passive_buzzer.c
    driver/driver_timer.c

    # 新的 RTOS 任务结构: 内核对象统一在 freertos.c 创建
    mytasks/Data.c
    mytasks/KeyTask.c
    mytasks/BuzzerTask.c
    mytasks/UITask.c

    # 以下文件暂时屏蔽, 第二步迁入 UITask 状态机后再删除:
    #   driver/beep.c            (被 BuzzerTask 的队列方案取代)
    #   mytasks/RootTask.c
    #   mytasks/ShowCalendar.c
    #   mytasks/ShowClock.c
    #   mytasks/ShowDHT11.c
    #   mytasks/ShowFlashLight.c
    #   mytasks/ShowMenu.c       (菜单页已并入 UITask)
    #   mytasks/ShowSetting.c
    #   mytasks/ShowTimeTask.c   (主表盘已并入 UITask)
    #   mytasks/ShowWoodenFish.c

    u8g2/mui.c
    u8g2/mui_u8g2.c
    u8g2/u8g2_bitmap.c
    u8g2/u8g2_box.c
    u8g2/u8g2_buffer.c
    u8g2/u8g2_button.c
    u8g2/u8g2_circle.c
    u8g2/u8g2_cleardisplay.c
    u8g2/u8g2_d_memory.c
    u8g2/u8g2_d_setup.c
    u8g2/u8g2_font.c
    u8g2/u8g2_fonts.c
    u8g2/u8g2_hvline.c
    u8g2/u8g2_input_value.c
    u8g2/u8g2_intersection.c
    u8g2/u8g2_kerning.c
    u8g2/u8g2_line.c
    u8g2/u8g2_ll_hvline.c
    u8g2/u8g2_message.c
    u8g2/u8g2_polygon.c
    u8g2/u8g2_selection_list.c
    u8g2/u8g2_setup.c
    u8g2/u8log.c
    u8g2/u8log_u8g2.c
    u8g2/u8log_u8x8.c
    u8g2/u8x8_8x8.c
    u8g2/u8x8_byte.c
    u8g2/u8x8_cad.c
    u8g2/u8x8_capture.c
    u8g2/u8x8_d_ssd1306_128x64_noname.c
    u8g2/u8x8_debounce.c
    u8g2/u8x8_display.c
    u8g2/u8x8_fonts.c
    u8g2/u8x8_gpio.c
    u8g2/u8x8_input_value.c
    u8g2/u8x8_message.c
    u8g2/u8x8_selection_list.c
    u8g2/u8x8_setup.c
    u8g2/u8x8_string.c
    u8g2/u8x8_u16toa.c
    u8g2/u8x8_u8toa.c
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    driver
    mytasks
    u8g2
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)
