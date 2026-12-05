/*
 * GD32C113CBT6 IO 板：CANopen 主站（Master，与 23_CANOPEN 从站配套）
 *   io_task       9555（LED1~8、P1 跳线）、M24C64、ADC（电位器）、DAC、运行灯
 *   canopen_task  CANopenNode v4 主站（NMT Master、SDO Client/Server、SYNC、从站自动发现与 PDO 联动、USART0 命令行）
 *
 * 构建目标（Keil MDK，单工程三目标 Batch Build）：
 *   Release    (FW_RELEASE=1)     链接到 0x08008000（96 KB），配合 Bootloader 运行，支持 OTA
 *   Debug      (FW_RELEASE=0)     链接到 0x08000000（128 KB），直接 J-Link 烧录调试
 *   Bootloader (BOOTLOADER_BUILD) 链接到 0x08000000（31 KB），CiA 302-3 SDO 升级引导程序
 *
 * 调试与控制台串口：USART0（PA9 TX / PA10 RX，H1 排针），115200 8N1。说明见 MDK-ARM/README_canopen.md
 */
#include "gd32c11x.h"
#include "systick.h"
#include "board.h"
#include "app.h"
#include "myapp_hardinit.h"
#include "boot_shared.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>

int main(void)
{
#if FW_RELEASE
    SCB->VTOR = BOOT_APP_BASE;
#else
    SCB->VTOR = BOOT_FLASH_BASE;
#endif
    __DSB();
    nvic_priority_group_set(NVIC_PRIGROUP_PRE4_SUB0);
    dwt_init();
    uart_init();
    board_init();
    printf("\r\n\r\nGD32C113 IO board, CANopen MASTER v%u.%u [%s]\r\n",
           APP_SW_MAJOR, APP_SW_MINOR, FW_RELEASE ? "Release/OTA" : "Debug");

    xTaskCreate(io_task, "io", 384, NULL, 2, NULL);
    xTaskCreate(canopen_task, "co_mst", 896, NULL, 3, NULL);
    vTaskStartScheduler();

    for (;;)
    {
    }
}

int fputc(int ch, FILE *f)
{
    (void)f;
    usart_data_transmit(USART0, (uint8_t)ch);
    while (RESET == usart_flag_get(USART0, USART_FLAG_TBE))
    {
    }
    return ch;
}
