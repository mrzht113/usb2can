#include "myapp_hardinit.h"

uint8_t led_test_on =0xf;
uint8_t led_test_off =0x0;


/* 9555 的 SCL/SDA 画反了：它的 SCL 接在 PB9，SDA 接在 PB8（J-Link 实测地址 0x42 有应答） */
sw_i2c_config tca9555={

		.scl_port         = GPIOB,
		.scl_pin          = GPIO_PIN_9,
		.sda_port         = GPIOB,
		.sda_pin          = GPIO_PIN_8,
		.my_scl_bit_write = gpio_bit_write,
		.my_sda_bit_write = gpio_bit_write,
    .my_sda_bit_read  = (int (*)(uint32_t, uint32_t))gpio_input_bit_get,
};

/* EEPROM 接法是对的：SCL = PB8，SDA = PB9（实测地址 0xA0 有应答）。两个器件共用这两根线：
 * 访问其中一个时，另一个看到的是不断的 START/STOP，最多收进 1 位就被复位，不会误应答 */
sw_i2c_config m24c64={
		.scl_port         = GPIOB,
		.scl_pin          = GPIO_PIN_8,
		.sda_port         = GPIOB,
		.sda_pin          = GPIO_PIN_9,
		.my_scl_bit_write = gpio_bit_write,
		.my_sda_bit_write = gpio_bit_write,
    .my_sda_bit_read  = (int (*)(uint32_t, uint32_t))gpio_input_bit_get,
};

can_trasnmit_message_struct transmit_message;
extern can_receive_message_struct receive_message;


void  myapp_hardinit()
{
	myapp_iic_init();



}

//IIC0用于955和EEPROM PB8 SCL PB9 SDA
void myapp_iic_init()
{


    /* enable GPIO clock */
    rcu_periph_clock_enable(RCU_GPIO_I2C);

    /* connect I2C_SCL_GPIO_PIN to I2C_SCL */
    /* connect I2C_SDA_GPIO_PIN to I2C_SDA */
    gpio_init(I2C_SCL_PORT, GPIO_MODE_AF_OD, GPIO_OSPEED_50MHZ, I2C0_SCL_PIN);
    gpio_init(I2C_SDA_PORT, GPIO_MODE_AF_OD, GPIO_OSPEED_50MHZ, I2C0_SDA_PIN);
		gpio_pin_remap_config(GPIO_I2C0_REMAP,ENABLE);
	
	
	    /* enable I2C clock */
    rcu_periph_clock_enable(RCU_I2C);
    /* configure I2C clock */
    i2c_clock_config(I2CX, I2C_SPEED, I2C_DTCY_2);
    /* configure I2C address */
    i2c_mode_addr_config(I2CX, I2C_I2CMODE_ENABLE, I2C_ADDFORMAT_7BITS, device_9555);
    /* enable I2CX */
    i2c_enable(I2CX);
    /* enable acknowledge */
    i2c_ack_config(I2CX, I2C_ACK_ENABLE);

}

void myapp_test()
{
	//8个led灯闪烁测试程序

	
	MyI2C_Init();
//	MyI2C_Start();						//I2C起始
//	MyI2C_SendByte(0x42);	//发送从机地址，读写位为0，表示即将写入
//	MyI2C_ReceiveAck();					//接收应答
//	MyI2C_SendByte(0x06);			//发送寄存器地址
//	MyI2C_ReceiveAck();	
//		//接收应答
//	MyI2C_SendByte(0x00);				//发送要写入寄存器的数据
//	MyI2C_ReceiveAck();					//接收应答
//	MyI2C_Stop();						//I2C终止
//	
////	Delay_us(5);	
//	MyI2C_Start();						//I2C起始
//	MyI2C_SendByte(0x42);	//发送从机地址，读写位为0，表示即将写入
//	MyI2C_ReceiveAck();					//接收应答
//	MyI2C_SendByte(0x02);			//发送寄存器地址
//	MyI2C_ReceiveAck();					//接收应答
//	MyI2C_SendByte(0x00);				//发送要写入寄存器的数据
//	MyI2C_ReceiveAck();					//接收应答
//	MyI2C_Stop();						//I2C终止
	
	
	run_led_can_led_init();
	
//	driver_9555_write_buffer(&led_test_on,device_9555,1);
//	delay_1ms(1000);
//	driver_9555_write_buffer(&led_test_off,device_9555,1);
//	delay_1ms(1000);
}


