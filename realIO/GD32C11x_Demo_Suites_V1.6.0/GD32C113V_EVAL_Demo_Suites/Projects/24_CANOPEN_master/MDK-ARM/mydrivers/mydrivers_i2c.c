#include "mydrivers_i2c.h"                  // Device header
#include "systick.h"

//PB8 SDA PB9 SCL  V1.00



/*引脚配置层*/

/**
  * 函    数：I2C写SCL引脚电平
  * 参    数：BitValue 协议层传入的当前需要写入SCL的电平，范围0~1
  * 返 回 值：无
  * 注意事项：此函数需要用户实现内容，当BitValue为0时，需要置SCL为低电平，当BitValue为1时，需要置SCL为高电平
  */
void MyI2C_W_SCL(sw_i2c_config *cfg,uint8_t BitValue)
{
//	gpio_bit_write(GPIOB, GPIO_PIN_9, BitValue);		//根据BitValue，设置SCL引脚的电平
	cfg->my_scl_bit_write(cfg->scl_port,cfg->scl_pin,BitValue ? SET : RESET);
	Delay_us(5);												//延时10us，防止时序频率超过要求
}

/**
  * 函    数：I2C写SDA引脚电平
  * 参    数：BitValue 协议层传入的当前需要写入SDA的电平，范围0~0xFF
  * 返 回 值：无
  * 注意事项：此函数需要用户实现内容，当BitValue为0时，需要置SDA为低电平，当BitValue非0时，需要置SDA为高电平
  */
void MyI2C_W_SDA(sw_i2c_config *cfg,uint8_t BitValue)
{
	cfg->my_sda_bit_write(cfg->sda_port,cfg->sda_pin,BitValue ? SET : RESET);		//根据BitValue，设置SDA引脚的电平，BitValue要实现非0即1的特性
	Delay_us(5);												//延时10us，防止时序频率超过要求
}

/**
  * 函    数：I2C读SDA引脚电平
  * 参    数：无
  * 返 回 值：协议层需要得到的当前SDA的电平，范围0~1
  * 注意事项：此函数需要用户实现内容，当前SDA为低电平时，返回0，当前SDA为高电平时，返回1
  */
uint8_t MyI2C_R_SDA(sw_i2c_config *cfg)
{
	uint8_t BitValue;
	BitValue = cfg->my_sda_bit_read(cfg->sda_port, cfg->sda_pin);		//读取SDA电平
	Delay_us(10);												//延时10us，防止时序频率超过要求
	return BitValue;											//返回SDA电平
}

/**
  * 函    数：I2C初始化
  * 参    数：无
  * 返 回 值：无
  * 注意事项：此函数需要用户实现内容，实现SCL和SDA引脚的初始化
  */
void MyI2C_Init(void)
{
	/*开启时钟*/
	rcu_periph_clock_enable(RCU_GPIOB);	//开启GPIOB的时钟
	
	/*GPIO初始化*/
	gpio_init(GPIOB, GPIO_MODE_OUT_OD, GPIO_OSPEED_50MHZ, GPIO_PIN_8);
  //将PB10和PB11引脚初始化为开漏输出
	gpio_init(GPIOB, GPIO_MODE_OUT_OD, GPIO_OSPEED_50MHZ, GPIO_PIN_9);
	gpio_bit_set(GPIOB, GPIO_PIN_8);	
  gpio_bit_set(GPIOB, GPIO_PIN_9);
	//设置PB10和PB11引脚初始化后默认为高电平（释放总线状态）
}

/*协议层*/

/**
  * 函    数：I2C起始
  * 参    数：无
  * 返 回 值：无
  */
void MyI2C_Start(sw_i2c_config *cfg)
{
	MyI2C_W_SDA(cfg,1);							//释放SDA，确保SDA为高电平
	MyI2C_W_SCL(cfg,1);							//释放SCL，确保SCL为高电平
	MyI2C_W_SDA(cfg,0);							//在SCL高电平期间，拉低SDA，产生起始信号
	MyI2C_W_SCL(cfg,0);							//起始后把SCL也拉低，即为了占用总线，也为了方便总线时序的拼接
}

/**
  * 函    数：I2C终止
  * 参    数：无
  * 返 回 值：无
  */
void MyI2C_Stop(sw_i2c_config *cfg)
{
	MyI2C_W_SDA(cfg,0);							//拉低SDA，确保SDA为低电平
	MyI2C_W_SCL(cfg,1);							//释放SCL，使SCL呈现高电平
	MyI2C_W_SDA(cfg,1);							//在SCL高电平期间，释放SDA，产生终止信号
}

/**
  * 函    数：I2C发送一个字节
  * 参    数：Byte 要发送的一个字节数据，范围：0x00~0xFF
  * 返 回 值：无
  */
void MyI2C_SendByte(sw_i2c_config *cfg,uint8_t Byte)
{
	uint8_t i;
	for (i = 0; i < 8; i ++)				//循环8次，主机依次发送数据的每一位
	{
		MyI2C_W_SDA(cfg,Byte & (0x80 >> i));	//使用掩码的方式取出Byte的指定一位数据并写入到SDA线
		MyI2C_W_SCL(cfg,1);						//释放SCL，从机在SCL高电平期间读取SDA
		MyI2C_W_SCL(cfg,0);						//拉低SCL，主机开始发送下一位数据
	}
}

/**
  * 函    数：I2C接收一个字节
  * 参    数：无
  * 返 回 值：接收到的一个字节数据，范围：0x00~0xFF
  */
