// The USB side of a smart card reader, on the USB host of the ESP32-P4

#include "../utils/secure_mem.h"
#include "ccid.h"
#include "ccid_link.h"
#include <esp_intr_alloc.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <string.h>
#include <usb/usb_host.h>

static const char *TAG = "CCID";

#define OUT_SIZE 1024
#define IN_SIZE 1024 // At least a packet
#define SEND_TIMEOUT_MS 5000
#define STOP_TIMEOUT_MS 1000

static struct {
  bool installed;
  bool port_off; // Although installed
  usb_host_client_handle_t client;
  uint8_t address; // Of a device that showed up, 0 for none
  usb_device_handle_t device;
  bool gone;
  bool claimed;
  ccid_interface_t reader;
  usb_transfer_t *out, *in;
  volatile bool cancelled;
} s;

static bool expired(int64_t start, uint32_t timeout_ms) {
  return esp_timer_get_time() - start >= (int64_t)timeout_ms * 1000;
}

static void event_cb(const usb_host_client_event_msg_t *event, void *arg) {
  (void)arg;
  if (event->event == USB_HOST_CLIENT_EVENT_NEW_DEV)
    s.address = event->new_dev.address;
  else if (event->event == USB_HOST_CLIENT_EVENT_DEV_GONE &&
           event->dev_gone.dev_hdl == s.device)
    s.gone = true;
}

// Everything the USB library does happens in here.
static void serve(void) {
  uint32_t flags = 0;
  if (s.client)
    (void)usb_host_client_handle_events(s.client, 1);
  (void)usb_host_lib_handle_events(s.client ? 0 : 1, &flags);
}

static void transfer_cb(usb_transfer_t *transfer) {
  *(volatile bool *)transfer->context = true;
}

static bool start_port(void) {
  if (!s.installed) {
    const usb_host_config_t config = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LOWMED,
    };
    esp_err_t err = usb_host_install(&config);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "USB host: %s", esp_err_to_name(err));
      return false;
    }
    s.installed = true;
    s.port_off = false;
  }
  if (s.port_off) {
    if (usb_host_lib_set_root_port_power(true) != ESP_OK)
      return false;
    s.port_off = false;
  }
  if (!s.client) {
    const usb_host_client_config_t config = {
        .is_synchronous = false,
        .max_num_event_msg = 5,
        .async = {.client_event_callback = event_cb, .callback_arg = NULL},
    };
    if (usb_host_client_register(&config, &s.client) != ESP_OK) {
      s.client = NULL;
      return false;
    }
  }
  return true;
}

// No transfer may be under way.
static void release_device(void) {
  if (!s.device)
    return;
  if (s.claimed)
    (void)usb_host_interface_release(s.client, s.device, s.reader.interface);
  s.claimed = false;
  if (s.out) {
    secure_memzero(s.out->data_buffer, s.out->data_buffer_size);
    (void)usb_host_transfer_free(s.out);
  }
  if (s.in) {
    secure_memzero(s.in->data_buffer, s.in->data_buffer_size);
    (void)usb_host_transfer_free(s.in);
  }
  s.out = s.in = NULL;
  (void)usb_host_device_close(s.client, s.device);
  s.device = NULL;
  s.gone = false;
}

static card_status_t open_device(uint8_t *descriptors, size_t *len) {
  const usb_config_desc_t *config = NULL;
  if (!s.device) {
    uint8_t address = s.address;
    s.address = 0;
    s.gone = false;
    if (usb_host_device_open(s.client, address, &s.device) != ESP_OK) {
      s.device = NULL;
      return CARD_IO;
    }
  }
  if (usb_host_get_active_config_descriptor(s.device, &config) != ESP_OK)
    return CARD_IO;
  *len = config->wTotalLength < CCID_LINK_MAX_DESCRIPTORS
             ? config->wTotalLength
             : CCID_LINK_MAX_DESCRIPTORS;
  memcpy(descriptors, config, *len);
  if (s.claimed || !ccid_find_interface(descriptors, *len, &s.reader))
    return CARD_OK; // The caller sees for itself that it is no reader

  if (s.reader.packet_in > IN_SIZE)
    return CARD_READER_UNSUPPORTED;
  if ((!s.out && usb_host_transfer_alloc(OUT_SIZE, 0, &s.out) != ESP_OK) ||
      (!s.in && usb_host_transfer_alloc(IN_SIZE, 0, &s.in) != ESP_OK))
    return CARD_USB_FAILED;
  if (usb_host_interface_claim(s.client, s.device, s.reader.interface,
                               s.reader.alternate) != ESP_OK)
    return CARD_USB_FAILED;
  s.claimed = true;
  return CARD_OK;
}