void run_led_can_led_init(void)
{
    rcu_periph_clock_enable(RCU_GPIOB);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_1);
    gpio_bit_reset(GPIOB, GPIO_PIN_1);
	
    /* enable the LED2 clock */
    rcu_periph_clock_enable(RCU_GPIOB);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_2);
    gpio_bit_reset(GPIOB, GPIO_PIN_2);
	
		dac_init();
		uart_init();
	
	    while(1) {
			/* turn on LED1 */
			gpio_bit_set(GPIOB, GPIO_PIN_1);
			/* insert 200 ms delay */
			Delay_ms(200);
			//delay_ms(200);
			/* turn on LED2 */
			gpio_bit_set(GPIOB, GPIO_PIN_2);

			/* turn off LEDs */
			gpio_bit_reset(GPIOB, GPIO_PIN_1);
			gpio_bit_reset(GPIOB, GPIO_PIN_2);
			led_test(&tca9555);
 printf("\r\n USART printf example: please press the Tamper key \r\n");

    }

}

void led_test(sw_i2c_config *cfg)
{
	MyI2C_Start(cfg);						//I2C起始
	MyI2C_SendByte(cfg,0x42);	//发送从机地址，读写位为0，表示即将写入
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_SendByte(cfg,0x06);			//发送寄存器地址
	MyI2C_ReceiveAck(cfg);	
		//接收应答
	MyI2C_SendByte(cfg,0x00);				//发送要写入寄存器的数据
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_Stop(cfg);						//I2C终止
	
//	Delay_us(5);	
	MyI2C_Start(cfg);						//I2C起始
	MyI2C_SendByte(cfg,0x42);	//发送从机地址，读写位为0，表示即将写入
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_SendByte(cfg,0x02);			//发送寄存器地址
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_SendByte(cfg,0xf0);				//发送要写入寄存器的数据
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_Stop(cfg);						//I2C终止
	/* insert 200 ms delay */
	Delay_ms(200);

	MyI2C_Start(cfg);						//I2C起始
	MyI2C_SendByte(cfg,0x42);	//发送从机地址，读写位为0，表示即将写入
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_SendByte(cfg,0x06);			//发送寄存器地址
	MyI2C_ReceiveAck(cfg);	
		//接收应答
	MyI2C_SendByte(cfg,0x00);				//发送要写入寄存器的数据
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_Stop(cfg);						//I2C终止
	
//	Delay_us(5);	
	MyI2C_Start(cfg);						//I2C起始
	MyI2C_SendByte(cfg,0x42);	//发送从机地址，读写位为0，表示即将写入
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_SendByte(cfg,0x02);			//发送寄存器地址
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_SendByte(cfg,0x00);				//发送要写入寄存器的数据
	MyI2C_ReceiveAck(cfg);					//接收应答
	MyI2C_Stop(cfg);						//I2C终止
	
}

void write_9555_bit()
{




}

//dac PA4
void dac_init()
{
		rcu_periph_clock_enable(RCU_GPIOA);
		rcu_periph_clock_enable(RCU_DAC);
    gpio_init(GPIOA, GPIO_MODE_AIN, GPIO_OSPEED_50MHZ, GPIO_PIN_4);
    /* initialize DAC */
    dac_deinit(DAC0);
	
    /* DAC trigger disable */
    dac_trigger_disable(DAC0, DAC_OUT0);
    /* DAC wave mode config */
    dac_wave_mode_config(DAC0, DAC_OUT0, DAC_WAVE_DISABLE);

    /* DAC output buffer enable */
    dac_output_buffer_enable(DAC0, DAC_OUT0);
    /* DAC enable */
    dac_enable(DAC0, DAC_OUT0);
    dac_data_set(DAC0, DAC_OUT0, DAC_ALIGN_12B_L, 0xFFF0);

}
//uart  PA9 TX PA10 RX

void uart_init()
{


    /* enable GPIO clock */
    rcu_periph_clock_enable(RCU_GPIOA);

    /* enable USART clock */
    rcu_periph_clock_enable(RCU_USART0);

    /* connect port to USARTx_Tx */
    gpio_init(GPIOA, GPIO_MODE_AF_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_9);

    /* connect port to USARTx_Rx */
    gpio_init(GPIOA, GPIO_MODE_IN_FLOATING, GPIO_OSPEED_50MHZ, GPIO_PIN_10);

	   /* USART configure */
    usart_deinit(USART0);
    usart_baudrate_set(USART0, 115200U);
    usart_receive_config(USART0, USART_RECEIVE_ENABLE);
    usart_transmit_config(USART0, USART_TRANSMIT_ENABLE);
    usart_enable(USART0);

   

}


