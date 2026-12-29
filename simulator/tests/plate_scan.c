/* Drive the metal plate pages as a user does, with rendered photos as the
 * camera: read a plate, correct a row, turn it, hand the words to the editor,
 * and show them as a plate again. Published test mnemonics. */
#include "pages/load_mnemonic/plate_scan.h"
#include "core/key.h"
#include "drive.h"
#include "pages/home/backup/backup_menu.h"
#include "pages/home/backup/mnemonic_plate.h"
#include "pages/load_mnemonic/load_menu.h"
#include "pages/shared/mnemonic_editor.h"
#include "sim_video.h"
#include "ui/word_grid.h"
#include "video/video.h"
#include <stdio.h>

#define WORDS_24                                                               \
  "letter advice cage absurd amount doctor acoustic avoid letter advice cage " \
  "absurd amount doctor acoustic avoid letter advice cage absurd amount "      \
  "doctor acoustic bless"
#define WORDS_12                                                               \
  "legal winner thank year wave sausage worth useful legal winner thank "      \
  "yellow"

static unsigned returns;
static char selected[256];

static void returned(void) { ++returns; }

static bool select_mnemonic(const char *mnemonic, void (*retry_cb)(void)) {
  (void)retry_cb;
  snprintf(selected, sizeof(selected), "%s", mnemonic);
  return true;
}

static void show_plate(const char *fixtures, const char *name) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%s.jpg", fixtures, name);
  sim_video_set_qr_image(path);
}

static void take_photo(void) {
  run_timers(300);
  tap(theme_screen_width() / 2, theme_screen_height() / 2);
}

static void capture_titled(const char *title) {
  pass_guide(title);
  take_photo();
}

static void capture(void) { capture_titled("Metal Plate"); }

/* The two button matrices of the row page, by their number of keys. */
static lv_obj_t *matrix(lv_obj_t *root, uint32_t keys) {
  if (lv_obj_check_type(root, &lv_buttonmatrix_class)) {
    const char *const *map = lv_buttonmatrix_get_map(root);
    uint32_t n = 0;
    while (map[n][0])
      n++;
    if (n == keys)
      return root;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
    lv_obj_t *found = matrix(lv_obj_get_child(root, i), keys);
    if (found)
      return found;
  }
  return NULL;
}

static bool can_move(uint32_t key) {
  return !lv_buttonmatrix_has_button_ctrl(matrix(lv_screen_active(), 2), key,
                                          LV_BUTTONMATRIX_CTRL_DISABLED);
}

static void push(uint32_t keys, uint32_t key) {
  lv_obj_t *obj = matrix(lv_screen_active(), keys);
  assert(obj);
  lv_buttonmatrix_set_selected_button(obj, key);
  lv_obj_send_event(obj, LV_EVENT_VALUE_CHANGED, NULL);
  run_timers(50);
}

static void next(void) {
  assert(can_move(1));
  push(2, 1);
}

static void expect_word(unsigned index, unsigned count, const char *word) {
  char text[48];
  snprintf(text, sizeof(text), "Word %u of %u", index, count);
  assert(label(text));
  for (uint16_t number = 1; number <= 2048; number++) {
    if (strcmp(word_grid_word(number), word) != 0)
      continue;
    snprintf(text, sizeof(text), "%s (%u)", word, number);
    assert(label(text));
    return;
  }
  assert(false);
}

/* Goes through every row, which must read as `mnemonic`. */
static void check_rows(const char *mnemonic, unsigned count, unsigned from) {
  char words[256];
  snprintf(words, sizeof(words), "%s", mnemonic);
  unsigned i = 0;
  for (char *word = strtok(words, " "); word; word = strtok(NULL, " ")) {
    if (++i < from)
      continue;
    expect_word(i, count, word);
    next();
  }
  assert(i == count);
}

static void expect_editor(const char *mnemonic) {
  char *edited = mnemonic_editor_get_mnemonic();
  assert(edited && !strcmp(edited, mnemonic));
  free(edited);
}

/* The picture on the photo page */
static lv_area_t picture(void) {
  lv_obj_t *image = find(lv_screen_active(), &lv_image_class, NULL);
  assert(image);
  lv_area_t area;
  lv_obj_get_coords(image, &area);
  return area;
}

