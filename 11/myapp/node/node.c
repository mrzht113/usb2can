#include "node.h"

#if NODE_PROTOCOL != NODE_PROTO_NONE

#include "can_core.h"
#include "mx_gpio_default.h"

#define NODE_TASK_STACK 768U   /* words */
#define NODE_TASK_PRIO  8U     /* just below the CAN Tx task */

static bool     node_led_on;
static uint32_t node_count;
static float    node_values[4];
static uint64_t node_start_us;
static uint64_t node_next_update_us;

void node_led(uint8_t cmd)
{
  node_led_on = (cmd == 2U) ? !node_led_on : (cmd != 0U);
  HAL_GPIO_WritePin(PA5_PORT, PA5_PIN, node_led_on ? HAL_GPIO_PIN_SET : HAL_GPIO_PIN_RESET);
}

bool node_led_state(void)
{
  return node_led_on;
}

uint32_t node_uptime_s(void)
{
  return (uint32_t)((can_core_now_us64() - node_start_us) / 1000000U);
}

uint32_t node_counter(void)
{
  return node_count;
}

float node_value(int i)
{
  return ((i >= 0) && (i < 4)) ? node_values[i] : 0.0f;
}

/* sin(2*pi*x) for x in [0, 1): parabolic approximation with one correction step (error < 0.1 %).
 * Enough for demo values and ~4 KB smaller than sinf() from libm. */
static float node_sin_turns(float x)
{
  float y;

  x -= (float)(int)x;
  if (x > 0.5f)
  {
    x -= 1.0f;                        /* now in (-0.5, 0.5] */
  }
  y = 8.0f * x - 16.0f * x * (x < 0.0f ? -x : x);
  return 0.225f * (y * (y < 0.0f ? -y : y) - y) + y;
}

/* Counter and four sine values with a 10 s period, phase shifted by 90 degrees */
static void node_update_values(uint64_t now_us)
{
  const float t = (float)((now_us - node_start_us) % 10000000U) / 10000000.0f;

  node_count++;
  for (int i = 0; i < 4; i++)
  {
    node_values[i] = node_sin_turns(t + (float)i * 0.25f);
  }
}

static void node_task(void *argument)
{
  const can_core_node_cfg_t cfg = {NODE_BITRATE, NODE_SP, NODE_DATA_BITRATE, NODE_DATA_SP};
  can_core_frame_t frame;

  (void)argument;
  node_start_us = can_core_now_us64();
  node_update_values(node_start_us);
  if (!can_core_node_start(&cfg, xTaskGetCurrentTaskHandle()))
  {
    vTaskDelete(NULL);   /* bit rate not possible with the CAN clock */
  }
  node_proto_init();

  for (;;)
  {
    uint64_t now;

    /* Woken by received frames; at least every millisecond for the protocol timers */
    (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1));
    while (can_core_node_recv(&frame))
    {
      node_proto_rx(&frame);
    }
    now = can_core_now_us64();
    if (now >= node_next_update_us)
    {
      node_next_update_us = now + 100000U;
      node_update_values(now);
    }
    node_proto_poll(now);
  }
}

void node_init(void)
{
  (void)xTaskCreate(node_task, "node", NODE_TASK_STACK, NULL, NODE_TASK_PRIO, NULL);
}

#endif
