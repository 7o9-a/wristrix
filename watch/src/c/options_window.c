#include "app.h"

// Two lists: the quick replies, and what can be done with one message

static Window *s_window, *s_actions;
static MenuLayer *s_menu, *s_actions_menu;
static Options s_options;  // a copy: new ones may arrive while this is open
static void (*s_picked)(const char *text);

static void prv_appear(Window *window) {
  touch_watch(true);
}

static void prv_disappear(Window *window) {
  touch_watch(false);
}

static uint16_t prv_rows(MenuLayer *menu, uint16_t section, void *context) {
  return s_options.count;
}

static int16_t prv_height(MenuLayer *menu, MenuIndex *index, void *context) {
  return look_row_height(false, menu_layer_is_index_selected(menu, index)) + 4;
}

static void prv_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  look_draw_row(ctx, cell, s_options.items[index->row], NULL, GColorClear);
}

static void prv_select(MenuLayer *menu, MenuIndex *index, void *context) {
  char text[OPTION_LEN];
  activity();
  if (touch_is_single()) {
    return;
  }
  utf8_copy(text, s_options.items[index->row], sizeof(text));
  window_stack_remove(s_window, false);
  s_picked(text);
}

static void prv_moved(MenuLayer *menu, MenuIndex to, MenuIndex from, void *context) {
  activity();
}

static void prv_load(Window *window) {
  s_menu = menu_layer_create(layer_get_bounds(window_get_root_layer(window)));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_rows, .get_cell_height = prv_height, .draw_row = prv_row, .select_click = prv_select, .selection_changed = prv_moved});
  look_setup_menu(s_menu, window);
}

static void prv_unload(Window *window) {
  menu_layer_destroy(s_menu);
  window_destroy(window);
  s_window = NULL;
}

void options_window_push(const Options *options, void (*picked)(const char *text)) {
  if (s_window) {
    return;
  }
  s_options = *options;
  s_picked = picked;
  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .appear = prv_appear, .disappear = prv_disappear, .unload = prv_unload});
  window_stack_push(s_window, true);
}

// --- one message ---

enum { ROW_PHOTO, ROW_SPEAK, ROW_TYPE, ROW_QUICK, ROW_REACTIONS };  // a photo and typing only where they can be

static int32_t s_chat, s_message;
static bool s_newest;
static uint8_t s_pic_w, s_pic_h;
static Options s_reactions;

static int prv_action(int row) {
  row += s_pic_h ? 0 : 1;
  return row >= ROW_TYPE && !reply_can_type() ? row + 1 : row;
}

static uint16_t prv_action_rows(MenuLayer *menu, uint16_t section, void *context) {
  return ROW_REACTIONS + s_reactions.count - (s_pic_h ? 0 : 1) - (reply_can_type() ? 0 : 1);
}

static void prv_action_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  const int row = prv_action(index->row);
  const char *text = row == ROW_PHOTO ? str(S_VIEW) : row == ROW_SPEAK ? str(s_newest ? S_SPEAK : S_ANSWER) : row == ROW_TYPE ? str(S_TYPE) : row == ROW_QUICK ? str(S_QUICK)
                                                                                                     : s_reactions.items[row - ROW_REACTIONS];
  look_draw_row(ctx, cell, text, NULL, GColorClear);
}

static int32_t prv_answer_to(void) {
  return s_newest ? 0 : s_message;
}

static void prv_quick_picked(const char *text) {
  reply_text(s_chat, prv_answer_to(), text);
}

static void prv_action_select(MenuLayer *menu, MenuIndex *index, void *context) {
  activity();
  if (touch_is_single()) {
    return;
  }
  const int row = prv_action(index->row);
  if (row == ROW_QUICK && !g_model.quick.count) {
    return;
  }
  char emoji[OPTION_LEN];
  if (row >= ROW_REACTIONS) {
    utf8_copy(emoji, s_reactions.items[row - ROW_REACTIONS], sizeof(emoji));
  }
  window_stack_remove(s_actions, false);
  if (row == ROW_PHOTO) {
    photo_window_push(s_chat, s_message, s_pic_w, s_pic_h);
  } else if (row == ROW_SPEAK) {
    reply_dictate(s_chat, prv_answer_to());
  } else if (row == ROW_TYPE) {
    reply_type(s_chat, prv_answer_to());
  } else if (row == ROW_QUICK) {
    options_window_push(&g_model.quick, prv_quick_picked);
  } else {
    reply_react(s_chat, s_message, emoji);
  }
}

static void prv_actions_load(Window *window) {
  s_actions_menu = menu_layer_create(layer_get_bounds(window_get_root_layer(window)));
  menu_layer_set_callbacks(s_actions_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_action_rows, .get_cell_height = prv_height, .draw_row = prv_action_row, .select_click = prv_action_select,
    .selection_changed = prv_moved});
  look_setup_menu(s_actions_menu, window);
  // Starts on speaking. A photo is above that, the reactions below.
  menu_layer_set_selected_index(s_actions_menu, MenuIndex(0, s_pic_h ? 1 : 0), PBL_IF_ROUND_ELSE(MenuRowAlignCenter, MenuRowAlignNone), false);
}

static void prv_actions_unload(Window *window) {
  menu_layer_destroy(s_actions_menu);
  window_destroy(window);
  s_actions = NULL;
}

void actions_window_push(int32_t chat, const Message *message, bool newest) {
  if (s_actions) {
    return;
  }
  s_chat = chat;
  s_message = message->id;
  s_pic_w = message->pic_w;
  s_pic_h = message->pic_h;
  s_newest = newest;
  s_reactions = g_model.reactions;
  s_actions = window_create();
  window_set_window_handlers(s_actions, (WindowHandlers){.load = prv_actions_load, .appear = prv_appear, .disappear = prv_disappear, .unload = prv_actions_unload});
  window_stack_push(s_actions, true);
}
