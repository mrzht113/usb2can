#include "usb_vendor.h"
#include "u2c2_proto.h"
#include <string.h>
#include "stm32_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "ux_api.h"
#include "ux_device_stack.h"
#include "ux_utility.h"
#include "ux_dcd_stm32.h"
#include "mx_usb_drd_fs.h"

#define USB_VENDOR_POOL_SIZE   (10U * 1024U)
#define USB_VENDOR_FS_MPS      64U
#define USB_VENDOR_HS_MPS      512U

#define STR_MANUFACTURER       1U
#define STR_PRODUCT            2U
#define STR_SERIAL             3U
#define STR_INTERFACE          4U

static __ALIGNED(4) UCHAR usb_vendor_pool[USB_VENDOR_POOL_SIZE];
static const usb_vendor_callbacks_t *usb_vendor_cb;
static UX_SLAVE_ENDPOINT *volatile usb_vendor_ep_in;
static UX_SLAVE_ENDPOINT *volatile usb_vendor_ep_out;
static char usb_vendor_sn[17];

/******************************************************************************/
/* Descriptors                                                                */
/******************************************************************************/
#define LO(x) ((uint8_t)((x) & 0xFFU))
#define HI(x) ((uint8_t)(((x) >> 8) & 0xFFU))

#define DEVICE_DESCRIPTOR                                                        \
  0x12, 0x01, 0x01, 0x02,              /* USB 2.01: BOS is supported */          \
  0x00, 0x00, 0x00, 0x40,              /* class per interface, EP0 64 bytes */   \
  LO(U2C2_USB_VID), HI(U2C2_USB_VID), LO(U2C2_USB_PID), HI(U2C2_USB_PID),        \
  LO(U2C2_USB_BCD_DEVICE), HI(U2C2_USB_BCD_DEVICE),                              \
  STR_MANUFACTURER, STR_PRODUCT, STR_SERIAL, 0x01

#define CONFIG_DESCRIPTOR(mps)                                                   \
  0x09, 0x02, 32, 0x00, 0x01, 0x01, 0x00, 0x80, 0x32,                            \
  0x09, 0x04, 0x00, 0x00, 0x02,                                                  \
  U2C2_IF_CLASS, U2C2_IF_SUBCLASS, U2C2_IF_PROTOCOL, STR_INTERFACE,              \
  0x07, 0x05, U2C2_EP_OUT, 0x02, LO(mps), HI(mps), 0x00,                         \
  0x07, 0x05, U2C2_EP_IN,  0x02, LO(mps), HI(mps), 0x00

/* MS OS 2.0 descriptor set: header + CompatibleID "WINUSB" + DeviceInterfaceGUIDs */
#define MS_OS_20_SET_LEN       162U

#define BOS_DESCRIPTOR                                                           \
  0x05, 0x0F, 33, 0x00, 0x01,                                                    \
  0x1C, 0x10, 0x05, 0x00,                        /* platform capability */       \
  0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,  /* MS OS 2.0 platform UUID */   \
  0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,                                \
  0x00, 0x00, 0x03, 0x06,                        /* Windows 8.1 and later */     \
  LO(MS_OS_20_SET_LEN), HI(MS_OS_20_SET_LEN), U2C2_MS_VENDOR_CODE, 0x00

static UCHAR usb_vendor_fs_framework[] =
{
  DEVICE_DESCRIPTOR,
  CONFIG_DESCRIPTOR(USB_VENDOR_FS_MPS),
  BOS_DESCRIPTOR
};

static UCHAR usb_vendor_hs_framework[] =
{
  DEVICE_DESCRIPTOR,
  0x0A, 0x06, 0x00, 0x02, 0x00, 0x00, 0x00, 0x40, 0x01, 0x00, /* device qualifier */
  CONFIG_DESCRIPTOR(USB_VENDOR_HS_MPS),
  BOS_DESCRIPTOR
};

static UCHAR usb_vendor_langid[] = {0x09, 0x04};
static UCHAR usb_vendor_strings[160];
static ULONG usb_vendor_strings_len;
static uint8_t usb_vendor_ms_os_set[MS_OS_20_SET_LEN];

