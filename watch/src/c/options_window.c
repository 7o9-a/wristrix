#include "app.h"

// Pick a quick reply or a reaction

static Window *s_window;
static MenuLayer *s_menu;
static Options s_options;  // a copy: new ones may arrive while this is open
static bool s_emoji;
static void (*s_picked)(const char *text);

#define ROW_FONT (s_emoji || BIG ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD)
#define ROW_H (s_emoji || BIG ? 44 : 34)
#define LINE_H (s_emoji || BIG ? 34 : 28)

static uint16_t prv_rows(MenuLayer *menu, uint16_t section, void *context) {
  return s_options.count;
}

static int16_t prv_height(MenuLayer *menu, MenuIndex *index, void *context) {
  return ROW_H;
}

static void prv_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  const GRect b = layer_get_bounds(cell);
  const int16_t inset = PBL_IF_ROUND_ELSE(30, 8);
  graphics_draw_text(ctx, s_options.items[index->row], fonts_get_system_font(ROW_FONT),
                     GRect(inset, (b.size.h - LINE_H) / 2 - 3, b.size.w - 2 * inset, LINE_H), GTextOverflowModeTrailingEllipsis,
                     PBL_IF_ROUND_ELSE(GTextAlignmentCenter, s_emoji ? GTextAlignmentCenter : GTextAlignmentLeft), NULL);
}

static void prv_select(MenuLayer *menu, MenuIndex *index, void *context) {
  char text[OPTION_LEN];
  utf8_copy(text, s_options.items[index->row], sizeof(text));
  window_stack_remove(s_window, false);
  s_picked(text);
}

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_menu = menu_layer_create(layer_get_bounds(root));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_rows, .get_cell_height = prv_height, .draw_row = prv_row, .select_click = prv_select});
  menu_layer_set_highlight_colors(s_menu, ACCENT, GColorWhite);
  menu_layer_set_click_config_onto_window(s_menu, window);
  layer_add_child(root, menu_layer_get_layer(s_menu));
}

static void prv_unload(Window *window) {
  menu_layer_destroy(s_menu);
  window_destroy(window);
  s_window = NULL;
}

void options_window_push(const Options *options, bool emoji, void (*picked)(const char *text)) {
  if (s_window) {
    return;
  }
  s_options = *options;
  s_emoji = emoji;
  s_picked = picked;
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_stack_push(s_window, true);
}