uint8_t MyI2C_ReceiveByte(sw_i2c_config *cfg)
{
	uint8_t i, Byte = 0x00;					//定义接收的数据，并赋初值0x00，此处必须赋初值0x00，后面会用到
	MyI2C_W_SDA(cfg,1);							//接收前，主机先确保释放SDA，避免干扰从机的数据发送
	for (i = 0; i < 8; i ++)				//循环8次，主机依次接收数据的每一位
	{
		MyI2C_W_SCL(cfg,1);						//释放SCL，主机机在SCL高电平期间读取SDA
		if (MyI2C_R_SDA(cfg) == 1){Byte |= (0x80 >> i);}	//读取SDA数据，并存储到Byte变量
														//当SDA为1时，置变量指定位为1，当SDA为0时，不做处理，指定位为默认的初值0
		MyI2C_W_SCL(cfg,0);						//拉低SCL，从机在SCL低电平期间写入SDA
	}
	return Byte;							//返回接收到的一个字节数据
}

/**
  * 函    数：I2C发送应答位
  * 参    数：Byte 要发送的应答位，范围：0~1，0表示应答，1表示非应答
  * 返 回 值：无
  */
void MyI2C_SendAck(sw_i2c_config *cfg,uint8_t AckBit)
{
	MyI2C_W_SDA(cfg,AckBit);					//主机把应答位数据放到SDA线
	MyI2C_W_SCL(cfg,1);							//释放SCL，从机在SCL高电平期间，读取应答位
	MyI2C_W_SCL(cfg,0);							//拉低SCL，开始下一个时序模块
}

/**
  * 函    数：I2C接收应答位
  * 参    数：无
  * 返 回 值：接收到的应答位，范围：0~1，0表示应答，1表示非应答
  */
uint8_t MyI2C_ReceiveAck(sw_i2c_config *cfg)
{
	uint8_t AckBit;							//定义应答位变量
	MyI2C_W_SDA(cfg,1);							//接收前，主机先确保释放SDA，避免干扰从机的数据发送
	MyI2C_W_SCL(cfg,1);							//释放SCL，主机机在SCL高电平期间读取SDA
	AckBit = MyI2C_R_SDA(cfg);					//将应答位存储到变量里
	MyI2C_W_SCL(cfg,0);							//拉低SCL，开始下一个时序模块
	return AckBit;							//返回定义应答位变量
}

/*事务层*/

int MyI2C_Probe(sw_i2c_config *cfg, uint8_t addr8)
{
	uint8_t nack;
	MyI2C_Start(cfg);
	MyI2C_SendByte(cfg, addr8 & 0xFE);
	nack = MyI2C_ReceiveAck(cfg);
	MyI2C_Stop(cfg);
	return nack ? -1 : 0;
}

void MyI2C_Recover(sw_i2c_config *cfg)
{
	uint8_t i;
	MyI2C_W_SDA(cfg, 1);
	for (i = 0; i < 9; i++)					//从机若正在输出 0，最多 9 个时钟就会把这个字节送完
	{
		MyI2C_W_SCL(cfg, 1);
		MyI2C_W_SCL(cfg, 0);
	}
	MyI2C_Stop(cfg);
}

/* 起始 + 设备地址 + 寄存器 / 存储地址 */
static int MyI2C_Begin(sw_i2c_config *cfg, uint8_t addr8, const uint8_t *mem, uint8_t mem_len)
{
	uint8_t i;
	MyI2C_Start(cfg);
	MyI2C_SendByte(cfg, addr8 & 0xFE);
	if (MyI2C_ReceiveAck(cfg))
	{
		MyI2C_Stop(cfg);
		return -1;
	}
	for (i = 0; i < mem_len; i++)
	{
		MyI2C_SendByte(cfg, mem[i]);
		if (MyI2C_ReceiveAck(cfg))
		{
			MyI2C_Stop(cfg);
			return -1;
		}
	}
	return 0;
}

int MyI2C_Mem_Write(sw_i2c_config *cfg, uint8_t addr8, const uint8_t *mem, uint8_t mem_len,
                    const uint8_t *data, uint16_t len)
{
	uint16_t i;
	if (MyI2C_Begin(cfg, addr8, mem, mem_len))
		return -1;
	for (i = 0; i < len; i++)
	{
		MyI2C_SendByte(cfg, data[i]);
		if (MyI2C_ReceiveAck(cfg))
		{
			MyI2C_Stop(cfg);
			return -2;							//地址有应答、数据无应答：如 EEPROM 写保护
		}
	}
	MyI2C_Stop(cfg);
	return 0;
}

int MyI2C_Mem_Read(sw_i2c_config *cfg, uint8_t addr8, const uint8_t *mem, uint8_t mem_len,
                   uint8_t *data, uint16_t len)
{
	uint16_t i;
	if (MyI2C_Begin(cfg, addr8, mem, mem_len))
		return -1;
	MyI2C_Start(cfg);							//重复起始，转为读
	MyI2C_SendByte(cfg, addr8 | 0x01);
	if (MyI2C_ReceiveAck(cfg))
	{
		MyI2C_Stop(cfg);
		return -1;
	}
	for (i = 0; i < len; i++)
	{
		data[i] = MyI2C_ReceiveByte(cfg);
		MyI2C_SendAck(cfg, (i + 1 == len) ? 1 : 0);	//最后一个字节回 NACK
	}
	MyI2C_Stop(cfg);
	return 0;
}



