/*
 * Cover Page
 *
 * A working calculator over everything else, for people who should not see
 * what the device is. The code set in the settings, typed on its own and
 * followed by "=", removes it. It hides the device; the PIN protects it.
 */

#ifndef COVER_H
#define COVER_H

#include <stdbool.h>

/* Whether the owner has set a code. */
bool cover_is_enabled(void);

/* opened_cb runs once the code was typed and the page is gone. */
void cover_create(void (*opened_cb)(void));
void cover_destroy(void);
bool cover_is_active(void);

#endif // COVER_H
