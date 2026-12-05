#include "myapp_port.h"
#include "mx_fdcan1.h"
#include "slcan.h"
#include "can_test.h"
#include "u2c.h"
#include "u2c2.h"
#include "node.h"

/* What runs on FDCAN1 / the USB CDC interface */
#define APP_MODE_PHY_TEST 0  /* CAN FD physical layer test, periodic 64-byte frame */
#define APP_MODE_SLCAN    1  /* SLCAN ASCII bridge (Lawicel + CANable FD)          */
#define APP_MODE_U2C      2  /* U2C binary protocol over CDC, protocol/U2C_PROTOCOL.md */
#define APP_MODE_U2C2     3  /* U2C v2 over vendor bulk endpoints (WinUSB), protocol/U2C2_PROTOCOL.md */
#define APP_MODE          APP_MODE_U2C2

static hal_fdcan_handle_t *app_fdcan;

void led_blink_2()
{
    while (1) {
  	  HAL_GPIO_WritePin(HAL_GPIOA,HAL_GPIO_PIN_5,HAL_GPIO_PIN_SET);
  	  vTaskDelay(pdMS_TO_TICKS(500));
  	  HAL_GPIO_WritePin(HAL_GPIOA,HAL_GPIO_PIN_5,HAL_GPIO_PIN_RESET);
  	  vTaskDelay(pdMS_TO_TICKS(500));
    }

}

void hardware_init()
{
	hal_pcd_handle_t *hpcd;

	mx_gpio_default_init();
	hpcd = mx_usb_drd_fs_device_init();
	if (hpcd != NULL)
	{
		/* PMA layout: buffer descriptor table occupies 0x00-0x3F */
		HAL_PCD_PMAConfig(hpcd, 0x00, HAL_PCD_SNG_BUF, 0x40);  /* EP0 OUT */
		HAL_PCD_PMAConfig(hpcd, 0x80, HAL_PCD_SNG_BUF, 0x80);  /* EP0 IN */
		HAL_PCD_PMAConfig(hpcd, 0x81, HAL_PCD_SNG_BUF, 0xC0);  /* CDC notify IN / U2C v2 bulk IN */
		HAL_PCD_PMAConfig(hpcd, 0x01, HAL_PCD_SNG_BUF, 0x100); /* CDC data OUT / U2C v2 bulk OUT */
		HAL_PCD_PMAConfig(hpcd, 0x82, HAL_PCD_SNG_BUF, 0x140); /* CDC data IN */

		/* USBX calls FreeRTOS FromISR APIs: priority must be >= configMAX_SYSCALL_INTERRUPT_PRIORITY (5) */
		HAL_CORTEX_NVIC_SetPriority(USB_DRD_FS_IRQn, HAL_CORTEX_NVIC_PREEMP_PRIORITY_6, HAL_CORTEX_NVIC_SUB_PRIORITY_0);
	}
	app_fdcan = mx_fdcan1_init();
	/* TIM1 is the HAL timebase, already initialized by HAL_Init() */

}

void software_init()
{
#if APP_MODE == APP_MODE_U2C2
	/* Vendor USB device instead of the generated CDC ACM one */
	u2c2_init(app_fdcan);
#else
	/* The DCD is started in app_ux_device_thread_entry() once the scheduler runs */
	app_usbx_init();
#endif
#if APP_MODE == APP_MODE_U2C2
#elif APP_MODE == APP_MODE_PHY_TEST
	can_test_start(app_fdcan);
#elif APP_MODE == APP_MODE_SLCAN
	slcan_init(app_fdcan);
#else
	u2c_init(app_fdcan);
#endif
#if (APP_MODE == APP_MODE_U2C2) || (APP_MODE == APP_MODE_U2C)
	/* On-board CANopen / Cyphal node sharing the controller through can_core (NODE_PROTOCOL) */
	node_init();
#endif
}

void app_init()
{

	hardware_init();
	software_init();
}
