// Word Grid - Words as a metal seed plate shows them

#include "word_grid.h"
#include "theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <wally_bip39.h>

#define BITS WORD_GRID_BITS
#define DOUBT_COLOR lv_color_hex(0xFF9800)

typedef struct {
  const word_grid_row_t *rows;
  size_t count;
  int selected;
  bool reversed;
  size_t guides; // Rows and columns of guide dots: none or one
  size_t first;  // Row shown first
  void (*tapped_cb)(size_t row);
} grid_t;

typedef struct {
  size_t blocks, per_block;
  int32_t block_w, cell, row_h, top; // `top` is where the first row starts
  int32_t index_w, word_w;
  int32_t block_x;
} layout_t;

static const char *const weights[BITS] = {"20\n48", "10\n24", "5\n12", "2\n56",
                                          "1\n28",  "64",     "32",    "16",
                                          "8",      "4",      "2",     "1"};

const char *word_grid_weight(size_t column) {
  return column < BITS ? weights[column] : "";
}

const char *word_grid_word(uint16_t number) {
  struct words *list = NULL;
  if (number < 1 || number > 2048 ||
      bip39_get_wordlist(NULL, &list) != WALLY_OK || !list)
    return NULL;
  return bip39_get_word_by_index(list, number - 1);
}

static size_t shown_rows(const grid_t *g) {
  return g->guides ? WORD_GRID_PLATE_WORDS : g->count;
}

static int32_t text_width(const char *text) {
  lv_point_t size;
  lv_text_get_size(&size, text, theme_font_small(), 0, 0, LV_COORD_MAX,
                   LV_TEXT_FLAG_NONE);
  return size.x;
}

static layout_t lay_out(const grid_t *g, int32_t w, int32_t h) {
  layout_t best = {0};
  // A blank plate is shown as it is.
  for (size_t blocks = 1; blocks <= (g->guides ? 1 : 2); blocks++) {
    layout_t l = {.blocks = blocks,
                  .per_block = (shown_rows(g) + blocks - 1) / blocks};
    if (l.per_block == 0)
      l.per_block = 1;
    int32_t gap = theme_small_padding();
    l.index_w = text_width("00") + gap;
    l.word_w = text_width("mushroom") + 2 * gap; // Among the widest
    l.top = 2 * lv_font_get_line_height(LV_FONT_DEFAULT) + 4;
    int32_t columns = BITS + (int32_t)g->guides;
    l.row_h = (h - l.top) / (int32_t)(l.per_block + g->guides);
    l.block_w = w / (int32_t)blocks;
    l.cell = LV_MIN((l.block_w - l.index_w - l.word_w) / columns, l.row_h);
    l.row_h = g->guides ? l.cell : LV_MIN(l.row_h, l.cell * 3 / 2);
    int32_t used = l.index_w + l.word_w + l.cell * columns;
    l.block_x = (l.block_w - used) / 2;
    // Narrow columns break their labels into single digits, if there is room.
    lv_point_t digits;
    lv_text_get_size(&digits, "48", LV_FONT_DEFAULT, 0, 0, LV_COORD_MAX,
                     LV_TEXT_FLAG_NONE);
    int32_t more = 2 * lv_font_get_line_height(LV_FONT_DEFAULT);
    int32_t rows = (int32_t)(l.per_block + g->guides);
    if (l.cell < digits.x && l.top + more + rows * l.row_h <= h)
      l.top += more;
    // The guides take the place before the first row and column.
    l.top += (int32_t)g->guides * l.row_h;
    l.index_w += (int32_t)g->guides * l.cell;
    if (l.cell > best.cell)
      best = l;
  }
  return best;
}

static void draw_text(lv_layer_t *layer, const char *text,
                      const lv_font_t *font, lv_color_t color,
                      lv_text_align_t align, int32_t x, int32_t y, int32_t w,
                      int32_t h) {
  lv_point_t size;
  lv_text_get_size(&size, text, font, 0, 0, w, LV_TEXT_FLAG_NONE);
  lv_draw_label_dsc_t label;
  lv_draw_label_dsc_init(&label);
  label.color = color;
  label.font = font;
  label.align = align;
  label.text = text;
  label.text_local = 1; // LVGL draws later: it must keep its own copy
  lv_area_t area = {x, y + (h - size.y) / 2, x + w - 1,
                    y + (h - size.y) / 2 + size.y};
  lv_draw_label(layer, &label, &area);
}

