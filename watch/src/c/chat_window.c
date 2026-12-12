#include "app.h"

// One conversation, opened on its newest message. The column on the right says what the buttons do:
// Select speaks a reply, Up has quick replies, Down has reactions. While there is more text to read
// in a direction, that button scrolls instead.

#define PAD 5
#if PBL_DISPLAY_WIDTH >= 200
#define TEXT_FONT FONT_KEY_GOTHIC_28
#define SMALL_FONT FONT_KEY_GOTHIC_18_BOLD
#define HEAD_FONT FONT_KEY_GOTHIC_24_BOLD
#define SMALL_H 22
#define HEAD_H PBL_IF_ROUND_ELSE(52, 34)
#define BAR_W PBL_IF_ROUND_ELSE(44, 34)
#else
#define TEXT_FONT FONT_KEY_GOTHIC_24
#define SMALL_FONT FONT_KEY_GOTHIC_14_BOLD
#define HEAD_FONT FONT_KEY_GOTHIC_18_BOLD
#define SMALL_H 17
#define HEAD_H 25
#define BAR_W 26
#endif
#define LEFT PBL_IF_ROUND_ELSE(30, PAD)
#define FOOT PBL_IF_ROUND_ELSE(44, 0)
#define GAP 8

static Window *s_window;
static Layer *s_frame;         // header and button column
static ScrollLayer *s_scroll;
static Layer *s_content;
static Conversation s_chat;
static char s_note[64];        // shown instead of messages
static int16_t s_tops[MAX_MESSAGES + 1];
static int16_t s_anchor;       // where the newest message is in view
static int16_t s_target;       // where the view is or is scrolling to
static int16_t s_max;
static time_t s_shown_s;
static uint16_t s_shown_ms;

static const Message *prv_react_to(void) {
  for (int i = s_chat.count - 1; i >= 0; i--) {
    if (!(s_chat.messages[i].flags & FLAG_OWN)) {
      return &s_chat.messages[i];
    }
  }
  return NULL;
}

static bool prv_up_scrolls(void) {
  return s_target != s_anchor && s_target > 0;
}

static bool prv_down_scrolls(void) {
  return s_target < s_max;
}

// --- drawing ---

static void prv_icon_mic(GContext *ctx, GPoint c, int u) {
  graphics_fill_rect(ctx, GRect(c.x - u / 2, c.y - u - 2, u + 1, u + u / 2), u / 2, GCornersAll);
  graphics_draw_arc(ctx, GRect(c.x - u, c.y - u, 2 * u + 1, 2 * u - 1), GOvalScaleModeFitCircle, DEG_TO_TRIGANGLE(95),
                    DEG_TO_TRIGANGLE(265));
  graphics_draw_line(ctx, GPoint(c.x, c.y + u), GPoint(c.x, c.y + u + 3));
  graphics_draw_line(ctx, GPoint(c.x - u / 2, c.y + u + 4), GPoint(c.x + u / 2, c.y + u + 4));
}

static void prv_icon_lines(GContext *ctx, GPoint c, int u) {
  for (int i = -1; i <= 1; i++) {
    graphics_draw_line(ctx, GPoint(c.x - u, c.y + i * u * 2 / 3), GPoint(c.x + (i == 1 ? 0 : u), c.y + i * u * 2 / 3));
  }
}

static void prv_icon_smile(GContext *ctx, GPoint c, int u) {
  graphics_draw_circle(ctx, c, u + 1);
  graphics_fill_circle(ctx, GPoint(c.x - u / 3 - 1, c.y - u / 3), 1);
  graphics_fill_circle(ctx, GPoint(c.x + u / 3 + 1, c.y - u / 3), 1);
  const int r = u * 5 / 8;
  graphics_draw_arc(ctx, GRect(c.x - r, c.y - r, 2 * r + 1, 2 * r + 1), GOvalScaleModeFitCircle, DEG_TO_TRIGANGLE(110),
                    DEG_TO_TRIGANGLE(250));
}

