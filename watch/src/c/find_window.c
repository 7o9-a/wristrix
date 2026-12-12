#include "app.h"

// A message to somebody: say the name, pick the person, speak the message. The name is only ever used
// to search; who gets the message is picked by hand.

typedef enum { SEARCHING, FOUND, NOBODY, UNREACHABLE } State;

static Window *s_window;
static MenuLayer *s_menu;
static State s_state;
static Found s_found[MAX_FOUND];
static int s_count;
static DictationSession *s_dictation;
static bool s_dictating;
static AppTimer *s_timer;

static void prv_cancel_timer(void) {
  if (s_timer) {
    app_timer_cancel(s_timer);
    s_timer = NULL;
  }
}

static uint16_t prv_rows(MenuLayer *menu, uint16_t section, void *context) {
  return s_state == FOUND ? s_count : 1;
}

static int16_t prv_header_height(MenuLayer *menu, uint16_t section, void *context) {
  return s_state == FOUND ? look_header_height() : 0;
}

static void prv_header(GContext *ctx, const Layer *cell, uint16_t section, void *context) {
  look_draw_header(ctx, cell, str(S_CHOOSE));
}

static int16_t prv_height(MenuLayer *menu, MenuIndex *index, void *context) {
  return s_state == FOUND ? look_row_height(true, menu_layer_is_index_selected(menu, index)) : layer_get_bounds(menu_layer_get_layer(menu)).size.h;
}

static void prv_row(GContext *ctx, const Layer *cell, MenuIndex *index, void *context) {
  if (s_state == FOUND) {
    look_draw_row(ctx, cell, s_found[index->row].name, s_found[index->row].detail, GColorClear);
    return;
  }
  const GRect b = layer_get_bounds(cell);
  const int16_t h = 2 * look()->title_h + 8, inset = PBL_IF_ROUND_ELSE(22, 8);
  graphics_draw_text(ctx, str(s_state == SEARCHING ? S_SEARCHING : s_state == NOBODY ? S_NOBODY : S_NO_PHONE), fonts_get_system_font(look()->title),
                     GRect(inset, (b.size.h - h) / 2, b.size.w - 2 * inset, h), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
}

static void prv_select(MenuLayer *menu, MenuIndex *index, void *context) {
  if (s_state == FOUND) {
    const Found picked = s_found[index->row];
    window_stack_remove(s_window, false);
    chat_window_open(picked.id, picked.name);
    comm_command(CMD_CHAT, picked.id);
    reply_dictate(picked.id, 0);
  } else if (s_state != SEARCHING) {
    find_start();
  }
}

static void prv_load(Window *window) {
  s_menu = menu_layer_create(layer_get_bounds(window_get_root_layer(window)));
  menu_layer_set_callbacks(s_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_rows, .get_cell_height = prv_height, .draw_row = prv_row, .select_click = prv_select,
    .get_header_height = prv_header_height, .draw_header = prv_header});
  look_setup_menu(s_menu, window);
}

static void prv_unload(Window *window) {
  prv_cancel_timer();
  menu_layer_destroy(s_menu);
  window_destroy(window);
  s_window = NULL;
}

static void prv_set_state(State state) {
  s_state = state;
  prv_cancel_timer();
  if (s_window) {
    menu_layer_reload_data(s_menu);
    menu_layer_set_selected_index(s_menu, MenuIndex(0, 0), PBL_IF_ROUND_ELSE(MenuRowAlignCenter, MenuRowAlignTop), false);
  }
}

static void prv_timeout(void *data) {
  s_timer = NULL;
  prv_set_state(UNREACHABLE);
}

static void prv_dictated(DictationSession *session, DictationSessionStatus status, char *text, void *context) {
  if (!s_dictating) {
    return;  // every session hears about every dictation, this one was for the other
  }
  s_dictating = false;
  if (status != DictationSessionStatusSuccess || !text || !text[0]) {
    return;
  }
  if (!s_window) {
    s_window = window_create();
    window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .unload = prv_unload});
    window_stack_push(s_window, true);
  }
  prv_set_state(SEARCHING);
  s_timer = app_timer_register(20000, prv_timeout, NULL);
  comm_find(text);
}

void find_start(void) {
  if (!s_dictation) {
    s_dictation = dictation_session_create(128, prv_dictated, NULL);
    if (s_dictation) {
      dictation_session_enable_confirmation(s_dictation, false);  // the list of people is the confirmation
    }
  }
  if (s_dictation) {
    s_dictating = dictation_session_start(s_dictation) == DictationSessionStatusSuccess;
  }
}

void find_results(const Found *found, int count, bool failed) {
  if (!s_window || s_state != SEARCHING) {
    return;
  }
  memcpy(s_found, found, count * sizeof(Found));
  s_count = count;
  prv_set_state(failed ? UNREACHABLE : count ? FOUND : NOBODY);
}

void find_unreachable(void) {
  if (s_window && s_state == SEARCHING) {
    prv_set_state(UNREACHABLE);
  }
}

bool find_busy(void) {
  return s_dictating || s_window;
}

void find_deinit(void) {
  if (s_dictation) {
    dictation_session_destroy(s_dictation);
  }
}