card_status_t ccid_link_open(uint8_t descriptors[CCID_LINK_MAX_DESCRIPTORS],
                             size_t *len, uint32_t timeout_ms) {
  *len = 0;
  if (s.cancelled)
    return CARD_CANCELLED;
  if (!start_port())
    return CARD_USB_FAILED;
  int64_t start = esp_timer_get_time();
  for (;;) {
    serve();
    if (s.gone)
      release_device();
    if (s.device || s.address)
      return open_device(descriptors, len);
    if (s.cancelled)
      return CARD_CANCELLED;
    if (expired(start, timeout_ms))
      return CARD_NO_READER;
  }
}

// Runs one transfer to its end, which is also what a timeout waits for.
static card_status_t run(usb_transfer_t *transfer, uint8_t endpoint,
                         size_t size, uint32_t timeout_ms) {
  volatile bool done = false;
  if (!s.device || !s.claimed || s.gone)
    return CARD_NO_READER;
  if (s.cancelled)
    return CARD_CANCELLED;
  transfer->device_handle = s.device;
  transfer->bEndpointAddress = endpoint;
  transfer->callback = transfer_cb;
  transfer->context = (void *)&done;
  transfer->num_bytes = (int)size;
  transfer->flags = 0;
  if (usb_host_transfer_submit(transfer) != ESP_OK)
    return s.gone ? CARD_NO_READER : CARD_IO;

  int64_t start = esp_timer_get_time();
  bool stopped = false;
  while (!done) {
    serve();
    if (!done && !stopped && !s.gone &&
        (s.cancelled || expired(start, timeout_ms))) {
      stopped = true;
      (void)usb_host_endpoint_halt(s.device, endpoint);
      (void)usb_host_endpoint_flush(s.device, endpoint);
    }
  }
  if (s.gone || transfer->status == USB_TRANSFER_STATUS_NO_DEVICE)
    return CARD_NO_READER;
  if (transfer->status == USB_TRANSFER_STATUS_COMPLETED)
    return CARD_OK;
  if (!stopped)
    (void)usb_host_endpoint_flush(s.device, endpoint);
  (void)usb_host_endpoint_clear(s.device, endpoint);
  return s.cancelled ? CARD_CANCELLED : CARD_IO;
}

card_status_t ccid_link_send(const uint8_t *data, size_t len) {
  if (!s.out)
    return CARD_NO_READER;
  if (len > OUT_SIZE)
    return CARD_IO;
  memcpy(s.out->data_buffer, data, len);
  card_status_t status =
      run(s.out, s.reader.endpoint_out, len, SEND_TIMEOUT_MS);
  secure_memzero(s.out->data_buffer, len);
  return status;
}

card_status_t ccid_link_receive(uint8_t *data, size_t size, size_t *len,
                                uint32_t timeout_ms) {
  *len = 0;
  if (!s.in)
    return CARD_NO_READER;
  card_status_t status =
      run(s.in, s.reader.endpoint_in, s.reader.packet_in, timeout_ms);
  size_t got = (size_t)s.in->actual_num_bytes;
  if (status == CARD_OK && got > size)
    status = CARD_IO;
  if (status == CARD_OK) {
    memcpy(data, s.in->data_buffer, got);
    *len = got;
  }
  secure_memzero(s.in->data_buffer, s.reader.packet_in);
  return status;
}

void ccid_link_close(void) {
  release_device();
  if (s.client) {
    if (usb_host_client_deregister(s.client) == ESP_OK)
      s.client = NULL;
    else
      ESP_LOGW(TAG, "USB client stays");
  }
  if (s.installed && !s.client) {
    // With the port off, nothing new shows up while the rest is let go. The
    // library must not be removed before it has forgotten every device.
    (void)usb_host_lib_set_root_port_power(false);
    (void)usb_host_device_free_all();
    int64_t start = esp_timer_get_time();
    while (s.installed && !expired(start, STOP_TIMEOUT_MS)) {
      serve();
      usb_host_lib_info_t info;
      if (usb_host_lib_info(&info) == ESP_OK && info.num_devices == 0 &&
          usb_host_uninstall() == ESP_OK)
        s.installed = false;
    }
    s.port_off = s.installed;
    if (s.installed)
      ESP_LOGW(TAG, "USB host stays on");
  }
  s.address = 0;
  s.cancelled = false;
}

void ccid_link_cancel(void) { s.cancelled = true; }
