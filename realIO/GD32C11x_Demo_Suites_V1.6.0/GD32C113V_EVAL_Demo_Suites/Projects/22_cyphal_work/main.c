/*
 * GD32C113CBT6 IO 板：Cyphal/CAN 节点
 *   io_task      9555（LED1~8、P1 跳线）、M24C64、ADC、DAC、运行灯
 *   cyphal_task  libcanard v5，CAN0 经典 CAN 1 Mbit/s
 * 调试输出：USART0（PA9 TX，H1 排针），115200 8N1。说明见 MDK-ARM/README_cyphal.md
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
    /* app 链接在 0x08008000（前 32 KB 是 bootloader）。SystemInit 按库里的设置把 VTOR 放在 0x08000000，这里改回来 */
    SCB->VTOR = BOOT_APP_BASE;
    __DSB();
    /* FreeRTOS 要求全部位用于抢占优先级 */
    nvic_priority_group_set(NVIC_PRIGROUP_PRE4_SUB0);
    dwt_init();
    uart_init();
    board_init();
    printf("\r\n\r\nGD32C113 IO board, Cyphal node v%u.%u\r\n", APP_SW_MAJOR, APP_SW_MINOR);

    xTaskCreate(io_task, "io", 384, NULL, 2, NULL);
    xTaskCreate(cyphal_task, "cyphal", 768, NULL, 3, NULL);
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
