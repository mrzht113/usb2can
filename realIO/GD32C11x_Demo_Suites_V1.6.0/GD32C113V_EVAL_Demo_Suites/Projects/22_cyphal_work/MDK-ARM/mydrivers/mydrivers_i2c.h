#ifndef __MYAPP_I2C_
#define __MYAPP_I2C_

#include "gd32c11x.h"
//#include "device_9555.h"
#include "systick.h"

typedef struct {
	
		uint32_t scl_port;
		uint32_t scl_pin;
		uint32_t sda_port;
		uint32_t sda_pin;
	
	void (*my_scl_bit_write)(uint32_t gpio_periph, uint32_t pin, bit_status bit_value);
	void (*my_sda_bit_write)(uint32_t gpio_periph, uint32_t pin, bit_status bit_value);
	int (*my_sda_bit_read)(uint32_t gpio_periph,uint32_t pin);
	
}sw_i2c_config;



void MyI2C_Init(void);
void MyI2C_Start(sw_i2c_config *cfg);
void MyI2C_Stop(sw_i2c_config *cfg);
void MyI2C_SendByte(sw_i2c_config *cfg,uint8_t Byte);
uint8_t MyI2C_ReceiveByte(sw_i2c_config *cfg);
void MyI2C_SendAck(sw_i2c_config *cfg,uint8_t AckBit);
uint8_t MyI2C_ReceiveAck(sw_i2c_config *cfg);

/* 事务层：addr8 为 8 位写地址（如 9555 = 0x42，M24C64 = 0xA0）；mem 为寄存器 / 存储地址（1 或 2 字节，高字节在前）
 * 返回 0 成功，-1 从机（地址阶段）无应答，-2 写数据时无应答 */
int MyI2C_Mem_Write(sw_i2c_config *cfg, uint8_t addr8, const uint8_t *mem, uint8_t mem_len,
                    const uint8_t *data, uint16_t len);
int MyI2C_Mem_Read(sw_i2c_config *cfg, uint8_t addr8, const uint8_t *mem, uint8_t mem_len,
                   uint8_t *data, uint16_t len);
/* 只发地址看有没有应答（EEPROM 写周期应答查询用）：0 有应答 */
int MyI2C_Probe(sw_i2c_config *cfg, uint8_t addr8);
/* 总线恢复：9 个时钟 + STOP，放掉卡在读状态的从机 */
void MyI2C_Recover(sw_i2c_config *cfg);

/* 板上两个器件共用 PB8/PB9，但 9555 的 SCL/SDA 画反了：同一套软件 I2C，按器件选接法 */
extern sw_i2c_config tca9555;     /* SCL = PB9, SDA = PB8 */
extern sw_i2c_config m24c64;      /* SCL = PB8, SDA = PB9 */


#endif
