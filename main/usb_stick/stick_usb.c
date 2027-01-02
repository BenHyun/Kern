// The USB side of a memory stick, on the USB host of the ESP32-P4: the
// "Bulk-Only Transport" that every stick speaks, and a few SCSI commands.

#include "../utils/secure_mem.h"
#include "stick_link.h"
#include <esp_intr_alloc.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>
#include <usb/usb_host.h>

static const char *TAG = "STICK";

#define BUFFER_SIZE 8192 // For DMA, in internal memory
#define MAX_PACKET 512
#define TRANSFER_TIMEOUT_MS 10000 // Sticks can pause for long when they write
#define CONTROL_TIMEOUT_MS 2000
#define READY_TIMEOUT_MS 5000
#define STOP_TIMEOUT_MS 1000
#define TRIES 3

#define COMMAND_LEN 31
#define STATUS_LEN 13
#define COMMAND_SIGNATURE 0x43425355u
#define STATUS_SIGNATURE 0x53425355u

// What a stick gives as the reason when a command fails
enum {
  SENSE_NOT_READY = 2,
  SENSE_UNKNOWN = 5,
  SENSE_ATTENTION = 6,
  SENSE_PROTECTED = 7,
};

static struct {
  bool installed;
  bool port_off; // Although installed
  usb_host_client_handle_t client;
  uint8_t address; // Of a device that showed up, 0 for none
  usb_device_handle_t device;
  bool gone;
  bool claimed;
  uint8_t interface, alternate;
  uint8_t in, out;    // Endpoints
  uint16_t packet_in; // Their packets
  usb_transfer_t *bulk, *control;
  uint32_t tag;
  uint8_t sense;
  stick_size_t size;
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

static void free_transfer(usb_transfer_t **transfer) {
  if (*transfer) {
    secure_memzero((*transfer)->data_buffer, (*transfer)->data_buffer_size);
    (void)usb_host_transfer_free(*transfer);
  }
  *transfer = NULL;
}

// No transfer may be under way.
static void release_device(void) {
  if (!s.device)
    return;
  if (s.claimed)
    (void)usb_host_interface_release(s.client, s.device, s.interface);
  s.claimed = false;
  free_transfer(&s.bulk);
  free_transfer(&s.control);
  (void)usb_host_device_close(s.client, s.device);
  s.device = NULL;
  s.gone = false;
}

// --- Transfers -----------------------------------------------------------

static void stop(uint8_t endpoint) {
  (void)usb_host_endpoint_halt(s.device, endpoint);
  (void)usb_host_endpoint_flush(s.device, endpoint);
}

/* Runs one transfer to its end, which is also what a timeout waits for.
 * *stalled tells that the stick refused it. */
static stick_status_t run(uint8_t endpoint, size_t size, size_t *got,
                          bool *stalled) {
  volatile bool done = false;
  usb_transfer_t *t = s.bulk;
  *got = 0;
  *stalled = false;
  if (!s.device || !s.claimed || s.gone)
    return STICK_NO_DEVICE;
  if (s.cancelled)
    return STICK_CANCELLED;
  t->device_handle = s.device;
  t->bEndpointAddress = endpoint;
  t->callback = transfer_cb;
  t->context = (void *)&done;
  t->num_bytes = (int)size;
  t->flags = 0;
  if (usb_host_transfer_submit(t) != ESP_OK)
    return s.gone ? STICK_NO_DEVICE : STICK_IO;

  int64_t start = esp_timer_get_time();
  bool stopped = false;
  while (!done) {
    serve();
    if (!done && !stopped && !s.gone &&
        (s.cancelled || expired(start, TRANSFER_TIMEOUT_MS))) {
      stopped = true;
      stop(endpoint);
    }
  }
  if (s.gone || t->status == USB_TRANSFER_STATUS_NO_DEVICE)
    return STICK_NO_DEVICE;
  if (t->status == USB_TRANSFER_STATUS_COMPLETED) {
    *got = (size_t)t->actual_num_bytes;
    return STICK_OK;
  }
  *stalled = t->status == USB_TRANSFER_STATUS_STALL;
  if (stopped)
    (void)usb_host_endpoint_clear(s.device, endpoint);
  return s.cancelled ? STICK_CANCELLED : STICK_IO;
}

// A request without data on the control endpoint
static stick_status_t control(const usb_setup_packet_t *setup) {
  volatile bool done = false;
  usb_transfer_t *t = s.control;
  if (s.gone)
    return STICK_NO_DEVICE;
  memcpy(t->data_buffer, setup, sizeof(*setup));
  t->device_handle = s.device;
  t->bEndpointAddress = 0;
  t->callback = transfer_cb;
  t->context = (void *)&done;
  t->num_bytes = sizeof(*setup);
  t->flags = 0;
  if (usb_host_transfer_submit_control(s.client, t) != ESP_OK)
    return s.gone ? STICK_NO_DEVICE : STICK_IO;
  int64_t start = esp_timer_get_time();
  while (!done) {
    serve();
    // It cannot be stopped. A stick that never answers has to be pulled out,
    // or loses its power here.
    if (!done && !s.gone && expired(start, CONTROL_TIMEOUT_MS)) {
      ESP_LOGW(TAG, "No answer, turning the port off");
      (void)usb_host_lib_set_root_port_power(false);
      s.port_off = true;
      start = INT64_MAX / 2;
    }
  }
  if (s.gone)
    return STICK_NO_DEVICE;
  return t->status == USB_TRANSFER_STATUS_COMPLETED ? STICK_OK : STICK_IO;
}

// Has an endpoint work again, here and on the stick.
static stick_status_t clear_endpoint(uint8_t endpoint) {
  stop(endpoint);
#ifdef USB_HOST_RESET_ENDPOINT_PID_SUPPORTED
  (void)usb_host_endpoint_reset_data_toggle(s.device, endpoint);
#endif
  (void)usb_host_endpoint_clear(s.device, endpoint);
  const usb_setup_packet_t setup = {
      .bmRequestType = 0x02, // To an endpoint
      .bRequest = USB_B_REQUEST_CLEAR_FEATURE,
      .wValue = 0, // Halt
      .wIndex = endpoint,
  };
  return control(&setup);
}

static void recover(void) {
  const usb_setup_packet_t reset = {
      .bmRequestType = 0x21, // Of the class, to an interface
      .bRequest = 0xFF,
      .wIndex = s.interface,
  };
  if (s.gone || control(&reset) == STICK_NO_DEVICE ||
      clear_endpoint(s.in) == STICK_NO_DEVICE)
    return;
  (void)clear_endpoint(s.out);
}

// --- Commands ------------------------------------------------------------

static void put32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++)
    p[i] = (uint8_t)(v >> 8 * i);
}

