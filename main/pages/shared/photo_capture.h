// Photo Capture - Camera preview that turns into one photo when tapped

#ifndef PHOTO_CAPTURE_H
#define PHOTO_CAPTURE_H

#include <lvgl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A square RGB565 picture. It may show a secret: free it with photo_free(),
// which wipes it.
typedef struct {
  uint8_t *pixels;
  size_t bytes;
  uint32_t size; // Pixels a side
} photo_t;

/**
 * @brief Show the live camera in `screen`, with a title, a hint and a back
 * button.
 *
 * @param taken_cb Called on the UI task once the user has tapped, with the
 * camera stopped. The photo is the part of the frame that was in view, at the
 * camera's resolution, and belongs to the callee. What was put in `screen`
 * stays for the caller to remove.
 * @param leave_cb Called when the user goes back. The caller then calls
 * photo_capture_stop().
 * @return false if the camera or memory is not available.
 */
bool photo_capture_start(lv_obj_t *screen, const char *title, const char *hint,
                         void (*taken_cb)(photo_t photo),
                         void (*leave_cb)(void));

// Stops the camera and wipes the buffers. Safe at any time. Delete `screen`, or
// what is in it, before: it shows them.
void photo_capture_stop(void);

void photo_free(photo_t *photo);
// NULL without memory. photo->size squared bytes, for the caller to wipe.
uint8_t *photo_to_gray(const photo_t *photo);
// Box-averages down to `size` pixels a side.
bool photo_shrink(const photo_t *photo, uint32_t size, photo_t *shrunk);
// The descriptor points into the photo.
lv_image_dsc_t photo_image(const photo_t *photo);

#endif // PHOTO_CAPTURE_H
