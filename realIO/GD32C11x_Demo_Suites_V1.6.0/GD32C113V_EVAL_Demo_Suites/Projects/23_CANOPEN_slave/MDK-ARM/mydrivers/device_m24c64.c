#include "device_m24c64.h"
#include "systick.h"

int m24c64_init(m24c64_t *dev, sw_i2c_config *bus, uint8_t addr8)
{
    dev->bus = bus;
    dev->addr8 = addr8;
    MyI2C_Recover(bus);
    return MyI2C_Probe(bus, addr8);
}

int m24c64_read(m24c64_t *dev, uint16_t mem, uint8_t *buf, uint16_t len)
{
    uint8_t a[2];
    if ((uint32_t)mem + len > M24C64_SIZE)
        return -2;
    if (len == 0U)
        return 0;
    /* 顺序读：内部地址自动递增，可以跨页一次读完 */
    a[0] = (uint8_t)(mem >> 8);
    a[1] = (uint8_t)mem;
    return MyI2C_Mem_Read(dev->bus, dev->addr8, a, 2, buf, len);
}

/* 写周期期间器件不应答：发地址直到有应答 */
static int wait_ready(m24c64_t *dev)
{
    uint8_t i;
    for (i = 0; i < 50U; i++)            /* 每次查询约 0.2 ms，最多约 10 ms */
    {
        if (MyI2C_Probe(dev->bus, dev->addr8) == 0)
            return 0;
        Delay_us(20);
    }
    return -3;
}

int m24c64_write(m24c64_t *dev, uint16_t mem, const uint8_t *buf, uint16_t len)
{
    uint8_t a[2];
    int r;
    if ((uint32_t)mem + len > M24C64_SIZE)
        return -2;
    while (len > 0U)
    {
        /* 一次不能跨页：跨页部分会回卷写到本页开头 */
        uint16_t n = (uint16_t)(M24C64_PAGE_SIZE - (mem % M24C64_PAGE_SIZE));
        if (n > len)
            n = len;
        a[0] = (uint8_t)(mem >> 8);
        a[1] = (uint8_t)mem;
        r = MyI2C_Mem_Write(dev->bus, dev->addr8, a, 2, buf, n);
        if (r == -2)
            return M24C64_E_WP;
        if (r != 0)
            return r;
        r = wait_ready(dev);
        if (r != 0)
            return r;
        mem = (uint16_t)(mem + n);
        buf += n;
        len = (uint16_t)(len - n);
    }
    return 0;
}