static void usb_vendor_add_string(uint8_t index, const char *text)
{
  const uint32_t n = (uint32_t)strlen(text);
  UCHAR *p = &usb_vendor_strings[usb_vendor_strings_len];

  /* USBX string framework entry: language id, index, length, ASCII characters */
  p[0] = 0x09;
  p[1] = 0x04;
  p[2] = index;
  p[3] = (UCHAR)n;
  memcpy(&p[4], text, n);
  usb_vendor_strings_len += 4U + n;
}

static uint32_t put16(uint8_t *p, uint32_t v)
{
  p[0] = LO(v);
  p[1] = HI(v);
  return 2U;
}

static uint32_t put_utf16(uint8_t *p, const char *s, uint32_t extra_nuls)
{
  uint32_t n = 0U;

  while (*s != '\0')
  {
    n += put16(&p[n], (uint8_t)*s++);
  }
  for (uint32_t i = 0U; i < extra_nuls; i++)
  {
    n += put16(&p[n], 0U);
  }
  return n;
}

static void usb_vendor_build_ms_os_set(void)
{
  static const char name[] = "DeviceInterfaceGUIDs";
  uint8_t *p = usb_vendor_ms_os_set;
  uint32_t n = 0U;
  const uint32_t name_len = (sizeof(name)) * 2U;                   /* UTF-16 with NUL       */
  const uint32_t data_len = (sizeof(U2C2_INTERFACE_GUID) + 1U) * 2U; /* REG_MULTI_SZ: 2 NULs  */

  /* Set header */
  n += put16(&p[n], 10U);
  n += put16(&p[n], 0x0000U);            /* MS_OS_20_SET_HEADER_DESCRIPTOR */
  n += put16(&p[n], 0x0000U);
  n += put16(&p[n], 0x0603U);            /* dwWindowsVersion 0x06030000 */
  n += put16(&p[n], MS_OS_20_SET_LEN);

  /* Compatible ID: WINUSB */
  n += put16(&p[n], 20U);
  n += put16(&p[n], 0x0003U);            /* MS_OS_20_FEATURE_COMPATBLE_ID */
  memcpy(&p[n], "WINUSB\0\0\0\0\0\0\0\0\0\0", 16U);
  n += 16U;

  /* Registry property: DeviceInterfaceGUIDs (REG_MULTI_SZ) */
  n += put16(&p[n], 10U + name_len + data_len);
  n += put16(&p[n], 0x0004U);            /* MS_OS_20_FEATURE_REG_PROPERTY */
  n += put16(&p[n], 0x0007U);            /* REG_MULTI_SZ */
  n += put16(&p[n], name_len);
  n += put_utf16(&p[n], name, 1U);
  n += put16(&p[n], data_len);
  n += put_utf16(&p[n], U2C2_INTERFACE_GUID, 2U);

  configASSERT(n == MS_OS_20_SET_LEN);
}

/* Device-recipient vendor request carrying the MS OS 2.0 vendor code, wIndex 7 */
static UINT usb_vendor_ms_os_request(ULONG request, ULONG value, ULONG index, ULONG length,
                                     UCHAR *buffer, ULONG *buffer_length)
{
  UX_PARAMETER_NOT_USED(request);
  UX_PARAMETER_NOT_USED(value);

  if (index != 0x07U)
  {
    return UX_ERROR;
  }
  *buffer_length = (length < MS_OS_20_SET_LEN) ? length : MS_OS_20_SET_LEN;
  memcpy(buffer, usb_vendor_ms_os_set, *buffer_length);
  return UX_SUCCESS;
}

