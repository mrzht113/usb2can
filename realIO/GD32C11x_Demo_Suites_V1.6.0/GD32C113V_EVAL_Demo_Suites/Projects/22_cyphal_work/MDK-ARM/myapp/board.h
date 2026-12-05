#ifndef BOARD_H
#define BOARD_H

/*
 * 板级资源（原理图 SCH_Schematic1_1）：
 *   PB1  LED9  系统运行指示（低电平亮）      PB2  LED10 CAN 通讯指示（低电平亮）
 *   PA11/PA12  CAN0 RX/TX → U8 TJA1044，STB = PB7（CAN0_CTL，上拉，拉低才工作）
 *   PB5/PB6    CAN1 RX/TX（重映射）→ U9，STB = PB4（CAN1_CTL）。两路都用，见 bsp_can.h
 *   PB8/PB9    软件 I2C：TCA9555（0x42，SCL/SDA 画反）+ M24C64（0xA0）
 *   PB3  9555 INT#                          PB0  ADC01_IN8（电位器 R1）
 *   PA4  DAC0（H2 排针）                     PA9/PA10  USART0（H1 排针，printf 115200）
 *   9555 P0 → LED1~8（低电平亮）             9555 P1 → P1 排针跳线（默认高，插跳线帽为低）
 * PB3/PB4 上电默认是 JTAG 引脚，要关掉 JTAG（保留 SWD）才能当 GPIO。
 */
#include <stdint.h>

void board_init(void);

void board_led_run(int on);      /* LED9 */
void board_led_can(int on);      /* LED10 */
void board_led_can_toggle(void);

uint16_t board_adc_read(void);   /* PB0 电位器，12 位 */
void board_dac_write(uint16_t v);/* PA4，12 位右对齐 */

/* 芯片 96 位唯一 ID（只能按字读） */
void board_uid(uint8_t out[12]);

#endif