/* Column and row of a blank plate, from 0 */
static void tap_place(int column, int row) {
  lv_area_t area = picture();
  int32_t side = lv_area_get_width(&area);
  tap(area.x1 + (column + 2) * side / 14, area.y1 + (row + 2) * side / 14);
}

/* From and to in thousandths of the picture */
static void drag(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
  lv_area_t area = picture();
  int32_t side = lv_area_get_width(&area);
  for (int i = 0; i <= 10; i++) {
    touch_point =
        (lv_point_t){area.x1 + (x0 * (10 - i) + x1 * i) * side / 10000,
                     area.y1 + (y0 * (10 - i) + y1 * i) * side / 10000};
    touching = true;
    run_timers(40);
  }
  touching = false;
  run_timers(80);
}

int main(int argc, char *argv[]) {
  assert(argc == 4);
  const char *fixtures = argv[1];
  int width = atoi(argv[2]), height = atoi(argv[3]);
  drive_init(width, height);
  assert(!word_grid_word(0) && !word_grid_word(2049));
  assert(!strcmp(word_grid_word(1), "abandon"));
  assert(!strcmp(word_grid_word(977), "key"));
  assert(!strcmp(word_grid_word(2048), "zoo"));
  show_plate(fixtures, "plate_24");
  assert(app_video_init_once(NULL) == ESP_OK);

  plate_scan_page_create(lv_screen_active(), false, returned, returned);
  capture();
  wait_for("24 words");
  SHOT("review");
  click("Check rows");
  assert(!can_move(0));
  expect_word(1, 24, "letter");
  SHOT("row");
  /* A correction shows at once, and is undone by the same key. */
  push(12, 11);
  assert(!label("letter (1029)"));
  push(12, 11);
  expect_word(1, 24, "letter");
  /* Row 2 without marks holds up the next key. */
  next();
  push(12, 6);
  push(12, 11);
  assert(label("No marks") && !can_move(1));
  SHOT("empty");
  push(12, 6);
  push(12, 11);
  expect_word(2, 24, "advice");
  next();
  push(2, 0);
  expect_word(2, 24, "advice");
  next();
  /* Leaving loses neither the place nor what was checked. */
  click(LV_SYMBOL_LEFT);
  assert(label("2 of 24 rows checked") || label("Checksum wrong") == NULL);
  click("Check rows");
  check_rows(WORDS_24, 24, 3);
  click("No");
  assert(label("All rows checked"));

  /* The next order that makes words is the reverse one, whose checksum is
   * wrong. After that comes the right one again. */
  click("Order");
  assert(label("Checksum wrong: check the rows"));
  click("Order");
  assert(!label("Checksum wrong: check the rows"));
  click(LV_SYMBOL_OK);
  click("Yes");
  expect_editor(WORDS_24);
  mnemonic_editor_page_destroy();
  plate_scan_page_destroy();

  /* Held any way up; 12 words on a plate for 24; with a row to spare. */
  static const struct {
    const char *name, *words;
    unsigned count;
  } plates[] = {
      {"plate_24_turned", WORDS_24, 24}, {"plate_12_of_24", WORDS_12, 12},
      {"plate_12_side", WORDS_12, 12},   {"plate_13_lines", WORDS_12, 12},
      {"plate_12_boxed", WORDS_12, 12},  {"plate_12_boxed_side", WORDS_12, 12},
      {"plate_12_header", WORDS_12, 12}};
  for (size_t i = 0; i < sizeof(plates) / sizeof(plates[0]); i++) {
    show_plate(fixtures, plates[i].name);
    plate_scan_page_create(lv_screen_active(), false, returned, returned);
    capture();
    wait_for(plates[i].count == 24 ? "24 words" : "12 words");
    SHOT(plates[i].name);
    click("Check rows");
    SHOT("row");
    check_rows(plates[i].words, plates[i].count, 1);
    click("Yes");
    expect_editor(plates[i].words);
    mnemonic_editor_page_destroy();
    plate_scan_page_destroy();
  }

  /* Nothing marked, and no plate at all: back to the camera. */
  show_plate(fixtures, "plate_unmarked");
  plate_scan_page_create(lv_screen_active(), false, returned, returned);
  capture();
  for (int i = 0;
       i < 300 && !find(lv_layer_top(), &lv_label_class, NULL) && !label("OK");
       i++)
    run_timers(10);
  assert(!label("24 words"));
  lv_obj_clean(lv_layer_top());
  plate_scan_page_destroy();
  assert(returns == 0);

  /* A blank plate, also from the back. */
  for (int back = 0; back < 2; back++) {
    show_plate(fixtures, back ? "blank_12_back" : "blank_12");
    plate_scan_page_create(lv_screen_active(), true, returned, returned);
    wait_for("Blank Plate");
    SHOT("guide_blank");
    /* Where the template is; closing it does not start the camera. */
    click("Get template");
    assert(label("Punch Template"));
    SHOT("template");
    if (back)
      click(LV_SYMBOL_LEFT);
    else
      tap(width / 2, height - 3);
    run_timers(50);
    assert(!label("Punch Template") && label("Tap to continue"));
    capture_titled("Blank Plate");
    wait_for("12 words");
    SHOT("blank_review");
    click("Check rows");
    SHOT("blank_row");
    check_rows(WORDS_12, 12, 1);
    click("Yes");
    expect_editor(WORDS_12);
    mnemonic_editor_page_destroy();
    plate_scan_page_destroy();
  }

  /* Dots are added and removed on the photo. */
  show_plate(fixtures, "blank_12");
  plate_scan_page_create(lv_screen_active(), true, returned, returned);
  capture_titled("Blank Plate");
  wait_for("12 words");
  click("Photo");
  SHOT("photo");
  assert(label("Move grid"));
  tap_place(11, 11);
  assert(!label("12: yellow"));
  SHOT("photo_changed");
  click(LV_SYMBOL_OK);
  assert(!label("Move grid"));
  assert(label("Not 12 words alone: is there a plate 2?"));
  click("Photo");
  tap_place(11, 11);
  assert(label("12: yellow"));
  /* The grid can be moved, or left as it was. */
  click("Move grid");
  SHOT("photo_move");
  assert(label("Read"));
  click(LV_SYMBOL_LEFT);
  click("Move grid");
  click("Read");
  for (int i = 0; i < 1000 && (label("Reading...") || !label("Move grid")); i++)
    run_timers(10);
  click(LV_SYMBOL_OK);
  click("Check rows");
  check_rows(WORDS_12, 12, 1);
  click("Yes");
  expect_editor(WORDS_12);
  mnemonic_editor_page_destroy();
  plate_scan_page_destroy();

  /* Guide dots are missing: the user shows where the plate is. */
  show_plate(fixtures, "blank_12_gaps");
  plate_scan_page_create(lv_screen_active(), true, returned, returned);
  capture_titled("Blank Plate");
  wait_for("Read");
  SHOT("photo_unread");
  /* Another photo instead */
  click(LV_SYMBOL_LEFT);
  wait_for("Blank Plate");
  take_photo();
  wait_for("Read");
  drag(150, 150, 194, 238);
  drag(850, 150, 784, 190);
  drag(850, 850, 852, 783);
  drag(150, 850, 238, 844);
  SHOT("photo_placed");
  click("Read");
  wait_for("Move grid");
  SHOT("photo_gaps");
  click(LV_SYMBOL_OK);
  wait_for("12 words");
  click("Check rows");
  check_rows(WORDS_12, 12, 1);
  click("Yes");
  expect_editor(WORDS_12);
  mnemonic_editor_page_destroy();
  plate_scan_page_destroy();
  assert(returns == 0);

  /* 24 words take two, in whichever order. */
  for (int swapped = 0; swapped < 2; swapped++) {
    const char *names[] = {"blank_24_first", "blank_24_second"};
    show_plate(fixtures, names[swapped]);
    plate_scan_page_create(lv_screen_active(), true, returned, returned);
    capture_titled("Blank Plate");
    wait_for("12 words");
    assert(label("Not 12 words alone: is there a plate 2?"));
    SHOT("blank_first");
    /* Leaving the camera keeps what was read. */
    click("Plate 2");
    wait_for("Plate 2");
    click(LV_SYMBOL_LEFT);
    wait_for("12 words");
    show_plate(fixtures, names[!swapped]);
    click("Plate 2");
    wait_for("Plate 2");
    take_photo();
    wait_for("24 words");
    SHOT("blank_pair");
    assert(!!label("Plates swapped") == swapped);
    if (swapped)
      click("OK");
    /* The wrong way round, and back again */
    click("Swap");
    assert(label("Checksum wrong: check the rows"));
    click("Swap");
    assert(!label("Checksum wrong: check the rows"));
    click("Check rows");
    check_rows(WORDS_24, 24, 1);
    SHOT("blank_ask");
    click("Yes");
    expect_editor(WORDS_24);
    mnemonic_editor_page_destroy();
    plate_scan_page_destroy();
  }
  assert(returns == 0);

  /* From the menu, for a caller that picks a mnemonic. */
  show_plate(fixtures, "plate_12_side");
  load_menu_page_create_picker(lv_screen_active(), returned, "Pick", 0, "Use",
                               select_mnemonic);
  run_timers(50);
  assert(label("From Blank Plate"));
  SHOT("load_menu");
  click("From Metal Plate");
  wait_for("Metal Plate");
  SHOT("guide_metal");
  /* Going back leads to the menu again. */
  click(LV_SYMBOL_LEFT);
  click("From Metal Plate");
  capture();
  wait_for("12 words");
  click(LV_SYMBOL_OK);
  click("Yes");
  click("Use");
  assert(!strcmp(selected, WORDS_12));

  /* Tearing down mid-scan, as a session lock does, is safe at any point. */
  for (uint32_t ms = 0; ms < 200; ms += 20) {
    plate_scan_page_create(lv_screen_active(), false, returned, returned);
    if (ms)
      pass_guide("Metal Plate");
    run_timers(60);
    touch_point = (lv_point_t){width / 2, height / 2};
    touching = true;
    run_timers(40);
    touching = false;
    run_timers(ms);
    plate_scan_page_destroy();
    lv_obj_clean(lv_layer_top());
  }

  /* The backup page. */
  assert(key_load_from_mnemonic(WORDS_24, NULL, false));
  mnemonic_plate_page_create(lv_screen_active(), returned);
  mnemonic_plate_page_show();
  run_timers(50);
  assert(label("Metal Plate"));
  tap(width / 3, height / 2);
  SHOT("backup24");
  click("Columns: 2048 to 1");
  SHOT("backup24r");
  click("Columns: 1 to 2048");
  tap(width / 3, height / 2);
  returns = 0;
  click(LV_SYMBOL_LEFT);
  assert(returns == 1);
  mnemonic_plate_page_destroy();

  /* On a blank plate, 24 words take two. */
  mnemonic_blank_plate_page_create(lv_screen_active(), returned);
  run_timers(50);
  assert(label("Blank Plate"));
  SHOT("blank1");
  click("Plate 1 of 2: words 1 to 12");
  tap(width / 2, height / 2);
  SHOT("blank2");
  click("Plate 2 of 2: from word 13");
  assert(label("Plate 1 of 2: words 1 to 12"));
  mnemonic_plate_page_destroy();
  assert(key_load_from_mnemonic(WORDS_12, NULL, false));
  mnemonic_blank_plate_page_create(lv_screen_active(), returned);
  run_timers(50);
  assert(label("Blank Plate") && !label("Plate 1 of 2: words 1 to 12"));
  SHOT("blank12");
  click("Get template");
  assert(label("Punch Template"));
  mnemonic_plate_page_destroy();
  assert(!label("Punch Template"));
  mnemonic_blank_plate_page_create(lv_screen_active(), returned);
  mnemonic_plate_page_destroy();

  backup_menu_page_create(lv_screen_active(), returned);
  backup_menu_page_show();
  run_timers(50);
  assert(label("Metal Plate") && label("Blank Plate") && label("Save to SD"));
  SHOT("menu");
  backup_menu_page_destroy();

  mnemonic_plate_page_create(lv_screen_active(), returned);
  run_timers(50);
  SHOT("backup12");
  mnemonic_plate_page_destroy();
  key_unload();
  puts("plate scan: ok");
  return 0;
}
