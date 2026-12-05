# usb2can bootloader: standalone build, output bootloader.hex (0x08000000, <= 16 KB)
#
#   cmake -S bootloader -B build/bootloader -G Ninja
#   cmake --build build/bootloader
#
# Needs arm-none-eabi-gcc in PATH (e.g. the one shipped with STM32CubeIDE).
cmake_minimum_required(VERSION 3.20)

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

project(usb2can_bootloader C)

find_program(ARM_OBJCOPY arm-none-eabi-objcopy REQUIRED)
find_program(ARM_SIZE arm-none-eabi-size REQUIRED)

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(DEVICE_DIR ${FW}/user_modifiable/Device/STM32C542RCT6)

add_executable(bootloader
    bl_main.c
    ${FW}/ota/ota_flash.c
    ${FW}/ota/ota_meta.c
    ${DEVICE_DIR}/startup_stm32c542xx.c
    ${DEVICE_DIR}/system_stm32c5xx.c
)
set_target_properties(bootloader PROPERTIES SUFFIX ".elf")

target_include_directories(bootloader PRIVATE
    ${FW}/ota
    ${FW}/stm32c5xx_dfp/Include
    ${FW}/arch/cmsis/CMSIS/Core/Include
    ${FW}/generated/hal            # stm32_external_env.h
    ${FW}/stm32c5xx_drivers/ll
)
target_compile_definitions(bootloader PRIVATE STM32C542xx)

set(CPU_FLAGS -mcpu=cortex-m33 -mfpu=fpv5-sp-d16 -mfloat-abi=hard -mthumb)
target_compile_options(bootloader PRIVATE ${CPU_FLAGS} -Os -g3 -std=gnu11 -Wall -Wextra
    -ffunction-sections -fdata-sections)
target_link_options(bootloader PRIVATE ${CPU_FLAGS}
    -T${CMAKE_CURRENT_SOURCE_DIR}/bootloader.ld
    --specs=nano.specs --specs=nosys.specs
    -Wl,--gc-sections -Wl,-Map=bootloader.map -Wl,--print-memory-usage)

add_custom_command(TARGET bootloader POST_BUILD
    COMMAND ${ARM_OBJCOPY} -O ihex $<TARGET_FILE:bootloader> bootloader.hex
    COMMAND ${ARM_SIZE} --format=berkeley $<TARGET_FILE:bootloader>
    COMMENT "bootloader.hex")
