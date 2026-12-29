#ifndef CARD_STATUS_H
#define CARD_STATUS_H

/* What can go wrong between Kern and a smart card, from the plug to the
 * application on the card. */
typedef enum {
  CARD_OK = 0,
  CARD_NO_READER,    // Nothing on the USB port
  CARD_NOT_A_READER, // Something else than a smart card reader is
  CARD_READER_UNSUPPORTED,
  CARD_USB_FAILED, // The USB port could not be started
  CARD_NO_CARD,    // The reader is empty
  CARD_MUTE,       // There is a card, but it does not answer
  CARD_IO,         // The conversation broke off
  CARD_CANCELLED,
  CARD_NO_APPLET, // The card has no SeedKeeper on it
  CARD_LOCKED,    // Too many wrong PINs
  CARD_WRONG_PIN,
  CARD_NOT_ALLOWED, // The item may not leave the card in the clear
  CARD_FULL,
  CARD_NOT_FOUND,
  CARD_TOO_OLD,    // The applet cannot do this
  CARD_BAD_DATA,   // What the card gave back is damaged
  CARD_REFUSED,    // Any other answer
  CARD_OTHER_KEYS, // Than those Kern was given for it
  CARD_NO_FILE,    // The applet to install is not at hand
  CARD_BAD_KEYS,   // The keys for the card cannot be read
} card_status_t;

#endif // CARD_STATUS_H
