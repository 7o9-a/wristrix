#include "app.h"

// The most recent chats

static Window *s_window;
static MenuLayer *s_menu;

#define TITLE_FONT (BIG ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD)
#define SUB_FONT (BIG ? FONT_KEY_GOTHIC_18 : FONT_KEY_GOTHIC_14)
#define TITLE_H (BIG ? 28 : 22)
#define SUB_H (BIG ? 22 : 17)

static uint16_t prv_rows(MenuLayer *menu, uint16_t section, void *context) {
  return g_model.count ? g_model.count : 1;
}

static int16_t prv_height(MenuLayer *menu, MenuIndex *index, void *context) {
#if defined(PBL_ROUND)
  if (!menu_layer_is_index_selected(menu, index)) {
    return TITLE_H + 14;
  }
  return TITLE_H + SUB_H + 24;
#else
  return TITLE_H + SUB_H + 4;
#endif
}

static void prv_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  const GRect b = layer_get_bounds(cell);
  const bool selected = menu_cell_layer_is_highlighted(cell);
  if (!g_model.count) {
    const char *text = str(g_model.status == STATUS_OFFLINE ? S_OFFLINE : g_model.status == STATUS_OK ? S_NO_CHATS : S_LOADING);
    graphics_draw_text(ctx, text, fonts_get_system_font(SUB_FONT), GRect(8, 8, b.size.w - 16, b.size.h - 8),
                       GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    return;
  }
  const Chat *c = &g_model.chats[index->row];
  const bool unread = c->flags & FLAG_UNREAD;
  const int dot = BIG ? 5 : 4;
#if defined(PBL_ROUND)
  const int16_t inset = selected ? 24 : 44;
  const GTextAlignment align = GTextAlignmentCenter;
  const int16_t y = (b.size.h - TITLE_H - (selected ? SUB_H : 0)) / 2 - 4;
#else
  const int16_t inset = 5;
  const GTextAlignment align = GTextAlignmentLeft;
  const int16_t y = -2;
#endif
  const GRect title = GRect(inset + PBL_IF_ROUND_ELSE(0, unread ? 2 * dot + 4 : 0), y,
                            b.size.w - 2 * inset - PBL_IF_ROUND_ELSE(0, unread ? 2 * dot + 4 : 0), TITLE_H);
  GFont font = fonts_get_system_font(TITLE_FONT);
  graphics_draw_text(ctx, c->name, font, title, GTextOverflowModeTrailingEllipsis, align, NULL);
  if (unread) {
    int16_t x = inset + dot;
#if defined(PBL_ROUND)
    const GSize size = graphics_text_layout_get_content_size(c->name, font, title, GTextOverflowModeTrailingEllipsis, align);
    x = b.size.w / 2 - size.w / 2 - 2 * dot - 2;
#endif
    graphics_context_set_fill_color(ctx, selected ? GColorWhite : PBL_IF_COLOR_ELSE(GColorRed, GColorBlack));
    graphics_fill_circle(ctx, GPoint(x, y + TITLE_H / 2 + 3), dot);
  }
  if (PBL_IF_ROUND_ELSE(selected, true)) {
    graphics_draw_text(ctx, c->preview, fonts_get_system_font(SUB_FONT), GRect(inset, y + TITLE_H - 2, b.size.w - 2 * inset, SUB_H),
                       GTextOverflowModeTrailingEllipsis, align, NULL);
  }
}

static void prv_moved(MenuLayer *menu, MenuIndex to, MenuIndex from, void *context) {
  if (to.row != from.row) {
    stay();
  }
}

static void prv_select(MenuLayer *menu, MenuIndex *index, void *context) {
  stay();
  if (index->row < g_model.count) {
    Chat *c = &g_model.chats[index->row];
    chat_window_open(c->id, c->name);
    comm_command(CMD_CHAT, c->id);
    if (c->flags & FLAG_UNREAD) {
      c->flags &= ~FLAG_UNREAD;
      comm_command(CMD_READ, c->id);
    }
  } else if (g_model.status == STATUS_OFFLINE) {
    g_model.status = STATUS_LOADING;
    list_window_reload();
    comm_command(CMD_HELLO, 0);
  }
}

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_menu = menu_layer_create(layer_get_bounds(root));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_rows, .get_cell_height = prv_height, .draw_row = prv_row, .select_click = prv_select,
    .selection_changed = prv_moved});
  menu_layer_set_highlight_colors(s_menu, ACCENT, GColorWhite);
  menu_layer_set_click_config_onto_window(s_menu, window);
  layer_add_child(root, menu_layer_get_layer(s_menu));
}

static void prv_unload(Window *window) {
  menu_layer_destroy(s_menu);
  window_destroy(window);
  s_window = NULL;
}

void list_window_push(void) {
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .unload = prv_unload});
  window_stack_push(s_window, false);
}

void list_window_reload(void) {
  if (s_window && window_is_loaded(s_window)) {
    menu_layer_reload_data(s_menu);
  }
}