void can_net_init(void)
{
	// rcu_periph_clock_enable(RCU_AF);
    rcu_periph_clock_enable(RCU_GPIOB);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_7);
    gpio_bit_reset(GPIOB, GPIO_PIN_7);
	
	//CANO RX PA11 TX PA12 CAN1 RX PB5 TX PB6
	    /* enable GPIO clock */
    rcu_periph_clock_enable(RCU_GPIOA);

    /* enable USART clock */
    rcu_periph_clock_enable(RCU_CAN0);

    /* connect port to CANO RX*/
    gpio_init(GPIOA, GPIO_MODE_IPU, GPIO_OSPEED_50MHZ, GPIO_PIN_11);

    /* connect port to CANO TX*/
    gpio_init(GPIOA, GPIO_MODE_AF_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_12);

	//	nvic_irq_enable(CAN0_RX0_IRQn, 0, 0);
	
	   can_parameter_struct can_parameter;
    can_filter_parameter_struct can_filter;
    /* initialize CAN register */
    can_deinit(CAN0);

    /* initialize CAN */
    can_parameter.time_triggered = DISABLE;
    can_parameter.auto_bus_off_recovery = DISABLE;
    can_parameter.auto_wake_up = DISABLE;
    can_parameter.auto_retrans = ENABLE;
    can_parameter.rec_fifo_overwrite = DISABLE;
    can_parameter.trans_fifo_order = DISABLE;
    can_parameter.working_mode = CAN_NORMAL_MODE;
    can_parameter.resync_jump_width = CAN_BT_SJW_1TQ;
    can_parameter.time_segment_1 = CAN_BT_BS1_6TQ;
    can_parameter.time_segment_2 = CAN_BT_BS2_3TQ;
    /* baudrate 1Mbps */
    can_parameter.prescaler = 6;
    can_init(CAN0, &can_parameter);

    /* initialize filter */
    /* CAN0 filter number */
    can_filter.filter_number = 0;

    /* initialize filter */
    can_filter.filter_mode = CAN_FILTERMODE_MASK;
    can_filter.filter_bits = CAN_FILTERBITS_32BIT;
    /* configure filter ID, only the 0xaabb expand ID can be received */
    can_filter.filter_list_high = (uint16_t)(DEV_CAN0_ID >> 13U);
    can_filter.filter_list_low = ((uint16_t)(DEV_CAN0_ID << 3U)) | (1U << 2);
    /* configure filter mask */
    can_filter.filter_mask_high = 0x0000;
    can_filter.filter_mask_low = 0x0000;
    /* select receiver fifo */
    can_filter.filter_fifo_number = CAN_FIFO0;
    can_filter.filter_number = 0;
    can_filter.filter_enable = ENABLE;
   can_filter_init(&can_filter);


  /* enable CAN receive FIFO0 not empty interrupt */
    can_interrupt_enable(CAN0, CAN_INT_RFNE0);
		
		
		
    /* initialize transmit message */
    can_struct_para_init(CAN_TX_MESSAGE_STRUCT, &transmit_message);
    /* initialize transmit message */
    transmit_message.tx_sfid = 0x00;
    transmit_message.tx_efid = 0x00;
    transmit_message.tx_ft = CAN_FT_DATA;
    transmit_message.tx_ff = CAN_FF_EXTENDED;
    transmit_message.tx_dlen = 8;
    /* initialize receive message */
    can_struct_para_init(CAN_RX_MESSAGE_STRUCT, &receive_message);
		
		while(1)
		{
uint8_t pb7 = gpio_input_bit_get(GPIOB, GPIO_PIN_7);
printf("PB7 (STB) = %d\r\n", pb7);  // 必须是 0 ！
		transmit_message.tx_efid = DEV_CAN0_ID;
		transmit_message.tx_data[0] = 0xA0;
		transmit_message.tx_data[1] = 0xA1;
		transmit_message.tx_data[2] = 0xA2;
		transmit_message.tx_data[3] = 0xA3;
		transmit_message.tx_data[4] = 0xA4;
		transmit_message.tx_data[5] = 0xA5;
		transmit_message.tx_data[6] = 0xA6;
		transmit_message.tx_data[7] = 0xA7;
		printf("\r\n can0 transmit data:");
		/* transmit message */
    can_message_transmit(CAN0, &transmit_message);
		Delay_ms(200);
		}
		
}
