// Plate Template - Where to get the page to print for punching a blank plate

#ifndef PLATE_TEMPLATE_H
#define PLATE_TEMPLATE_H

#include <lvgl.h>

#define PLATE_TEMPLATE_BUTTON "Get template"

/**
 * @brief Cover `screen` with the address of the template, also as a QR code.
 *
 * A tap removes it, and so does deleting `screen`.
 */
void plate_template_show(lv_obj_t *screen);

#endif // PLATE_TEMPLATE_H
