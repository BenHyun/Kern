// Dice Scan Page - Read loose dice from one camera shot, then review them

#ifndef DICE_SCAN_H
#define DICE_SCAN_H

#include <lvgl.h>
#include <stdbool.h>
#include <stddef.h>

/**
 * @brief Create the scan page: camera preview, detection, then a review of
 * every die over the photo.
 *
 * Nothing leaves the page until the user has accepted the review.
 *
 * @param return_cb Called when the user accepts or leaves. The caller then
 * reads dice_scan_get_rolls() and destroys the page.
 */
void dice_scan_page_create(lv_obj_t *parent, void (*return_cb)(void));
void dice_scan_page_show(void);
void dice_scan_page_hide(void);
void dice_scan_page_destroy(void);

/**
 * @brief Copy the accepted rolls ('1'..'6', reading order, NUL-terminated).
 *
 * @return Number of rolls, or 0 if the user left without accepting or they do
 * not fit.
 */
size_t dice_scan_get_rolls(char *out, size_t out_size);

#endif // DICE_SCAN_H
