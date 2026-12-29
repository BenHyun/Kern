#pragma once
#include <stdbool.h>
#include "kbd.h"
void usb_start(bool flashing_port);
bool usb_mounted(void);
bool usb_caps(void);
void usb_pump(void);                 // hands the host the next report
bool usb_flashing_port_alive(void);  // a computer is on the other USB-C port
