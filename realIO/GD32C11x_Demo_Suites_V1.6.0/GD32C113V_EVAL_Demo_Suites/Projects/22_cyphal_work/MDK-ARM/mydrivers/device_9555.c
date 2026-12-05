#include "device_9555.h"
#include <string.h>
/*

write_address:
	0x2 out0 reg 
	0x3 out1 reg

*/



int device_9555_init(device_9555_handle_t *dev, uint8_t addr, const device_9555_i2c_ops_t *ops)
{
    if (!dev || !ops || !ops->i2c_write || !ops->i2c_read)
        return -1;

    dev->dev_addr = addr;
    memcpy(&dev->ops, ops, sizeof(*ops));

    /* 上电默认全部输入，缓存置初值 */
    dev->dir_cache[0] = 0xFF;
    dev->dir_cache[1] = 0xFF;
    dev->out_cache[0] = 0xFF;
    dev->out_cache[1] = 0xFF;
    return 0;
}

int device_9555_set_dir(device_9555_handle_t *dev, uint8_t port, uint8_t dir_mask)
{
    if (port > 1) return -1;
    dev->dir_cache[port] = dir_mask;
    return dev->ops.i2c_write(dev->dev_addr,
                              device_9555_REG_CONFIG_P0 + port,
                              &dev->dir_cache[port], 1);
}

int device_9555_write_port(device_9555_handle_t *dev, uint8_t port, uint8_t val)
{
    if (port > 1) return -1;
    dev->out_cache[port] = val;
    return dev->ops.i2c_write(dev->dev_addr,
                              device_9555_REG_OUTPUT_P0 + port,
                              &dev->out_cache[port], 1);
}

int device_9555_read_port(device_9555_handle_t *dev, uint8_t port, uint8_t *val)
{
    if (port > 1 || !val) return -1;
    return dev->ops.i2c_read(dev->dev_addr,
                             device_9555_REG_INPUT_P0 + port, val, 1);
}

int device_9555_write_pin(device_9555_handle_t *dev, uint8_t port, uint8_t pin, uint8_t level)
{
    if (port > 1 || pin > 7) return -1;
    if (level)
        dev->out_cache[port] |=  (1 << pin);
    else
        dev->out_cache[port] &= ~(1 << pin);
    return dev->ops.i2c_write(dev->dev_addr,
                              device_9555_REG_OUTPUT_P0 + port,
                              &dev->out_cache[port], 1);
}

int device_9555_read_pin(device_9555_handle_t *dev, uint8_t port, uint8_t pin, uint8_t *level)
{
    uint8_t val;
    int ret = device_9555_read_port(dev, port, &val);
    if (ret == 0)
        *level = (val >> pin) & 0x01;
    return ret;
}