static void draw_dot(lv_layer_t *layer, const layout_t *l, int32_t x, int32_t y,
                     int32_t size, lv_color_t color) {
  lv_draw_rect_dsc_t dot;
  lv_draw_rect_dsc_init(&dot);
  dot.radius = LV_RADIUS_CIRCLE;
  dot.bg_color = color;
  int32_t dx = x + (l->cell - size + 1) / 2, dy = y + (l->row_h - size + 1) / 2;
  lv_area_t round = {dx, dy, dx + size - 1, dy + size - 1};
  lv_draw_rect(layer, &dot, &round);
}

// `x` and `y` are where the first square of the words is.
static void draw_guides(lv_layer_t *layer, const layout_t *l, int32_t x,
                        int32_t y) {
  int32_t size = LV_MIN(l->cell, l->row_h) * 5 / 8;
  for (int32_t c = -1; c < BITS; c++)
    draw_dot(layer, l, x + c * l->cell, y - l->row_h, size, highlight_color());
  for (int32_t r = 0; r < WORD_GRID_PLATE_WORDS; r++)
    draw_dot(layer, l, x - l->cell, y + r * l->row_h, size, highlight_color());
}

static void draw_row(lv_layer_t *layer, const grid_t *g, const layout_t *l,
                     size_t i, int32_t x, int32_t y) {
  static const word_grid_row_t empty;
  const word_grid_row_t *row = i < g->count ? &g->rows[i] : &empty;
  bool selected = (int)i == g->selected;
  char index[4];
  snprintf(index, sizeof(index), "%u", (unsigned)(i + 1) % 100);
  draw_text(layer, index, theme_font_small(),
            selected ? highlight_color() : secondary_color(),
            LV_TEXT_ALIGN_RIGHT, x, y,
            l->index_w - (int32_t)g->guides * l->cell - theme_small_padding(),
            l->row_h);

  x += l->index_w;
  lv_draw_rect_dsc_t box;
  lv_draw_rect_dsc_init(&box);
  box.border_width = 1;
  box.border_color = selected ? highlight_color() : disabled_color();
  int32_t big = LV_MIN(l->cell, l->row_h) * 5 / 8;
  for (size_t c = 0; c < BITS; c++) {
    uint16_t bit = (uint16_t)(1u << (g->reversed ? c : BITS - 1 - c));
    bool on = row->number & bit, doubt = row->doubt & bit;
    int32_t cx = x + (int32_t)c * l->cell;
    // Shades of four columns each, to find one's place on the plate.
    box.bg_color = panel_color();
    box.bg_opa = (c / 4) % 2 ? LV_OPA_TRANSP : LV_OPA_COVER;
    lv_area_t cell = {cx, y, cx + l->cell, y + l->row_h};
    lv_draw_rect(layer, &box, &cell);

    int32_t size = on ? big : LV_MAX(2, big / 5);
    draw_dot(layer, l, cx, y, size,
             doubt      ? DOUBT_COLOR
             : !on      ? disabled_color()
             : selected ? highlight_color()
                        : primary_color());
    if (doubt && !on) {
      int32_t rx = cx + (l->cell - big + 1) / 2;
      int32_t ry = y + (l->row_h - big + 1) / 2;
      lv_draw_rect_dsc_t dot;
      lv_draw_rect_dsc_init(&dot);
      dot.radius = LV_RADIUS_CIRCLE;
      dot.bg_opa = LV_OPA_TRANSP;
      dot.border_width = 2;
      dot.border_color = DOUBT_COLOR;
      lv_area_t ring = {rx, ry, rx + big - 1, ry + big - 1};
      lv_draw_rect(layer, &dot, &ring);
    }
  }

  if (i >= g->count)
    return; // Left empty on a plate with room for more words
  const char *word = word_grid_word(row->number);
  draw_text(layer, word ? word : "?", theme_font_small(),
            !word      ? error_color()
            : selected ? highlight_color()
                       : primary_color(),
            LV_TEXT_ALIGN_LEFT, x + BITS * l->cell + theme_small_padding(), y,
            l->word_w, l->row_h);
}