static void prv_icon_arrow(GContext *ctx, GPoint c, int u, int direction) {
  graphics_draw_line(ctx, GPoint(c.x - u, c.y - direction * u / 2), GPoint(c.x, c.y + direction * u / 2));
  graphics_draw_line(ctx, GPoint(c.x + u, c.y - direction * u / 2), GPoint(c.x, c.y + direction * u / 2));
}

static void prv_draw_frame(Layer *layer, GContext *ctx) {
  const GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, ACCENT);
#if defined(PBL_ROUND)
  // Cover what scrolls out of the text area, then the button column as part of a large circle
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, GRect(0, 0, b.size.w, HEAD_H), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(0, b.size.h - FOOT, b.size.w, FOOT), 0, GCornerNone);
  graphics_context_set_fill_color(ctx, ACCENT);
  graphics_fill_circle(ctx, GPoint(b.size.w - BAR_W + b.size.w / 2, b.size.h / 2), b.size.w / 2);
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(GColorDarkGreen, GColorBlack));
  graphics_draw_text(ctx, s_chat.name, fonts_get_system_font(HEAD_FONT), GRect(62, 16, b.size.w - 124, 30),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  const int dy = 42;
#else
  graphics_fill_rect(ctx, GRect(0, 0, b.size.w, HEAD_H), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(b.size.w - BAR_W, 0, BAR_W, b.size.h), 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, s_chat.name, fonts_get_system_font(HEAD_FONT), GRect(PAD, BIG ? 0 : -1, b.size.w - BAR_W - PAD, HEAD_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  const int dy = b.size.h * 3 / 10;
#endif
  if (!s_chat.count) {
    return;
  }
  const int u = BIG ? 8 : 6;
  const GPoint c = GPoint(b.size.w - BAR_W / 2 + PBL_IF_ROUND_ELSE(1, 0), b.size.h / 2);
  graphics_context_set_stroke_color(ctx, GColorWhite);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_context_set_stroke_width(ctx, BIG ? 3 : 2);
  const GPoint up = GPoint(c.x + PBL_IF_ROUND_ELSE(2, 0), c.y - dy), down = GPoint(up.x, c.y + dy);
  if (prv_up_scrolls()) {
    prv_icon_arrow(ctx, up, u, -1);
  } else {
    prv_icon_lines(ctx, up, u);
  }
  prv_icon_mic(ctx, c, u);
  if (prv_down_scrolls()) {
    prv_icon_arrow(ctx, down, u, 1);
  } else if (prv_react_to()) {
    graphics_context_set_stroke_width(ctx, BIG ? 2 : 1);
    prv_icon_smile(ctx, down, u);
  }
}

static int16_t prv_text_width(void) {
  return PBL_DISPLAY_WIDTH - LEFT - BAR_W - PAD - PBL_IF_ROUND_ELSE(6, 0);
}

static int16_t prv_text_height(const char *text) {
  return graphics_text_layout_get_content_size(text, fonts_get_system_font(TEXT_FONT), GRect(0, 0, prv_text_width(), 2000),
                                               GTextOverflowModeWordWrap, GTextAlignmentLeft).h;
}

static void prv_draw_content(Layer *layer, GContext *ctx) {
  const int16_t w = prv_text_width();
  const int16_t view = layer_get_bounds(scroll_layer_get_layer(s_scroll)).size.h;
  const int16_t top = -scroll_layer_get_content_offset(s_scroll).y;
  graphics_context_set_text_color(ctx, GColorBlack);
  if (!s_chat.count) {
    graphics_draw_text(ctx, s_note, fonts_get_system_font(TEXT_FONT), GRect(LEFT, 4, w, view), GTextOverflowModeWordWrap,
                       GTextAlignmentLeft, NULL);
    return;
  }
  for (int i = 0; i < s_chat.count; i++) {
    if (s_tops[i + 1] < top || s_tops[i] > top + view) {
      continue;
    }
    const Message *m = &s_chat.messages[i];
    char line[SENDER_LEN + 16], when[12];
    format_time(when, sizeof(when), m->at);
    if (m->flags & FLAG_OWN) {
      snprintf(line, sizeof(line), "%s  %s", str(S_YOU), when);
    } else if (s_chat.flags & FLAG_DM) {
      snprintf(line, sizeof(line), "%s", when);
    } else {
      // No room for both on the small screen
      snprintf(line, sizeof(line), "%s  %s", m->sender, BIG ? when : "");
    }
    graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(m->flags & FLAG_OWN ? GColorDarkGray : GColorDarkGreen, GColorBlack));
    graphics_draw_text(ctx, line, fonts_get_system_font(SMALL_FONT), GRect(LEFT, s_tops[i], w, SMALL_H),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
    graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(m->flags & FLAG_OWN ? GColorDarkGray : GColorBlack, GColorBlack));
    graphics_draw_text(ctx, m->text, fonts_get_system_font(TEXT_FONT),
                       GRect(LEFT, s_tops[i] + SMALL_H - 6, w, s_tops[i + 1] - s_tops[i]), GTextOverflowModeWordWrap,
                       GTextAlignmentLeft, NULL);
  }
}

// --- scrolling ---

static void prv_scroll_to(int16_t y, bool animated) {
  s_target = y < 0 ? 0 : y > s_max ? s_max : y;
  scroll_layer_set_content_offset(s_scroll, GPoint(0, -s_target), animated);
  layer_mark_dirty(s_frame);
}

static void prv_layout(void) {
  int16_t y = 2;
  for (int i = 0; i < s_chat.count; i++) {
    s_tops[i] = y;
    y += SMALL_H - 6 + prv_text_height(s_chat.messages[i].text) + GAP;
  }
  s_tops[s_chat.count] = y;
  const int16_t view = layer_get_bounds(scroll_layer_get_layer(s_scroll)).size.h;
  const int16_t newest = s_chat.count ? s_tops[s_chat.count - 1] - 2 : 0;
  s_max = y > view ? y - view : 0;
  // A new message starts at the top of the screen, even if it is short
  if (s_chat.flags & FLAG_INCOMING && s_max < newest) {
    s_max = newest;
  }
  s_anchor = s_max < newest ? s_max : newest;
  layer_set_frame(s_content, GRect(0, 0, PBL_DISPLAY_WIDTH, s_max + view));
  scroll_layer_set_content_size(s_scroll, GSize(PBL_DISPLAY_WIDTH, s_max + view));
  prv_scroll_to(s_anchor, false);
  layer_mark_dirty(s_content);
}

static int16_t prv_page(void) {
  return layer_get_bounds(scroll_layer_get_layer(s_scroll)).size.h * 2 / 3;
}

// --- buttons ---

// A press meant for the previous chat must not answer the one that just appeared.
static bool prv_too_soon(void) {
  time_t s;
  uint16_t ms;
  time_ms(&s, &ms);
  return (s - s_shown_s) * 1000 + ms - s_shown_ms < 500;
}

static void prv_select(ClickRecognizerRef ref, void *context) {
  activity();
  if (s_chat.count && !prv_too_soon()) {
    reply_dictate(s_chat.id);
  }
}

static int32_t s_picked_chat, s_picked_message;

static void prv_quick_picked(const char *text) {
  reply_text(s_picked_chat, text);
}

static void prv_reaction_picked(const char *emoji) {
  reply_react(s_picked_chat, s_picked_message, emoji);
}

static void prv_up(ClickRecognizerRef ref, void *context) {
  activity();
  if (!s_chat.count || prv_too_soon()) {
    return;
  }
  if (prv_up_scrolls()) {
    int16_t y = s_target - prv_page();
    prv_scroll_to(s_target > s_anchor && y < s_anchor ? s_anchor : y, true);
  } else if (g_model.quick.count) {
    s_picked_chat = s_chat.id;
    options_window_push(&g_model.quick, false, prv_quick_picked);
  }
}

static void prv_down(ClickRecognizerRef ref, void *context) {
  activity();
  if (!s_chat.count || prv_too_soon()) {
    return;
  }
  const Message *m = prv_react_to();
  if (prv_down_scrolls()) {
    int16_t y = s_target + prv_page();
    prv_scroll_to(s_target < s_anchor && y > s_anchor ? s_anchor : y, true);
  } else if (m && g_model.reactions.count) {
    s_picked_chat = s_chat.id;
    s_picked_message = m->id;
    options_window_push(&g_model.reactions, true, prv_reaction_picked);
  }
}

// Holding Up goes back to older messages
static void prv_older(ClickRecognizerRef ref, void *context) {
  activity();
  prv_scroll_to(s_target - prv_page(), true);
}

static void prv_back(ClickRecognizerRef ref, void *context) {
  if (opened_by_message()) {
    leave();
  } else {
    window_stack_pop(true);
  }
}

static void prv_clicks(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
  window_single_click_subscribe(BUTTON_ID_UP, prv_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_down);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back);
  window_long_click_subscribe(BUTTON_ID_UP, 500, prv_older, NULL);
}