static uint32_t get32(const uint8_t *p) {
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

static uint32_t get32be(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 |
         p[3];
}

/* One command with up to BUFFER_SIZE bytes of data, into data_in or from
 * data_out. *refused tells that the stick understood it, but will not. */
static stick_status_t command(const uint8_t *cdb, size_t cdb_len,
                              uint8_t *data_in, const uint8_t *data_out,
                              size_t len, bool *refused) {
  uint8_t *p = s.bulk->data_buffer;
  size_t got, have = 0;
  bool stalled;
  *refused = false;
  memset(p, 0, COMMAND_LEN);
  put32(p, COMMAND_SIGNATURE);
  put32(p + 4, ++s.tag);
  put32(p + 8, (uint32_t)len);
  p[12] = data_in ? 0x80 : 0;
  p[14] = (uint8_t)cdb_len;
  memcpy(p + 15, cdb, cdb_len);
  stick_status_t status = run(s.out, COMMAND_LEN, &got, &stalled);

  if (status == STICK_OK && len) {
    if (data_out)
      memcpy(p, data_out, len);
    size_t size =
        data_in ? (len + s.packet_in - 1) / s.packet_in * s.packet_in : len;
    status = run(data_in ? s.in : s.out, size, &have, &stalled);
    if (status == STICK_OK && data_in)
      memcpy(data_in, p, have < len ? have : len);
    secure_memzero(p, size);
    if (stalled) // It says why in its status.
      status = clear_endpoint(data_in ? s.in : s.out);
  }
  if (status == STICK_OK) {
    status = run(s.in, s.packet_in, &got, &stalled);
    if (stalled) {
      status = clear_endpoint(s.in);
      if (status == STICK_OK)
        status = run(s.in, s.packet_in, &got, &stalled);
    }
  }
  if (status == STICK_OK &&
      (got != STATUS_LEN || get32(p) != STATUS_SIGNATURE ||
       get32(p + 4) != s.tag || p[12] > 1))
    status = STICK_IO;
  if (status == STICK_IO) {
    recover();
  } else if (status == STICK_OK && p[12]) {
    *refused = true;
    status = STICK_IO;
  } else if (status == STICK_OK && (have < len || get32(p + 8))) {
    status = STICK_IO;
  }
  return s.gone ? STICK_NO_DEVICE : status;
}

/* A command, and the reason in s.sense if the stick refuses it */
static stick_status_t ask(const uint8_t *cdb, size_t cdb_len, uint8_t *data_in,
                          const uint8_t *data_out, size_t len) {
  bool refused;
  s.sense = 0;
  stick_status_t status =
      command(cdb, cdb_len, data_in, data_out, len, &refused);
  if (!refused)
    return status;
  const uint8_t why[6] = {0x03, 0, 0, 0, 18, 0};
  uint8_t sense[18] = {0};
  status = command(why, sizeof(why), sense, NULL, sizeof(sense), &refused);
  if (status == STICK_NO_DEVICE || status == STICK_CANCELLED)
    return status;
  // Some answer with fewer bytes, which is as good.
  s.sense = sense[2] & 0x0F;
  return STICK_IO;
}

static stick_status_t get_ready(void) {
  static const uint8_t test[6] = {0}, capacity[10] = {0x25};
  int64_t start = esp_timer_get_time();
  for (;;) {
    stick_status_t status = ask(test, sizeof(test), NULL, NULL, 0);
    if (status == STICK_OK) {
      uint8_t p[8];
      status = ask(capacity, sizeof(capacity), p, NULL, sizeof(p));
      if (status == STICK_OK) {
        s.size.sectors = (uint64_t)get32be(p) + 1;
        s.size.sector_size = get32be(p + 4);
        // More than 2 TB would need other commands.
        bool good = get32be(p) != UINT32_MAX && s.size.sector_size >= 512 &&
                    s.size.sector_size <= 4096 &&
                    !(s.size.sector_size & (s.size.sector_size - 1));
        return good ? STICK_OK : STICK_NOT_A_STICK;
      }
    }
    if (status != STICK_IO || expired(start, READY_TIMEOUT_MS))
      return status;
    if (s.sense != SENSE_ATTENTION)
      vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// --- The device ----------------------------------------------------------

// The interface of a stick: mass storage, SCSI, Bulk-Only
static bool find_interface(const uint8_t *p, size_t len) {
  bool inside = false;
  s.in = s.out = 0;
  for (size_t at = 0; at + 2 <= len && p[at] >= 2 && p[at] <= len - at;
       at += p[at]) {
    const uint8_t *d = p + at;
    if (d[1] == USB_B_DESCRIPTOR_TYPE_INTERFACE && d[0] >= 9) {
      if (inside && s.in && s.out)
        return true;
      inside = d[5] == 0x08 && d[6] == 0x06 && d[7] == 0x50;
      s.interface = d[2];
      s.alternate = d[3];
      s.in = s.out = 0;
    } else if (inside && d[1] == USB_B_DESCRIPTOR_TYPE_ENDPOINT && d[0] >= 7 &&
               (d[3] & 3) == 2) {
      if (!(d[2] & 0x80)) {
        s.out = d[2];
      } else {
        s.in = d[2];
        s.packet_in = (uint16_t)((d[4] | d[5] << 8) & 0x7FF);
      }
    }
  }
  return inside && s.in && s.out;
}

static stick_status_t open_device(void) {
  const usb_config_desc_t *config = NULL;
  if (!s.device) {
    uint8_t address = s.address;
    s.address = 0;
    s.gone = false;
    if (usb_host_device_open(s.client, address, &s.device) != ESP_OK) {
      s.device = NULL;
      return STICK_IO;
    }
  }
  if (!s.claimed) {
    if (usb_host_get_active_config_descriptor(s.device, &config) != ESP_OK)
      return STICK_IO;
    if (!find_interface((const uint8_t *)config, config->wTotalLength) ||
        !s.packet_in || s.packet_in > MAX_PACKET)
      return STICK_NOT_A_STICK;
    if ((!s.bulk &&
         usb_host_transfer_alloc(BUFFER_SIZE, 0, &s.bulk) != ESP_OK) ||
        (!s.control && usb_host_transfer_alloc(64, 0, &s.control) != ESP_OK))
      return STICK_NO_MEMORY;
    if (usb_host_interface_claim(s.client, s.device, s.interface,
                                 s.alternate) != ESP_OK)
      return STICK_USB_FAILED;
    s.claimed = true;
  }
  return get_ready();
}

stick_status_t stick_link_open(stick_size_t *size, uint32_t timeout_ms) {
  if (s.cancelled)
    return STICK_CANCELLED;
  if (!start_port())
    return STICK_USB_FAILED;
  int64_t start = esp_timer_get_time();
  for (;;) {
    serve();
    if (s.gone)
      release_device();
    if (s.device || s.address) {
      stick_status_t status = open_device();
      *size = s.size;
      return status;
    }
    if (s.cancelled)
      return STICK_CANCELLED;
    if (expired(start, timeout_ms))
      return STICK_NO_DEVICE;
  }
}

stick_status_t stick_link_check(void) {
  serve();
  if (s.cancelled)
    return STICK_CANCELLED;
  return s.device && s.claimed && !s.gone ? STICK_OK : STICK_NO_DEVICE;
}

static stick_status_t transfer(uint64_t sector, uint32_t count,
                               uint8_t *data_in, const uint8_t *data_out) {
  if (!s.claimed)
    return STICK_NO_DEVICE;
  if (sector > s.size.sectors || count > s.size.sectors - sector)
    return STICK_IO;
  size_t size = s.size.sector_size;
  while (count) {
    uint32_t n = BUFFER_SIZE / size < count ? BUFFER_SIZE / size : count;
    const uint8_t cdb[10] = {data_in ? 0x28 : 0x2A,
                             0,
                             (uint8_t)(sector >> 24),
                             (uint8_t)(sector >> 16),
                             (uint8_t)(sector >> 8),
                             (uint8_t)sector,
                             0,
                             (uint8_t)(n >> 8),
                             (uint8_t)n,
                             0};
    stick_status_t status = STICK_IO;
    for (int i = 0; i < TRIES && status == STICK_IO; i++) {
      status = ask(cdb, sizeof(cdb), data_in, data_out, n * size);
      if (status == STICK_IO && s.sense == SENSE_PROTECTED)
        status = STICK_PROTECTED;
      if (status == STICK_IO && s.sense == SENSE_NOT_READY)
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (status != STICK_OK)
      return status;
    sector += n;
    count -= n;
    if (data_in)
      data_in += n * size;
    else
      data_out += n * size;
  }
  return STICK_OK;
}

stick_status_t stick_link_read(uint64_t sector, uint32_t count, uint8_t *data) {
  return transfer(sector, count, data, NULL);
}

stick_status_t stick_link_write(uint64_t sector, uint32_t count,
                                const uint8_t *data) {
  return transfer(sector, count, NULL, data);
}

stick_status_t stick_link_flush(void) {
  static const uint8_t flush[10] = {0x35};
  if (!s.claimed)
    return STICK_NO_DEVICE;
  stick_status_t status = ask(flush, sizeof(flush), NULL, NULL, 0);
  // Sticks without a cache do not know this command.
  return status == STICK_IO && s.sense == SENSE_UNKNOWN ? STICK_OK : status;
}

void stick_link_close(void) {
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

void stick_link_cancel(void) { s.cancelled = true; }