/******************************************************************************/
/* USBX class                                                                 */
/******************************************************************************/
static UINT usb_vendor_request(UX_SLAVE_CLASS_COMMAND *command)
{
  UX_SLAVE_DEVICE *device = &_ux_system_slave->ux_system_slave_device;
  UX_SLAVE_TRANSFER *tr = &device->ux_slave_device_control_endpoint.ux_slave_endpoint_transfer_request;
  const UCHAR *setup = tr->ux_slave_transfer_request_setup;
  const uint8_t type = setup[UX_SETUP_REQUEST_TYPE];
  const uint8_t request = setup[UX_SETUP_REQUEST];
  const uint16_t value = (uint16_t)_ux_utility_short_get((UCHAR *)setup + UX_SETUP_VALUE);
  const uint32_t length = _ux_utility_short_get((UCHAR *)setup + UX_SETUP_LENGTH);

  UX_PARAMETER_NOT_USED(command);

  if (((type & UX_REQUEST_TYPE) != UX_REQUEST_TYPE_VENDOR) || (usb_vendor_cb == NULL))
  {
    return UX_ERROR;
  }

  if ((type & UX_REQUEST_DIRECTION) == UX_REQUEST_IN)
  {
    int32_t n = usb_vendor_cb->request_in(request, value, tr->ux_slave_transfer_request_data_pointer,
                                          UX_SLAVE_REQUEST_CONTROL_MAX_LENGTH);
    if (n < 0)
    {
      return UX_ERROR;
    }
    if ((uint32_t)n > length)
    {
      n = (int32_t)length;
    }
    tr->ux_slave_transfer_request_phase = UX_TRANSFER_PHASE_DATA_OUT;
    (void)_ux_device_stack_transfer_request(tr, (ULONG)n, length);
    return UX_SUCCESS;
  }

  /* OUT: the data stage has already been received into the control buffer */
  return usb_vendor_cb->request_out(request, value, tr->ux_slave_transfer_request_data_pointer, length)
         ? UX_SUCCESS : UX_ERROR;
}

static UINT usb_vendor_entry(UX_SLAVE_CLASS_COMMAND *command)
{
  switch (command->ux_slave_class_command_request)
  {
    case UX_SLAVE_CLASS_COMMAND_INITIALIZE:
    case UX_SLAVE_CLASS_COMMAND_UNINITIALIZE:
      return UX_SUCCESS;

    case UX_SLAVE_CLASS_COMMAND_QUERY:
      return (command->ux_slave_class_command_class == U2C2_IF_CLASS) ? UX_SUCCESS : UX_NO_CLASS_MATCH;

    case UX_SLAVE_CLASS_COMMAND_ACTIVATE:
    {
      UX_SLAVE_INTERFACE *itf = (UX_SLAVE_INTERFACE *)command->ux_slave_class_command_interface;
      UX_SLAVE_ENDPOINT *ep = itf->ux_slave_interface_first_endpoint;

      while (ep != UX_NULL)
      {
        if ((ep->ux_slave_endpoint_descriptor.bEndpointAddress & UX_ENDPOINT_DIRECTION) == UX_ENDPOINT_IN)
        {
          usb_vendor_ep_in = ep;
        }
        else
        {
          usb_vendor_ep_out = ep;
        }
        ep = ep->ux_slave_endpoint_next_endpoint;
      }
      return UX_SUCCESS;
    }

    case UX_SLAVE_CLASS_COMMAND_DEACTIVATE:
    {
      UX_SLAVE_ENDPOINT *in = usb_vendor_ep_in;
      UX_SLAVE_ENDPOINT *out = usb_vendor_ep_out;

      usb_vendor_ep_in = UX_NULL;
      usb_vendor_ep_out = UX_NULL;
      if (in != UX_NULL)
      {
        _ux_device_stack_transfer_all_request_abort(in, UX_TRANSFER_BUS_RESET);
      }
      if (out != UX_NULL)
      {
        _ux_device_stack_transfer_all_request_abort(out, UX_TRANSFER_BUS_RESET);
      }
      return UX_SUCCESS;
    }

    case UX_SLAVE_CLASS_COMMAND_REQUEST:
      return usb_vendor_request(command);

    default:
      return UX_FUNCTION_NOT_SUPPORTED;
  }
}

/******************************************************************************/
/* Bulk transfers                                                             */
/******************************************************************************/
bool usb_vendor_configured(void)
{
  return (usb_vendor_ep_in != UX_NULL) && (usb_vendor_ep_out != UX_NULL);
}

uint32_t usb_vendor_max_transfer(void)
{
  return UX_SLAVE_REQUEST_DATA_MAX_LENGTH;
}

bool usb_vendor_read(const uint8_t **data, uint32_t *len)
{
  UX_SLAVE_ENDPOINT *ep = usb_vendor_ep_out;
  UX_SLAVE_TRANSFER *tr;

  *len = 0U;
  if (ep == UX_NULL)
  {
    return false;
  }
  tr = &ep->ux_slave_endpoint_transfer_request;
  if (_ux_device_stack_transfer_request(tr, UX_SLAVE_REQUEST_DATA_MAX_LENGTH, UX_SLAVE_REQUEST_DATA_MAX_LENGTH) != UX_SUCCESS)
  {
    return false;
  }
  *data = tr->ux_slave_transfer_request_data_pointer;
  *len = tr->ux_slave_transfer_request_actual_length;
  return *len > 0U;
}

