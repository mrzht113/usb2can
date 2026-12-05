#include "board.h"
#include "gd32c11x.h"
#include "systick.h"

#define UID_BASE_ADDR 0x1FFFF7E8U

static void adc_init(void)
{
    rcu_periph_clock_enable(RCU_ADC0);
    rcu_adc_clock_config(RCU_CKADC_CKAPB2_DIV8);             /* 120 MHz / 8 = 15 MHz */
    gpio_init(GPIOB, GPIO_MODE_AIN, GPIO_OSPEED_50MHZ, GPIO_PIN_0);

    adc_deinit(ADC0);
    adc_mode_config(ADC_MODE_FREE);
    adc_data_alignment_config(ADC0, ADC_DATAALIGN_RIGHT);
    adc_channel_length_config(ADC0, ADC_REGULAR_CHANNEL, 1U);
    adc_regular_channel_config(ADC0, 0U, ADC_CHANNEL_8, ADC_SAMPLETIME_55POINT5);
    adc_external_trigger_source_config(ADC0, ADC_REGULAR_CHANNEL, ADC0_1_EXTTRIG_REGULAR_NONE);
    adc_external_trigger_config(ADC0, ADC_REGULAR_CHANNEL, ENABLE);
    adc_enable(ADC0);
    Delay_us(100);
    adc_calibration_enable(ADC0);
}

static void dac_setup(void)
{
    rcu_periph_clock_enable(RCU_DAC);
    gpio_init(GPIOA, GPIO_MODE_AIN, GPIO_OSPEED_50MHZ, GPIO_PIN_4);
    dac_deinit(DAC0);
    dac_trigger_disable(DAC0, DAC_OUT0);
    dac_wave_mode_config(DAC0, DAC_OUT0, DAC_WAVE_DISABLE);
    dac_output_buffer_enable(DAC0, DAC_OUT0);
    dac_enable(DAC0, DAC_OUT0);
    dac_data_set(DAC0, DAC_OUT0, DAC_ALIGN_12B_R, 0U);
}

void board_init(void)
{
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_AF);
    /* 关 JTAG、保留 SWD：放出 PB3（9555 INT#）、PB4（CAN1_CTL） */
    gpio_pin_remap_config(GPIO_SWJ_SWDPENABLE_REMAP, ENABLE);

    /* LED9 / LED10：低电平亮，先灭 */
    gpio_bit_set(GPIOB, GPIO_PIN_1 | GPIO_PIN_2);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_1 | GPIO_PIN_2);

    /* CAN1 收发器先待机，bsp_can_init 再打开 */
    gpio_bit_set(GPIOB, GPIO_PIN_4);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, GPIO_PIN_4);

    /* 9555 INT#（开漏，板上上拉） */
    gpio_init(GPIOB, GPIO_MODE_IPU, GPIO_OSPEED_2MHZ, GPIO_PIN_3);

    adc_init();
    dac_setup();
}

void board_led_run(int on)
{
    if (on)
        GPIO_BC(GPIOB) = GPIO_PIN_1;
    else
        GPIO_BOP(GPIOB) = GPIO_PIN_1;
}

void board_led_can(int on)
{
    if (on)
        GPIO_BC(GPIOB) = GPIO_PIN_2;
    else
        GPIO_BOP(GPIOB) = GPIO_PIN_2;
}

void board_led_can_toggle(void)
{
    GPIO_OCTL(GPIOB) ^= GPIO_PIN_2;
}

uint16_t board_adc_read(void)
{
    uint32_t n = 0U;
    adc_flag_clear(ADC0, ADC_FLAG_EOC);
    adc_software_trigger_enable(ADC0, ADC_REGULAR_CHANNEL);
    while ((adc_flag_get(ADC0, ADC_FLAG_EOC) == RESET) && (n++ < 10000U))
    {
    }
    return (uint16_t)(adc_regular_data_read(ADC0) & 0x0FFFU);
}

void board_dac_write(uint16_t v)
{
    if (v > 4095U)
        v = 4095U;
    dac_data_set(DAC0, DAC_OUT0, DAC_ALIGN_12B_R, v);
}

void board_uid(uint8_t out[12])
{
    const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE_ADDR;
    uint32_t i;
    for (i = 0U; i < 3U; i++)
    {
        const uint32_t w = uid[i];
        out[4U * i + 0U] = (uint8_t)w;
        out[4U * i + 1U] = (uint8_t)(w >> 8);
        out[4U * i + 2U] = (uint8_t)(w >> 16);
        out[4U * i + 3U] = (uint8_t)(w >> 24);
    }
}