// --- window ---

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  const GRect b = layer_get_bounds(root);
  s_scroll = scroll_layer_create(GRect(0, HEAD_H, b.size.w, b.size.h - HEAD_H - FOOT));
  scroll_layer_set_shadow_hidden(s_scroll, true);
  s_content = layer_create(GRect(0, 0, b.size.w, b.size.h));
  layer_set_update_proc(s_content, prv_draw_content);
  scroll_layer_add_child(s_scroll, s_content);
  layer_add_child(root, scroll_layer_get_layer(s_scroll));
  s_frame = layer_create(b);
  layer_set_update_proc(s_frame, prv_draw_frame);
  layer_add_child(root, s_frame);
  window_set_click_config_provider(window, prv_clicks);
  prv_layout();
}

static void prv_appear(Window *window) {
  on_chat_visible();
}

static void prv_unload(Window *window) {
  layer_destroy(s_frame);
  layer_destroy(s_content);
  scroll_layer_destroy(s_scroll);
  window_destroy(window);
  s_window = NULL;
  s_chat.id = -1;
}

static void prv_push(void) {
  if (!s_window) {
    s_window = window_create();
    window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .appear = prv_appear, .unload = prv_unload});
    window_stack_push(s_window, true);
  } else {
    prv_layout();
  }
}