uint8_t *usb_vendor_in_buffer(void)
{
  UX_SLAVE_ENDPOINT *ep = usb_vendor_ep_in;
  return (ep == UX_NULL) ? NULL : ep->ux_slave_endpoint_transfer_request.ux_slave_transfer_request_data_pointer;
}

bool usb_vendor_write(uint32_t len)
{
  UX_SLAVE_ENDPOINT *ep = usb_vendor_ep_in;

  if ((ep == UX_NULL) || (len == 0U) || (len > UX_SLAVE_REQUEST_DATA_MAX_LENGTH))
  {
    return false;
  }
  /* host_length > len makes the stack end a transfer on a packet boundary with a ZLP */
  return _ux_device_stack_transfer_request(&ep->ux_slave_endpoint_transfer_request, len, len + 1U) == UX_SUCCESS;
}

/******************************************************************************/
/* Init                                                                       */
/******************************************************************************/
void usb_vendor_serial(char serial[16])
{
  memcpy(serial, usb_vendor_sn, 16U);
}

static void usb_vendor_fill_serial(void)
{
  static const char hex[] = "0123456789ABCDEF";
  hal_device_uid_t uid;
  uint32_t words[2] = {0U, 0U};

  if (HAL_GetDeviceUniqueID(&uid) == HAL_OK)
  {
    words[0] = uid.uid_0 ^ uid.uid_2;
    words[1] = uid.uid_1;
  }
  for (uint32_t i = 0U; i < 16U; i++)
  {
    usb_vendor_sn[i] = hex[(words[i / 8U] >> (28U - ((i % 8U) * 4U))) & 0xFU];
  }
  usb_vendor_sn[16] = '\0';
}

static void usb_vendor_start_task(void *argument)
{
  UX_PARAMETER_NOT_USED(argument);

  /* Bind USBX to the PCD and start the controller (enables the D+ pull-up) */
  ux_dcd_stm32_initialize(0, (ULONG)mx_usb_drd_fs_device_gethandle());
  vTaskDelete(NULL);
}

uint32_t usb_vendor_init(const usb_vendor_callbacks_t *callbacks)
{
  UINT status;

  usb_vendor_cb = callbacks;
  usb_vendor_fill_serial();
  usb_vendor_build_ms_os_set();

  usb_vendor_strings_len = 0U;
  usb_vendor_add_string(STR_MANUFACTURER, "usb2can");
  usb_vendor_add_string(STR_PRODUCT, "USB2CAN U2C v2");
  usb_vendor_add_string(STR_SERIAL, usb_vendor_sn);
  usb_vendor_add_string(STR_INTERFACE, "U2C v2 bulk");

  status = ux_system_initialize(usb_vendor_pool, USB_VENDOR_POOL_SIZE, UX_NULL, 0);
  if (status != UX_SUCCESS)
  {
    return status;
  }

  status = ux_device_stack_initialize(usb_vendor_hs_framework, sizeof(usb_vendor_hs_framework),
                                      usb_vendor_fs_framework, sizeof(usb_vendor_fs_framework),
                                      usb_vendor_strings, usb_vendor_strings_len,
                                      usb_vendor_langid, sizeof(usb_vendor_langid), UX_NULL);
  if (status != UX_SUCCESS)
  {
    return status;
  }

  status = ux_device_stack_class_register((UCHAR *)"u2c2", usb_vendor_entry, 1U, 0U, UX_NULL);
  if (status != UX_SUCCESS)
  {
    return status;
  }

  status = ux_device_stack_microsoft_extension_register(U2C2_MS_VENDOR_CODE, usb_vendor_ms_os_request);
  if (status != UX_SUCCESS)
  {
    return status;
  }

  if (xTaskCreate(usb_vendor_start_task, "usb_start", 256U, NULL, 10U, NULL) != pdPASS)
  {
    return UX_THREAD_ERROR;
  }
  return UX_SUCCESS;
}
