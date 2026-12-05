/*
 * GD32C113CBT6 IO 板：CANopen 节点（与 22_cyphal_work 同架构）
 *   io_task       9555（LED1~8、P1 跳线）、M24C64、ADC、DAC、运行灯
 *   canopen_task  CANopenNode v4，CAN0 + CAN1 经典 CAN 1 Mbit/s，支持 CiA 302-3 OTA
 *
 * 构建目标（Keil MDK）：
 *   Release (FW_RELEASE=1)  链接到 0x08008000（96 KB），配合 bootloader 运行，启用 OTA，输出 app.bin
 *   Debug   (FW_RELEASE=0)  链接到 0x08000000（128 KB），直接 J-Link 烧录调试，无需 bootloader
 *
 * 调试输出：USART0（PA9 TX，H1 排针），115200 8N1。说明见 MDK-ARM/README_canopen.md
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
    /* Release 版链接在 0x08008000（前 32 KB 是 bootloader），SystemInit 默认把 VTOR 设在 0x08000000，这里改回来 */
    SCB->VTOR = BOOT_APP_BASE;
#else
    SCB->VTOR = BOOT_FLASH_BASE;
#endif
    __DSB();
    /* FreeRTOS 要求全部位用于抢占优先级 */
    nvic_priority_group_set(NVIC_PRIGROUP_PRE4_SUB0);
    dwt_init();
    uart_init();
    board_init();
    printf("\r\n\r\nGD32C113 IO board, CANopen node v%u.%u [%s]\r\n",
           APP_SW_MAJOR, APP_SW_MINOR, FW_RELEASE ? "Release/OTA" : "Debug");

    xTaskCreate(io_task, "io", 384, NULL, 2, NULL);
    xTaskCreate(canopen_task, "canopen", 768, NULL, 3, NULL);
    vTaskStartScheduler();

    /* 只有堆不够创建空闲任务时才会走到这里 */
    for (;;)
    {
    }
}

/* printf 重定向到 USART0 */
int fputc(int ch, FILE *f)
{
    (void)f;
    usart_data_transmit(USART0, (uint8_t)ch);
    while (RESET == usart_flag_get(USART0, USART_FLAG_TBE))
    {
    }
    return ch;
}