void chat_window_open(int32_t id, const char *name) {
  s_chat.id = id;
  s_chat.flags = 0;
  s_chat.count = 0;
  utf8_copy(s_chat.name, name, sizeof(s_chat.name));
  utf8_copy(s_note, str(S_LOADING), sizeof(s_note));
  prv_push();
}

void chat_window_show(const Conversation *c) {
  if (!s_window || s_chat.id != c->id) {
    time_ms(&s_shown_s, &s_shown_ms);
  }
  // Keep the reading position when the same messages come again, e.g. with a new reaction
  const bool same = s_window && s_chat.id == c->id && s_chat.count && c->count &&
                    s_chat.messages[s_chat.count - 1].id == c->messages[c->count - 1].id;
  const int16_t y = s_target;
  const uint8_t incoming = same ? s_chat.flags & FLAG_INCOMING : 0;
  s_chat = *c;
  s_chat.flags |= incoming;
  utf8_copy(s_note, str(S_EMPTY), sizeof(s_note));
  prv_push();
  if (same) {
    prv_scroll_to(y, false);
  }
}

void chat_window_note(const char *text) {
  if (s_window && !s_chat.count) {
    utf8_copy(s_note, text, sizeof(s_note));
    layer_mark_dirty(s_content);
  }
}

void chat_window_close(void) {
  if (s_window) {
    window_stack_remove(s_window, false);
  }
}

bool chat_window_on_top(void) {
  return s_window && window_stack_get_top_window() == s_window;
}

int32_t chat_window_chat(void) {
  return s_window ? s_chat.id : -1;
}
