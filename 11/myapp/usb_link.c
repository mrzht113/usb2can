#include "usb_link.h"
#include "FreeRTOS.h"
#include "semphr.h"

static UX_SLAVE_CLASS_CDC_ACM *volatile usb_link_cdc;
static SemaphoreHandle_t usb_link_tx_mutex;

void usb_link_init(void)
{
  if (usb_link_tx_mutex == NULL)
  {
    usb_link_tx_mutex = xSemaphoreCreateMutex();
  }
}

/* Name kept for the CubeMX generated CDC ACM callbacks */
void slcan_cdc_attach(UX_SLAVE_CLASS_CDC_ACM *cdc_acm)
{
  usb_link_cdc = cdc_acm;
}

bool usb_link_connected(void)
{
  return usb_link_cdc != NULL;
}

bool usb_link_read(uint8_t *buf, uint32_t size, uint32_t *actual)
{
  UX_SLAVE_CLASS_CDC_ACM *cdc = usb_link_cdc;
  ULONG n = 0U;

  *actual = 0U;
  if (cdc == NULL)
  {
    return false;
  }
  /* A zero length completion (host closed the port, transfer aborted) must not
     turn the caller into a busy loop that starves the USBX threads */
  if ((ux_device_class_cdc_acm_read(cdc, (UCHAR *)buf, size, &n) != UX_SUCCESS) || (n == 0U))
  {
    return false;
  }
  *actual = (uint32_t)n;
  return true;
}

void usb_link_write(const void *buf, uint32_t len)
{
  UX_SLAVE_CLASS_CDC_ACM *cdc = usb_link_cdc;
  ULONG actual;

  if ((cdc == NULL) || (len == 0U) || (usb_link_tx_mutex == NULL))
  {
    return;
  }

  xSemaphoreTake(usb_link_tx_mutex, portMAX_DELAY);
  (void)ux_device_class_cdc_acm_write(cdc, (UCHAR *)buf, len, &actual);
  xSemaphoreGive(usb_link_tx_mutex);
}
