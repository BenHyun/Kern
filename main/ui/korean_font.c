#include "korean_font.h"
#include "deflate_codec.h"
#include <stdlib.h>
#include <string.h>

// Made by tools/fonts/korean.py, which tells what is in it
extern const uint8_t file_start[] __asm__("_binary_korean_font_z_start");
extern const uint8_t file_end[] __asm__("_binary_korean_font_z_end");

#define HEAD_BYTES 10
#define MAX_BYTES (512 * 1024)
#define MAX_FONTS 4

static struct {
  uint8_t *data;
  uint16_t count, width, height;
  const uint16_t *codes;
  const uint8_t *advances, *boxes;
  // Copies of Kern's fonts that turn to the letters for what they lack
  struct {
    const lv_font_t *original;
    lv_font_t font, korean;
  } fonts[MAX_FONTS];
} s;

static bool get_letter(const lv_font_t *font, lv_font_glyph_dsc_t *glyph,
                       uint32_t letter, uint32_t next) {
  (void)next;
  size_t low = 0, high = s.count;
  while (low < high) {
    size_t middle = (low + high) / 2;
    if (s.codes[middle] < letter)
      low = middle + 1;
    else
      high = middle;
  }
  if (low == s.count || s.codes[low] != letter)
    return false;
  glyph->adv_w = s.advances[low];
  glyph->box_w = s.width;
  glyph->box_h = s.height;
  glyph->ofs_x = 0;
  glyph->ofs_y = (int16_t)-font->base_line;
  glyph->stride = 0;
  glyph->format = LV_FONT_GLYPH_FORMAT_A2;
  glyph->is_placeholder = false;
  glyph->gid.index = (uint32_t)low + 1; // 0 means none to LVGL
  return true;
}

static const void *get_picture(lv_font_glyph_dsc_t *glyph,
                               lv_draw_buf_t *buffer) {
  if (!glyph->gid.index)
    return NULL;
  size_t row = s.width / 4u;
  const uint8_t *from =
      s.boxes + (glyph->gid.index - 1) * row * (size_t)s.height;
  if (glyph->req_raw_bitmap)
    return from;
  uint32_t stride = lv_draw_buf_width_to_stride(s.width, LV_COLOR_FORMAT_A8);
  for (uint32_t y = 0; y < s.height; y++)
    for (uint32_t x = 0; x < s.width; x++)
      buffer->data[y * stride + x] =
          (uint8_t)((from[y * row + x / 4] >> (6 - 2 * (x % 4)) & 3) * 85);
  return buffer;
}

static bool load(void) {
  if (s.data)
    return true;
  size_t len = 0;
  uint8_t *data = deflate_decompress_zlib_alloc(
      file_start, (size_t)(file_end - file_start), &len, MAX_BYTES);
  uint16_t head[HEAD_BYTES / 2];
  if (data && len > HEAD_BYTES) {
    memcpy(head, data, sizeof(head));
    size_t row = head[1] / 4u;
    if (len == HEAD_BYTES + head[0] * (3 + row * head[2])) {
      s.data = data;
      s.count = head[0];
      s.width = head[1];
      s.height = head[2];
      s.codes = (const uint16_t *)(data + HEAD_BYTES);
      s.advances = data + HEAD_BYTES + 2 * (size_t)s.count;
      s.boxes = s.advances + s.count;
      return true;
    }
  }
  free(data);
  return false;
}

static const lv_font_t *with_korean(const lv_font_t *original) {
  for (size_t i = 0; i < MAX_FONTS; i++) {
    if (s.fonts[i].original == original || &s.fonts[i].font == original)
      return &s.fonts[i].font;
    if (s.fonts[i].original)
      continue;
    if (!load())
      break;
    s.fonts[i].original = original;
    s.fonts[i].font = *original;
    s.fonts[i].font.fallback = &s.fonts[i].korean;
    s.fonts[i].korean = (lv_font_t){.get_glyph_dsc = get_letter,
                                    .get_glyph_bitmap = get_picture,
                                    .line_height = s.height,
                                    .base_line = ((uint16_t *)s.data)[4],
                                    .fallback = original->fallback};
    return &s.fonts[i].font;
  }
  return original;
}

// Any letter from U+2000 on, but for the icons of LVGL in U+E000 to U+FFFF
static bool needs_it(const char *text) {
  for (; *text; text++) {
    unsigned char c = (unsigned char)*text;
    if (c >= 0xE2 && c <= 0xED)
      return true;
  }
  return false;
}

void korean_font_apply(lv_obj_t *obj) {
  if (lv_obj_check_type(obj, &lv_label_class) &&
      needs_it(lv_label_get_text(obj)))
    lv_obj_set_style_text_font(
        obj, with_korean(lv_obj_get_style_text_font(obj, LV_PART_MAIN)), 0);
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++)
    korean_font_apply(lv_obj_get_child(obj, (int32_t)i));
}
