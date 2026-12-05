#ifndef device_9555_H
#define device_9555_H

#include <stdint.h>
#include <stdio.h>
#include "gd32c11x.h"
#include "myapp_hardinit.h"


void driver_9555_write_buffer(uint8_t *p_buffer,uint8_t write_address,uint8_t number_of_byte);
void driver_9555_read_buffer(uint8_t *p_buffer,uint8_t write_address,uint8_t number_of_byte);

/* -------- I2C 抽象接口 -------- */
typedef struct {
    /* 写：发送 reg + data，返回 0 成功 */
    int (*i2c_write)(uint8_t dev_addr, uint8_t reg, uint8_t *data, uint16_t len);
    /* 读：先写 reg，再读 len 字节到 data，返回 0 成功 */
    int (*i2c_read) (uint8_t dev_addr, uint8_t reg, uint8_t *data, uint16_t len);
    /* 可选：延时 ms（软件 I2C 可能用到） */
    void (*delay_ms)(uint32_t ms);
} device_9555_i2c_ops_t;

/* -------- 设备句柄 -------- */
typedef struct {
    uint8_t           dev_addr;   /* 7-bit 地址，如 0x20 */
    device_9555_i2c_ops_t ops;        /* 注入的底层操作 */
    /* 内部缓存，避免重复读寄存器 */
    uint8_t           out_cache[2];
    uint8_t           dir_cache[2];
} device_9555_handle_t;

/* -------- 寄存器定义 -------- */
#define device_9555_REG_INPUT_P0    0x00
#define device_9555_REG_INPUT_P1    0x01
#define device_9555_REG_OUTPUT_P0   0x02
#define device_9555_REG_OUTPUT_P1   0x03
#define device_9555_REG_POLINV_P0   0x04
#define device_9555_REG_POLINV_P1   0x05
#define device_9555_REG_CONFIG_P0   0x06
#define device_9555_REG_CONFIG_P1   0x07

/* -------- API -------- */
int device_9555_init(device_9555_handle_t *dev, uint8_t addr, const device_9555_i2c_ops_t *ops);
int device_9555_set_dir(device_9555_handle_t *dev, uint8_t port, uint8_t dir_mask); /* 1=输入 0=输出 */
int device_9555_write_port(device_9555_handle_t *dev, uint8_t port, uint8_t val);
int device_9555_read_port(device_9555_handle_t *dev, uint8_t port, uint8_t *val);
int device_9555_write_pin(device_9555_handle_t *dev, uint8_t port, uint8_t pin, uint8_t level);
int device_9555_read_pin(device_9555_handle_t *dev, uint8_t port, uint8_t pin, uint8_t *level);

#endif
