#ifndef DEVICE_M24C64_H
#define DEVICE_M24C64_H

/*
 * M24C64 EEPROM（8 KB，页 32 字节，2 字节存储地址），挂在软件 I2C 上。
 * 板上 A2/A1/A0 下拉 → 8 位地址 0xA0。#WC 必须为低才能写：V1.0 板实测数据字节不应答（写保护），
 * 驱动返回 M24C64_E_WP，读不受影响。
 * 写：按页拆分，每页写完用应答查询等内部写周期结束（最长 5 ms，这里最多等 10 ms）。
 */
#include <stdint.h>
#include "mydrivers_i2c.h"

#define M24C64_ADDR8      0xA0U
#define M24C64_SIZE       8192U
#define M24C64_PAGE_SIZE  32U

typedef struct {
    sw_i2c_config *bus;
    uint8_t addr8;
} m24c64_t;

/* 0 = 器件在线 */
int m24c64_init(m24c64_t *dev, sw_i2c_config *bus, uint8_t addr8);
/* 0 成功，-1 无应答，-2 地址越界，-3 写周期超时，
 * -4 写保护：器件应答地址但不应答数据（#WC 为高电平） */
#define M24C64_E_WP (-4)
int m24c64_read(m24c64_t *dev, uint16_t mem, uint8_t *buf, uint16_t len);
int m24c64_write(m24c64_t *dev, uint16_t mem, const uint8_t *buf, uint16_t len);

#endif
