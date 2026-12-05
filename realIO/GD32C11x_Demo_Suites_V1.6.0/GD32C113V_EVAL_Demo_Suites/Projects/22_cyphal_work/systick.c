/*!
    \file    systick.c
    \brief   the systick configuration file

    \version 2025-08-14, V1.6.0, demo for GD32C113V
*/

/*
    Copyright (c) 2025, GigaDevice Semiconductor Inc.

    Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

    1. Redistributions of source code must retain the above copyright notice, this
       list of conditions and the following disclaimer.
    2. Redistributions in binary form must reproduce the above copyright notice,
       this list of conditions and the following disclaimer in the documentation
       and/or other materials provided with the distribution.
    3. Neither the name of the copyright holder nor the names of its contributors
       may be used to endorse or promote products derived from this software without
       specific prior written permission.

    THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
OF SUCH DAMAGE.
*/

#include "gd32c11x.h"
#include "systick.h"

volatile static uint32_t delay;


/*!
    \brief      configure systick
    \param[in]  none
    \param[out] none
    \retval     none
*/
void systick_config(void)
{
   
    if(SysTick_Config(SystemCoreClock / 1000000U)) {
        /* capture error */
        while(1) {
        }
    }
    /* configure the systick handler priority */
    NVIC_SetPriority(SysTick_IRQn, 0x00U);
}

/*!
    \brief      delay a time in milliseconds
    \param[in]  count: count in milliseconds
    \param[out] none
    \retval     none
*/

void delay_1us(uint32_t count)
{
    delay = count;

    while(0U != delay) {
    }
}

void delay_1ms(uint32_t count)
{
	delay_1us(count*1000);
}

/*!
    \brief      delay decrement
    \param[in]  none
    \param[out] none
    \retval     none
*/
void delay_decrement(void)
{
    if(0U != delay) {
        delay--;
    }
}

/*
 * 微秒时基用 TIMER5（1 MHz，16 位，溢出中断累加高位）：
 *   原来的 Delay_us 直接改写 SysTick，而 SysTick 是 FreeRTOS 的时基，调度器启动后一调用就把节拍打乱；
 *   也不能用 DWT 周期计数器：J-Link 连接 / 断开时会改写 DEMCR/DWT，断开后计数器停住，
 *   时间冻结，Delay_us 死循环（实测：接着 J-Link 时一切正常，一断开 CAN 就不发了）。
 */
static volatile uint32_t s_tim_high;       /* TIMER5 溢出次数 */

void dwt_init(void)
{
	uint32_t apb1, tclk;
	rcu_periph_clock_enable(RCU_TIMER5);
	/* APB1 分频不为 1 时，定时器时钟是 APB1 的 2 倍 */
	apb1 = rcu_clock_freq_get(CK_APB1);
	tclk = (apb1 == rcu_clock_freq_get(CK_AHB)) ? apb1 : apb1 * 2U;
	TIMER_CTL0(TIMER5) = 0U;
	TIMER_PSC(TIMER5) = tclk / 1000000U - 1U;
	TIMER_CAR(TIMER5) = 0xFFFFU;
	TIMER_SWEVG(TIMER5) = TIMER_SWEVG_UPG;     /* 装载分频值 */
	TIMER_INTF(TIMER5) = 0U;
	TIMER_DMAINTEN(TIMER5) = TIMER_DMAINTEN_UPIE;
	s_tim_high = 0U;
	nvic_irq_enable(TIMER5_IRQn, 1U, 0U);       /* 不调 FreeRTOS API */
	TIMER_CTL0(TIMER5) = TIMER_CTL0_CEN;
}

void TIMER5_IRQHandler(void)
{
	if (TIMER_INTF(TIMER5) & TIMER_INTF_UPIF)
	{
		TIMER_INTF(TIMER5) = ~TIMER_INTF_UPIF;
		s_tim_high++;
	}
}

/* 上电以来的微秒数（64 位），任何上下文都可调用 */
uint64_t micros64(void)
{
	uint32_t primask = __get_PRIMASK();
	uint32_t high, cnt;
	__disable_irq();
	high = s_tim_high;
	cnt = TIMER_CNT(TIMER5) & 0xFFFFU;
	/* 已经溢出、中断还没来得及处理（关中断期间）：补上 */
	if ((TIMER_INTF(TIMER5) & TIMER_INTF_UPIF) && cnt < 0x8000U)
	{
		high++;
	}
	__set_PRIMASK(primask);
	return ((uint64_t)high << 16) | cnt;
}

/**
  * @brief  微秒级延时（忙等，不占 SysTick）
  * @param  xus 延时时长
  * @retval 无
  */
void Delay_us(uint32_t xus)
{
	const uint64_t end = micros64() + xus + 1U;   /* +1：不足 1 us 的起点误差 */
	while (micros64() < end)
	{
	}
}

/**
  * @brief  毫秒级延时（忙等）。任务里请用 vTaskDelay，让出 CPU
  * @param  xms 延时时长，范围：0~4294967295
  * @retval 无
  */
void Delay_ms(uint32_t xms)
{
	while(xms--)
	{
		Delay_us(1000);
	}
}
 
/**
  * @brief  秒级延时
  * @param  xs 延时时长，范围：0~4294967295
  * @retval 无
  */
void Delay_s(uint32_t xs)
{
	while(xs--)
	{
		Delay_ms(1000);
	}
} 
			   



