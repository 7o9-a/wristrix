#include "app.h"

// Sending a reply: dictation, then "Sending…" until the bridge has it, then "Sent"

typedef enum { SENDING, SENT, FAILED } State;

static Window *s_window;
static TextLayer *s_label;
static State s_state;
static AppTimer *s_timer;
static DictationSession *s_dictation;
static int32_t s_dictation_chat, s_dictation_answer_to;
static bool s_dictating;

// Kept until it is sent, so a failure never costs the dictated text
static struct {
  int32_t chat, op, message;
  bool reaction;
  char text[TEXT_LEN];
} s_reply;

static void prv_submit(void) {
  if (s_reply.reaction) {
    comm_react(s_reply.chat, s_reply.op, s_reply.message, s_reply.text);
  } else {
    comm_send(s_reply.chat, s_reply.op, s_reply.message, s_reply.text);
  }
}

static void prv_set_state(State state);

static void prv_timer(void *data) {
  s_timer = NULL;
  if (s_state == SENDING) {
    prv_set_state(FAILED);
  } else if (s_state == SENT) {
    if (opened_by_message() && !message_waiting()) {
      leave();
    } else {
      window_stack_remove(s_window, true);
    }
  }
}

static void prv_set_state(State state) {
  s_state = state;
  if (!s_window) {
    return;
  }
  static const StringId texts[] = {S_SENDING, S_SENT, S_NOT_SENT};
  text_layer_set_text(s_label, str(texts[state]));
  window_set_background_color(s_window, state == FAILED ? PBL_IF_COLOR_ELSE(GColorDarkCandyAppleRed, GColorBlack) : colours()->accent);
  text_layer_set_text_color(s_label, state == FAILED ? GColorWhite : colours()->on_accent);
  if (s_timer) {
    app_timer_cancel(s_timer);
    s_timer = NULL;
  }
  if (state != FAILED) {
    s_timer = app_timer_register(state == SENDING ? 45000 : 900, prv_timer, NULL);
  }
  if (state == SENT) {
    vibes_short_pulse();
  } else if (state == FAILED) {
    vibes_double_pulse();
  }
}

static void prv_select(ClickRecognizerRef ref, void *context) {
  if (s_state == FAILED) {
    // Same operation number: if it did arrive after all, it is not sent twice
    prv_set_state(SENDING);
    prv_submit();
  }
}

static void prv_clicks(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
}

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  const GRect b = layer_get_bounds(root);
  const int16_t h = BIG ? 72 : 60;
  s_label = text_layer_create(GRect(6, (b.size.h - h) / 2 - 4, b.size.w - 12, h + 8));
  text_layer_set_background_color(s_label, GColorClear);
  text_layer_set_font(s_label, fonts_get_system_font(BIG ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD));
  text_layer_set_text_alignment(s_label, GTextAlignmentCenter);
  layer_add_child(root, text_layer_get_layer(s_label));
  window_set_click_config_provider(window, prv_clicks);
}

static void prv_unload(Window *window) {
  if (s_timer) {
    app_timer_cancel(s_timer);
    s_timer = NULL;
  }
  text_layer_destroy(s_label);
  window_destroy(window);
  s_window = NULL;
}

static void prv_start(int32_t chat, int32_t message, bool reaction, const char *text) {
  s_reply.chat = chat;
  s_reply.message = message;
  s_reply.reaction = reaction;
  utf8_copy(s_reply.text, text, sizeof(s_reply.text));
  // Unique enough: the bridge remembers operations for a day
  s_reply.op = (int32_t)((uint32_t)time(NULL) * 1000u + (uint32_t)rand() % 1000u) & 0x7fffffff;
  if (!s_window) {
    s_window = window_create();
    window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .unload = prv_unload});
    window_stack_push(s_window, true);
  }
  prv_set_state(SENDING);
  prv_submit();
}

void reply_text(int32_t chat, int32_t answer_to, const char *text) {
  prv_start(chat, answer_to, false, text);
}

void reply_react(int32_t chat, int32_t message, const char *emoji) {
  prv_start(chat, message, true, emoji);
}

static void prv_dictated(DictationSession *session, DictationSessionStatus status, char *text, void *context) {
  if (!s_dictating) {
    return;  // every session hears about every dictation, this one was for the other
  }
  s_dictating = false;
  if (status == DictationSessionStatusSuccess && text && text[0]) {
    prv_start(s_dictation_chat, s_dictation_answer_to, false, text);
  }
}

void reply_dictate(int32_t chat, int32_t answer_to) {
  if (!s_dictation) {
    s_dictation = dictation_session_create(TEXT_LEN, prv_dictated, NULL);
  }
  if (s_dictation) {
    s_dictation_chat = chat;
    s_dictation_answer_to = answer_to;
    s_dictating = dictation_session_start(s_dictation) == DictationSessionStatusSuccess;
  }
}

void reply_done(int32_t op, bool ok) {
  if (op == s_reply.op && s_window && s_state != SENT) {
    prv_set_state(ok ? SENT : FAILED);
  }
}

// The phone did not take it
void reply_unreachable(void) {
  if (s_window && s_state == SENDING) {
    prv_set_state(FAILED);
  }
}

bool reply_dictating(void) {
  return s_dictating;
}

void reply_deinit(void) {
  if (s_dictation) {
    dictation_session_destroy(s_dictation);
  }
}
