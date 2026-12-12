#ifndef USB_PIN_H
#define USB_PIN_H

#include <stdbool.h>
#include <stddef.h>

// Startup owns this lock for the lifetime of the player, not just a USB session.
void usb_pin_keep_code(void *start, size_t len);

// Called under the USB storage lock. A refused export leaves no temporary locks.
bool usb_pin_card(const char *mount_point);
void usb_unpin_card(void);

#endif