static void draw_cb(lv_event_t *e) {
  const grid_t *g = lv_event_get_user_data(e);
  lv_obj_t *obj = lv_event_get_target_obj(e);
  lv_layer_t *layer = lv_event_get_layer(e);
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  layout_t l = lay_out(g, lv_area_get_width(&area), lv_area_get_height(&area));
  for (size_t b = 0; b < l.blocks; b++) {
    int32_t x = area.x1 + (int32_t)b * l.block_w + l.block_x;
    for (size_t c = 0; c < BITS; c++)
      draw_text(layer, weights[g->reversed ? BITS - 1 - c : c], LV_FONT_DEFAULT,
                secondary_color(), LV_TEXT_ALIGN_CENTER,
                x + l.index_w + (int32_t)c * l.cell, area.y1, l.cell,
                l.top - (int32_t)g->guides * l.row_h - 4);
    if (g->guides)
      draw_guides(layer, &l, x + l.index_w, area.y1 + l.top);
    for (size_t r = 0; r < l.per_block && b * l.per_block + r < shown_rows(g);
         r++)
      draw_row(layer, g, &l, g->first + b * l.per_block + r, x,
               area.y1 + l.top + (int32_t)r * l.row_h);
  }
}

static void clicked_cb(lv_event_t *e) {
  const grid_t *g = lv_event_get_user_data(e);
  lv_indev_t *indev = lv_indev_active();
  if (!g->tapped_cb || !indev)
    return;
  lv_point_t point;
  lv_indev_get_point(indev, &point);
  lv_area_t area;
  lv_obj_get_coords(lv_event_get_target_obj(e), &area);
  layout_t l = lay_out(g, lv_area_get_width(&area), lv_area_get_height(&area));
  int32_t x = point.x - area.x1, y = point.y - area.y1 - l.top;
  if (x < 0 || y < 0 || l.row_h < 1)
    return;
  size_t block = (size_t)(x / l.block_w), row = (size_t)(y / l.row_h);
  size_t index = g->first + block * l.per_block + row;
  if (block < l.blocks && row < l.per_block && index < g->count)
    g->tapped_cb(index);
}

static void deleted_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }

lv_obj_t *word_grid_create(lv_obj_t *parent, const word_grid_row_t *rows,
                           size_t count, int32_t width, int32_t height,
                           void (*tapped_cb)(size_t row)) {
  grid_t *g = calloc(1, sizeof(*g));
  if (!g)
    return NULL;
  g->rows = rows;
  g->count = count;
  g->selected = -1;
  g->tapped_cb = tapped_cb;
  lv_obj_t *obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_set_size(obj, width, height);
  lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_user_data(obj, g);
  lv_obj_add_event_cb(obj, draw_cb, LV_EVENT_DRAW_MAIN, g);
  lv_obj_add_event_cb(obj, clicked_cb, LV_EVENT_CLICKED, g);
  lv_obj_add_event_cb(obj, deleted_cb, LV_EVENT_DELETE, g);
  return obj;
}

void word_grid_refresh(lv_obj_t *grid, size_t count) {
  grid_t *g = lv_obj_get_user_data(grid);
  g->count = count;
  lv_obj_invalidate(grid);
}

void word_grid_set_reversed(lv_obj_t *grid, bool reversed) {
  grid_t *g = lv_obj_get_user_data(grid);
  g->reversed = reversed;
  lv_obj_invalidate(grid);
}

void word_grid_show_blank_plate(lv_obj_t *grid, size_t first) {
  grid_t *g = lv_obj_get_user_data(grid);
  g->guides = 1;
  g->first = first + WORD_GRID_PLATE_WORDS <= WORD_GRID_MAX_WORDS ? first : 0;
  lv_obj_invalidate(grid);
}

void word_grid_select(lv_obj_t *grid, int row) {
  grid_t *g = lv_obj_get_user_data(grid);
  g->selected = row;
  lv_obj_invalidate(grid);
}
