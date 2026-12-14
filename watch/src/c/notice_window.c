#include "app.h"

// A full screen with one thing to say: the code for linking, "Sent", or what is wrong

static Window *s_window;
static Layer *s_layer;
static char s_title[64], s_text[160];
static bool s_big;

static void prv_draw(Layer *layer, GContext *ctx) {
  const GRect b = layer_get_bounds(layer);
  const int16_t inset = PBL_IF_ROUND_ELSE(28, 8), w = b.size.w - 2 * inset;
  GFont title = fonts_get_system_font(s_big ? (BIG ? FONT_KEY_BITHAM_42_BOLD : FONT_KEY_BITHAM_30_BLACK) : BIG ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD);
  GFont text = fonts_get_system_font(BIG ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD);
  const GRect room = GRect(0, 0, w, b.size.h);
  const int16_t th = s_title[0] ? graphics_text_layout_get_content_size(s_title, title, room, GTextOverflowModeWordWrap, GTextAlignmentCenter).h : 0;
  const int16_t xh = s_text[0] ? graphics_text_layout_get_content_size(s_text, text, room, GTextOverflowModeWordWrap, GTextAlignmentCenter).h : 0;
  int16_t y = (b.size.h - th - xh - 8) / 2 - 4;
  graphics_context_set_text_color(ctx, colours()->on_accent);
  // The code goes below its explanation, anything else above
  if (s_big) {
    graphics_draw_text(ctx, s_text, text, GRect(inset, y, w, xh + 8), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    graphics_draw_text(ctx, s_title, title, GRect(0, y + xh + 4, b.size.w, th + 8), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  } else {
    graphics_draw_text(ctx, s_title, title, GRect(inset, y, w, th + 8), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    graphics_draw_text(ctx, s_text, text, GRect(inset, y + th + 4, w, xh + 8), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
  }
}

static void prv_back(ClickRecognizerRef ref, void *context) {
  leave();
}

static void prv_select(ClickRecognizerRef ref, void *context) {
  comm_command(CMD_HELLO, 0);
}

static void prv_clicks(void *context) {
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
}

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_layer = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_layer, prv_draw);
  layer_add_child(root, s_layer);
}

static void prv_unload(Window *window) {
  layer_destroy(s_layer);
  window_destroy(window);
  s_window = NULL;
}

void notice_show(const char *title, const char *text, bool big_title) {
  utf8_copy(s_title, title, sizeof(s_title));
  utf8_copy(s_text, text, sizeof(s_text));
  s_big = big_title;
  if (s_window) {
    layer_mark_dirty(s_layer);
    return;
  }
  s_window = window_create();
  window_set_background_color(s_window, colours()->accent);
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_set_click_config_provider(s_window, prv_clicks);
  window_stack_push(s_window, true);
}

void notice_look(void) {
  if (s_window) {
    window_set_background_color(s_window, colours()->accent);
  }
}

void notice_hide(void) {
  if (s_window) {
    window_stack_remove(s_window, false);
  }
}

bool notice_on_top(void) {
  return s_window && window_stack_get_top_window() == s_window;
}
