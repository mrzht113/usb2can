#ifndef _MYAPP_HARDINIT_
#define _MYAPP_HARDINIT_
//dac0 pa4
#include "gd32c11x.h"
#include "device_9555.h"
#include "systick.h"
#include "mydrivers_i2c.h" 
extern sw_i2c_config *cfg;
#define DEV_CAN0_ID          0x123
#define device_9555     0x42
#define I2C_SPEED               400000
#define I2C_PAGE_SIZE           8
#define I2CX                    I2C0
#define RCU_GPIO_I2C            RCU_GPIOB
#define RCU_I2C                 RCU_I2C0
#define I2C_SCL_PORT            GPIOB
#define I2C_SDA_PORT            GPIOB
#define I2C0_SCL_PIN             GPIO_PIN_8
#define I2C0_SDA_PIN             GPIO_PIN_9


void  myapp_hardinit(void);
void myapp_iic_init(void);
void myapp_test(void);
void run_led_can_led_init(void);
void led_test(sw_i2c_config *cfg);
void dac_init(void);
void uart_init(void);
void can_net_init(void);
#endif
