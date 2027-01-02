#ifndef STICK_STATUS_H
#define STICK_STATUS_H

typedef enum {
  STICK_OK = 0,
  STICK_CANCELLED,
  STICK_NO_DEVICE,      // Nothing plugged in, or pulled out
  STICK_NOT_A_STICK,    // Another USB device
  STICK_USB_FAILED,     // The port could not be started
  STICK_IO,             // A read or write failed
  STICK_PROTECTED,      // Cannot be written to
  STICK_NO_FILESYSTEM,  // Neither FAT nor exFAT
  STICK_NTFS,           // Kern does not read this one
  STICK_BL_UNSUPPORTED, // BitLocker, but not finished or too old
  STICK_BL_NO_PASSWORD, // BitLocker that no password opens
  STICK_BL_DAMAGED,     // Its headers do not make sense
  STICK_WRONG_PASSWORD,
  STICK_NO_MEMORY,
  STICK_NOT_FOUND,
  STICK_TOO_BIG,
  STICK_FULL,
  STICK_BAD_FILE,       // Not what its name says
  STICK_FILE_ENCRYPTED, // An Excel file with a password of its own
} stick_status_t;

#endif // STICK_STATUS_H
