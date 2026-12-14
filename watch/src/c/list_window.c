#include "app.h"

// The chats: first "New message", then favourites, then the most recent ones

enum { SECTION_NEW, SECTION_FAVOURITES, SECTION_RECENT, SECTION_COUNT };

static Window *s_window;
static MenuLayer *s_menu;
static bool s_arranging;   // the list moves by itself, not because of the wearer
static MenuIndex s_first;  // where the list starts; as long as nobody moves, it stays there

static int prv_favourites(void) {
  int n = 0;
  while (n < g_model.count && (g_model.chats[n].flags & FLAG_FAVOURITE)) {
    n++;
  }
  return n;
}

static uint16_t prv_sections(MenuLayer *menu, void *context) {
  return SECTION_COUNT;
}

static uint16_t prv_rows(MenuLayer *menu, uint16_t section, void *context) {
  switch (section) {
    case SECTION_NEW: return 1;
    case SECTION_FAVOURITES: return prv_favourites();
    default: return g_model.count ? g_model.count - prv_favourites() : 1;
  }
}

static Chat *prv_chat(const MenuIndex *index) {
  const int i = index->row + (index->section == SECTION_RECENT ? prv_favourites() : 0);
  return index->section != SECTION_NEW && i < g_model.count ? &g_model.chats[i] : NULL;
}

static int16_t prv_header_height(MenuLayer *menu, uint16_t section, void *context) {
  return section != SECTION_NEW && prv_favourites() && prv_rows(menu, section, context) ? look_header_height() : 0;
}

static void prv_header(GContext *ctx, const Layer *cell, uint16_t section, void *context) {
  look_draw_header(ctx, cell, str(section == SECTION_FAVOURITES ? S_FAVOURITES : S_RECENT));
}

static int16_t prv_height(MenuLayer *menu, MenuIndex *index, void *context) {
  return look_row_height(index->section != SECTION_NEW || PBL_IF_ROUND_ELSE(true, false), menu_layer_is_index_selected(menu, index));
}

static void prv_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  if (index->section == SECTION_NEW) {
    look_draw_row(ctx, cell, str(S_NEW), PBL_IF_ROUND_ELSE(str(S_WHO), NULL), GColorClear);
    return;
  }
  const Chat *c = prv_chat(index);
  if (!c) {
    look_draw_row(ctx, cell, str(g_model.status == STATUS_OFFLINE ? S_OFFLINE : g_model.status == STATUS_OK ? S_NO_CHATS : S_LOADING), NULL,
                  GColorClear);
    return;
  }
  const GColor dot = menu_cell_layer_is_highlighted(cell) ? colours()->on_accent : PBL_IF_COLOR_ELSE(GColorRed, GColorBlack);
  look_draw_row(ctx, cell, c->name, c->preview, c->flags & FLAG_UNREAD ? dot : GColorClear);
}

static void prv_moved(MenuLayer *menu, MenuIndex to, MenuIndex from, void *context) {
  if (!s_arranging && menu_index_compare(&to, &from) != 0) {
    stay();
  }
}

static void prv_select(MenuLayer *menu, MenuIndex *index, void *context) {
  stay();
  if (index->section == SECTION_NEW) {
    find_start();
    return;
  }
  Chat *c = prv_chat(index);
  if (c) {
    chat_window_open(c->id, c->name);
    comm_command(CMD_CHAT, c->id);
  } else if (g_model.status == STATUS_OFFLINE) {
    g_model.status = STATUS_LOADING;
    list_window_reload();
    comm_command(CMD_HELLO, 0);
  }
}

// Starts on the first chat: opening one is more common than writing to somebody new
static void prv_select_first(void) {
  s_arranging = true;
  s_first = MenuIndex(prv_favourites() ? SECTION_FAVOURITES : SECTION_RECENT, 0);
  menu_layer_set_selected_index(s_menu, s_first,
                                PBL_IF_ROUND_ELSE(MenuRowAlignCenter, MenuRowAlignNone), false);
  s_arranging = false;
}

static void prv_load(Window *window) {
  s_menu = menu_layer_create(layer_get_bounds(window_get_root_layer(window)));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_sections = prv_sections, .get_num_rows = prv_rows, .get_cell_height = prv_height, .draw_row = prv_row,
    .get_header_height = prv_header_height, .draw_header = prv_header, .select_click = prv_select, .selection_changed = prv_moved});
  look_setup_menu(s_menu, window);
  prv_select_first();
}

static void prv_appear(Window *window) {
  on_chat_visible();  // a message may have come in during a search
}

static void prv_unload(Window *window) {
  menu_layer_destroy(s_menu);
  window_destroy(window);
  s_window = NULL;
}

void list_window_push(void) {
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .appear = prv_appear, .unload = prv_unload});
  window_stack_push(s_window, false);
}

void list_window_look(void) {
  if (s_window && window_is_loaded(s_window)) {
    look_colour_menu(s_menu, s_window);
    list_window_reload();
  }
}

void list_window_reload(void) {
  if (s_window && window_is_loaded(s_window)) {
    MenuIndex at = menu_layer_get_selected_index(s_menu);
    s_arranging = true;
    menu_layer_reload_data(s_menu);
    s_arranging = false;
    if (menu_index_compare(&at, &s_first) == 0) {
      prv_select_first();
    } else if (at.section != SECTION_NEW && at.row >= prv_rows(s_menu, at.section, NULL)) {
      prv_select_first();
    }
  }
}
