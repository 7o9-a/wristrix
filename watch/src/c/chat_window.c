#include "app.h"

// One conversation. One message is always selected, at first the newest. Up and Down go from message to
// message, and through the text of a long one. Select answers: it listens at once on the newest message
// and shows what can be done with an older one, or with any when held. Down on the newest goes to the list.
//
// On a rectangular screen the messages are one long page. On a round one text has to follow the edge, so the
// lines depend on where they are. There the screen is laid out anew around the message that is selected: the
// others fill what is left above and below, always at the same distance. Only a message that is too long for one
// screen moves by whole screens.
//
// The selected message has bigger letters and a frame. Its text stays on the background, for the contrast.
// On a round screen the messages are bubbles: those of others on the left, with text that follows the edge, and
// the wearer's own on the right, with text that begins at one straight line.

#define HEAD_FONT PBL_IF_ROUND_ELSE(FONT_KEY_GOTHIC_18_BOLD, BIG ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD)
#define HEAD_H PBL_IF_ROUND_ELSE(36, BIG ? 32 : 24)
#define FOOT PBL_IF_ROUND_ELSE(24, 0)  // what Down does, as in the notifications of the system
#define VIEW_H (PBL_DISPLAY_HEIGHT - HEAD_H - FOOT)
#define LEFT 7
#define SIDE (BIG ? 24 : 19)  // what the buttons do, next to them on a rectangular screen
#define NUB 8                 // the same for Select on a round one
#define FLOW 13               // between text and the edge of a round screen
#define GAP (BIG ? 13 : 9)
#define PAD (GAP / 2 - 1)     // the frame of the selected message is this far around it
#define LINE (BIG ? 2 : 1)    // its width
#define INDENT 20             // the wearer's own messages begin here, or further to the right if they are short
#define INSIDE 7              // from the line around a bubble to its text
#define FIRST (60 * VIEW_H)   // on a round screen: where the one begins on which the selected message does
#define ROUNDING 18           // the radius of its corners

static Window *s_window;
static Layer *s_frame;         // header and what the buttons do
static Layer *s_view;          // not a ScrollLayer: on a touchscreen that takes every touch for itself
static Layer *s_content;
static Conversation s_chat;
static char s_note[64];        // shown instead of messages
static bool s_loaded;
static bool s_unread;
static AppTimer *s_picture_timer;
static Animation *s_moving;
static int16_t s_tops[MAX_MESSAGES], s_heights[MAX_MESSAGES];
#if !defined(PBL_ROUND)
static int16_t s_either[MAX_MESSAGES][2];           // heights when not selected and when selected
#endif
#if defined(PBL_COLOR)
static GBitmap *s_tint;        // a lighter shade than the display has: every other pixel is the background
#endif
static int s_selected;
static int16_t s_target;       // where the view is or is scrolling to
static int16_t s_max;
#if defined(PBL_ROUND)
static int16_t s_min;                  // the screens of the selected message go from here to s_max
static uint8_t s_lead[MAX_MESSAGES];   // space above the first line of a message that comes from the screen before
static int16_t s_lead_now;
#endif
static time_t s_shown_s;
static uint16_t s_shown_ms;

static bool prv_newest(void) {
  return s_selected == s_chat.count - 1;
}

static int16_t prv_bottom(int i) {
  return s_tops[i] + s_heights[i];
}

// The selected message goes on above or below the screen
static bool prv_more_above(void) {
  return s_chat.count && s_tops[s_selected] < s_target;
}

static bool prv_more_below(void) {
  return s_chat.count && prv_bottom(s_selected) > s_target + VIEW_H;
}

// --- layout ---

static int16_t prv_head_h(void) {
  return look()->small_h + 2;
}

// For things on the side of the buttons: x as if that was the right
static int16_t prv_side(int16_t x) {
  return look_left() ? PBL_DISPLAY_WIDTH - 1 - x : x;
}

// A picture goes between the name and the text.
static int16_t prv_picture_h(int i) {
  return s_chat.messages[i].pic_h ? s_chat.messages[i].pic_h + 6 : 0;
}

static GRect prv_text_box(int16_t y, int16_t h) {
  return PBL_IF_ROUND_ELSE(GRect(0, y, PBL_DISPLAY_WIDTH, h),
                           GRect(look_left() ? SIDE + 3 : LEFT, y, PBL_DISPLAY_WIDTH - LEFT - SIDE - 3, h));
}

// For formatted text, which is laid out line by line
static GRect prv_line(int16_t y, int16_t h) {
#if defined(PBL_ROUND)
  if (y % VIEW_H + h * 6 / 5 > VIEW_H) {  // letters hang a bit below their line
    y += VIEW_H - y % VIEW_H;
  }
  if (y == FIRST && h > 1) {
    y += s_lead_now;
  }
  // As the system does it: to the edge of a circle that is smaller by FLOW
  const int16_t inset = round_inset_in(FLOW, HEAD_H + y % VIEW_H, HEAD_H + y % VIEW_H + h);
  return GRect(inset, y, PBL_DISPLAY_WIDTH - 2 * inset, h);
#else
  return prv_text_box(y, h);
#endif
}

#if defined(PBL_ROUND)
static GRect prv_own_line(int16_t y, int16_t h) {
  GRect box = prv_line(y, h);
  if (box.origin.x < INDENT) {
    box.size.w -= INDENT - box.origin.x;
    box.origin.x = INDENT;
  }
  return box;
}
#endif

static RichLine prv_lines_of(int i) {
#if defined(PBL_ROUND)
  s_lead_now = s_lead[i];
#endif
  return PBL_IF_ROUND_ELSE(s_chat.messages[i].flags & FLAG_OWN ? prv_own_line : prv_line, prv_line);
}

static int16_t prv_height(int i, int16_t y, bool active) {
  const int16_t before = prv_head_h() + prv_picture_h(i);
  if (!message_text(&s_chat, i)[0] && s_chat.messages[i].pic_h) {
    return before;
  }
  const int16_t line_h = active ? look()->active_h : look()->text_h;
  if (PBL_IF_ROUND_ELSE(true, rich_is(message_text(&s_chat, i)))) {
    return before + rich_height(message_text(&s_chat, i), active ? look()->active : look()->text, line_h, y + before, prv_lines_of(i)) + line_h / 5;
  }
  const GSize size = graphics_text_layout_get_content_size(
    message_text(&s_chat, i), fonts_get_system_font(active ? look()->active : look()->text), prv_text_box(0, 3000), GTextOverflowModeWordWrap,
    GTextAlignmentLeft);
  return before + size.h + line_h / 5;  // the size leaves out what hangs below the line
}

#if defined(PBL_ROUND)
#define EDGES PAD                 // a frame needs this much above and below
#define BEYOND (VIEW_H / 2)       // this much is laid out outside of the screen, for moving and dragging

// Puts a message exactly above this place. Where it begins on the screen before, that is always possible. Else
// the number of lines can change with the place, and the bubble gets a little more room inside.
static void prv_place_above(int i, int16_t end) {
  s_lead[i] = 0;
  int16_t y = end - prv_height(i, EDGES, false), best = y, rest = VIEW_H;
  for (int tries = 0; tries < 30 && rest; tries++) {
    const int16_t d = end - y - prv_height(i, y, false);
    if (d >= 0 && d < rest) {
      rest = d;
      best = y;
    }
    y += d < 0 && d > -4 ? -4 : d;  // its end only moves once a line fits on the screen before
  }
  if (rest && best < FIRST && end > FIRST) {
    // It comes from the screen before: what is left goes above its first line here, as little as possible. That can
    // change the number of lines, too.
    int16_t lead = VIEW_H, at = best;
    for (int16_t y = best + (rest < VIEW_H ? rest : 0), last = best - look()->text_h * 3 / 2; y > last; y--) {
      s_lead[i] = 0;
      const int16_t d = end - y - prv_height(i, y, false);
      if (d < 0 || d >= lead) {
        continue;
      }
      s_lead[i] = d;
      if (prv_height(i, y, false) == end - y) {
        lead = d;
        at = y;
      }
    }
    s_lead[i] = lead < VIEW_H ? lead : 0;
    best = at;
  }
  s_tops[i] = best;
  s_heights[i] = end - best;
}

static void prv_place(int16_t y) {
  const int n = s_selected;
  s_tops[n] = y;
  s_lead[n] = 0;
  s_heights[n] = prv_height(n, y, true);
  s_max = (prv_bottom(n) - 1) / VIEW_H * VIEW_H;
  for (int i = n + 1; i < s_chat.count; i++) {
    s_tops[i] = prv_bottom(i - 1) + GAP;
    s_lead[i] = 0;
    s_heights[i] = s_tops[i] < s_max + VIEW_H + BEYOND ? prv_height(i, s_tops[i], false) : prv_head_h();
  }
  for (int i = n - 1; i >= 0; i--) {
    const int16_t end = s_tops[i + 1] - GAP;
    if (end > FIRST - BEYOND) {
      prv_place_above(i, end);
    } else {
      s_heights[i] = prv_head_h();
      s_tops[i] = end - s_heights[i];
    }
  }
}

static void prv_layout(void) {
  s_min = s_max = 0;
  if (!s_chat.count) {
    return;
  }
  s_min = FIRST;
  s_lead[s_selected] = 0;
  const int16_t whole = prv_height(s_selected, EDGES, true), room = VIEW_H - 2 * EDGES - whole;
  const int16_t other = look()->text_h * 7 / 5 + GAP;  // so that the last line of the one before can be seen
  const int16_t picture = prv_picture_h(s_selected), least = prv_head_h() + (picture ? picture : look()->active_h * 3 / 2);
  // In the middle if others have room above and below, else where the one before can be seen
  int16_t y = FIRST + EDGES + (room <= 0 ? 0 : room / 2 < other && room >= other ? room : room / 2);
  for (int tries = 0;; tries++) {
    prv_place(y);
    const int16_t over = prv_bottom(s_selected) - (FIRST + VIEW_H - EDGES);
    if (tries == 6) {
      if (room >= 0 && over > 0) {
        prv_place(FIRST + EDGES);
      }
      return;
    }
    const int16_t above = s_tops[0] - FIRST - EDGES, below = s_max + VIEW_H - EDGES - prv_bottom(s_chat.count - 1);  // what stays empty
    int16_t to = y;
    if (room >= 0) {
      to += over > 0 ? -over : above > 0 && below > 0 ? (below - above) / 2 : below > 0 ? below : above > 0 ? -above : 0;
    } else if (above > 0) {
      to -= above;
    } else if (!tries && below > 0) {
      to += below;
    }
    const int16_t last = FIRST + VIEW_H - least;  // the name stays with the first line or the picture
    to = to > last ? last : to < FIRST + EDGES ? FIRST + EDGES : to;
    if (abs(to - y) < 3) {
      return;
    }
    y = to;
  }
}
#else
static void prv_place_all(void) {
  int16_t y = PAD + 1;
  for (int i = 0; i < s_chat.count; i++) {
    s_tops[i] = y;
    s_heights[i] = s_either[i][i == s_selected];
    y += s_heights[i] + GAP;
  }
  s_max = y > VIEW_H ? y - VIEW_H : 0;
}

static void prv_layout(void) {
  for (int i = 0; i < s_chat.count; i++) {
    s_either[i][0] = prv_height(i, 0, false);
    s_either[i][1] = prv_height(i, 0, true);
  }
  prv_place_all();
}
#endif

static void prv_moved(Animation *animation, bool finished, void *context) {
  if (animation == s_moving) {
    s_moving = NULL;
    layer_mark_dirty(s_content);
  }
}

static void prv_move(int16_t y, bool animated) {
  if (s_moving) {
    animation_unschedule(s_moving);
    s_moving = NULL;
  }
  GRect frame = layer_get_frame(s_content);
  if (frame.origin.y == -y) {
    return;
  }
  frame.origin.y = -y;
  PropertyAnimation *move = animated ? property_animation_create_layer_frame(s_content, NULL, &frame) : NULL;
  if (!move) {
    layer_set_frame(s_content, frame);
    return;
  }
  s_moving = property_animation_get_animation(move);
  animation_set_duration(s_moving, 180);
  animation_set_curve(s_moving, AnimationCurveEaseOut);
  animation_set_handlers(s_moving, (AnimationHandlers){.stopped = prv_moved}, NULL);
  animation_schedule(s_moving);
}

bool chat_window_sees(int32_t message) {
  for (int i = 0; s_window && i < s_chat.count; i++) {
    if (s_chat.messages[i].id == message) {
      const int16_t top = s_tops[i] + prv_head_h();
      return top < s_target + VIEW_H && top + prv_picture_h(i) > s_target;
    }
  }
  return false;
}

static void prv_fetch_pictures(void *data) {
  s_picture_timer = NULL;
  for (int i = s_chat.count - 1; i >= 0; i--) {
    const Message *m = &s_chat.messages[i];
    if (m->pic_h && chat_window_sees(m->id)) {
      picture_want(s_chat.id, m->id, m->pic_w, m->pic_h);
    }
  }
}

// Not while somebody is only passing by
static void prv_pictures_soon(void) {
  if (s_picture_timer) {
    app_timer_reschedule(s_picture_timer, 300);
  } else {
    s_picture_timer = app_timer_register(300, prv_fetch_pictures, NULL);
  }
}

void chat_window_picture(void) {
  if (s_window && window_is_loaded(s_window)) {
    layer_mark_dirty(s_content);
    prv_pictures_soon();
  }
}

static void prv_scroll_to(int16_t y, bool animated) {
  const int16_t least = PBL_IF_ROUND_ELSE(s_min, 0);
  s_target = y < least ? least : y > s_max ? s_max : y;
  prv_move(s_target, animated);
  layer_mark_dirty(s_frame);
  layer_mark_dirty(s_content);
  prv_pictures_soon();
}

static void prv_show_selected(bool from_below, bool animated) {
  if (!s_chat.count) {
    prv_scroll_to(0, false);
    return;
  }
#if defined(PBL_ROUND)
  const int16_t top = s_tops[s_selected], bottom = prv_bottom(s_selected);
  prv_scroll_to((from_below ? bottom - 1 : top) / VIEW_H * VIEW_H, animated);
#else
  const int16_t top = s_tops[s_selected] - PAD - 1, bottom = prv_bottom(s_selected) + PAD + 1;  // with its frame
  int16_t y = s_target;
  if (bottom - top > VIEW_H) {
    y = from_below ? bottom - VIEW_H : top;
  } else if (top < y) {
    y = top;
  } else if (bottom > y + VIEW_H) {
    y = bottom - VIEW_H;
  }
  prv_scroll_to(y, animated);
#endif
}

// Selects another message. Its size changes with that, so what the wearer looks at is kept in place: the
// top of message keep, or its bottom.
static void prv_choose(int i, int keep, bool bottom) {
  const int before = s_selected;
  if (i == before) {
    return;
  }
  s_selected = i;
#if defined(PBL_ROUND)
  // From where it is now, also under a finger. prv_show_selected moves it to its new place.
  const int16_t was = layer_get_frame(s_content).origin.y + (bottom ? prv_bottom(keep) : s_tops[keep]);
  prv_layout();
  s_target = (bottom ? prv_bottom(keep) : s_tops[keep]) - was;
  prv_move(s_target, false);
  layer_set_frame(s_content, GRect(0, -s_target, PBL_DISPLAY_WIDTH, s_max + 2 * VIEW_H));
#else
  GRect frame = layer_get_frame(s_content);
  const int16_t was = bottom ? prv_bottom(keep) : s_tops[keep];
  if (s_moving) {
    animation_unschedule(s_moving);
    s_moving = NULL;
  }
  prv_place_all();
  const int16_t by = (bottom ? prv_bottom(keep) : s_tops[keep]) - was;
  s_target += by;
  frame.origin.y -= by;
  frame.size.h = s_max + VIEW_H;
  layer_set_frame(s_content, frame);
#endif
  layer_mark_dirty(s_content);
  layer_mark_dirty(s_frame);
}

static void prv_relayout(void) {
  prv_layout();
#if defined(PBL_ROUND)
  s_target = s_target < s_min ? s_min : s_target > s_max ? s_max : s_target;
#endif
  prv_move(s_target, false);
  layer_set_frame(s_content, GRect(0, -s_target, PBL_DISPLAY_WIDTH, s_max + PBL_IF_ROUND_ELSE(2, 1) * VIEW_H));
}

// --- drawing ---

static void prv_icon_mic(GContext *ctx, GPoint c, int u) {
  graphics_fill_rect(ctx, GRect(c.x - u / 2, c.y - u - 2, u + 1, u + u / 2), u / 2, GCornersAll);
  graphics_draw_arc(ctx, GRect(c.x - u, c.y - u, 2 * u + 1, 2 * u - 1), GOvalScaleModeFitCircle, DEG_TO_TRIGANGLE(95),
                    DEG_TO_TRIGANGLE(265));
  graphics_draw_line(ctx, GPoint(c.x, c.y + u), GPoint(c.x, c.y + u + 3));
  graphics_draw_line(ctx, GPoint(c.x - u / 2, c.y + u + 4), GPoint(c.x + u / 2, c.y + u + 4));
}

static void prv_icon_list(GContext *ctx, GPoint c, int u) {
  const int w = BIG ? 2 : 1, gap = u * 2 / 3 + 1;
  for (int i = -1; i <= 1; i++) {
    graphics_fill_rect(ctx, GRect(c.x - u, c.y + i * gap - w / 2, 2 * u + 1, w), 0, GCornerNone);
  }
}

static void prv_icon_arrow(GContext *ctx, GPoint c, int u, int direction) {
  graphics_draw_line(ctx, GPoint(c.x - u, c.y - direction * u / 2), GPoint(c.x, c.y + direction * u / 2));
  graphics_draw_line(ctx, GPoint(c.x + u, c.y - direction * u / 2), GPoint(c.x, c.y + direction * u / 2));
}

// What the button next to it does
static void prv_draw_hint(GContext *ctx, GPoint c, int r) {
  graphics_context_set_fill_color(ctx, colours()->accent);
  graphics_fill_circle(ctx, c, r);
  graphics_context_set_stroke_color(ctx, colours()->on_accent);
  graphics_context_set_fill_color(ctx, colours()->on_accent);
}

static void prv_icon_more(GContext *ctx, GPoint c, int u) {
  for (int i = -1; i <= 1; i++) {
    graphics_fill_circle(ctx, GPoint(c.x, c.y + i * u), BIG ? 2 : 1);
  }
}

static void prv_draw_frame(Layer *layer, GContext *ctx) {
  const GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, colours()->accent);
  graphics_fill_rect(ctx, GRect(0, 0, b.size.w, HEAD_H), 0, GCornerNone);
  graphics_context_set_text_color(ctx, colours()->on_accent);
#if defined(PBL_ROUND)
  const int16_t inset = round_inset(14, HEAD_H) + 4;
  graphics_draw_text(ctx, s_chat.name, fonts_get_system_font(HEAD_FONT), GRect(inset, 8, b.size.w - 2 * inset, 24),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  const int r = 24, u = 4;
  const GPoint select = GPoint(prv_side(b.size.w - NUB + r), b.size.h / 2), mic = GPoint(prv_side(b.size.w - NUB / 2), select.y - 1);
  const GPoint down = GPoint(b.size.w / 2, b.size.h - 13);
#else
  graphics_draw_text(ctx, s_chat.name, fonts_get_system_font(HEAD_FONT), GRect(LEFT, BIG ? -1 : -2, b.size.w - 2 * LEFT, HEAD_H),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  const int r = SIDE, u = BIG ? 6 : 5;
  const GPoint select = GPoint(prv_side(b.size.w + SIDE / 4), HEAD_H + VIEW_H / 2), mic = GPoint(prv_side(b.size.w - SIDE * 2 / 5), select.y - 1);
  const GPoint down = GPoint(mic.x, b.size.h - SIDE - 6);
#endif
  if (!s_chat.count && !s_loaded) {
    return;
  }
  prv_draw_hint(ctx, select, r);
  graphics_context_set_stroke_width(ctx, PBL_IF_ROUND_ELSE(1, BIG ? 3 : 1));
  if (!s_chat.count) {
    prv_icon_mic(ctx, mic, u);
  } else {
    prv_icon_more(ctx, mic, u + PBL_IF_ROUND_ELSE(1, 0));
  }
  if (!s_chat.count) {
    return;
  }
  if (prv_more_below() || !prv_newest()) {
    graphics_context_set_stroke_color(ctx, colours()->mark);
    graphics_context_set_stroke_width(ctx, BIG ? 3 : 2);
    prv_icon_arrow(ctx, down, PBL_IF_ROUND_ELSE(6, u), 1);
  } else {
#if defined(PBL_ROUND)
    graphics_context_set_fill_color(ctx, colours()->accent);
    graphics_fill_circle(ctx, down, 10);
    graphics_context_set_fill_color(ctx, colours()->on_accent);
#else
    prv_draw_hint(ctx, GPoint(select.x, down.y), r);
#endif
    prv_icon_list(ctx, down, PBL_IF_ROUND_ELSE(5, u));
  }
}

// The line with who and when
static void prv_title(int i, char *line, size_t size) {
  const Message *m = &s_chat.messages[i];
  const bool own = m->flags & FLAG_OWN;
  char when[12];
  format_time(when, sizeof(when), m->at);
  if (PBL_IF_ROUND_ELSE(own, false) || (!own && ((s_chat.flags & FLAG_DM) || !strcmp(m->sender, s_chat.name)))) {  // the side of a bubble says whose it is
    snprintf(line, size, "%s", when);
  } else {
    // No room for a name and the time on the small screen
    snprintf(line, size, "%s  %s", own ? str(S_YOU) : m->sender, own || BIG ? when : "");
  }
}

#if defined(PBL_ROUND)
static GRect prv_title_box(int16_t y) {
  const int16_t on_screen = HEAD_H + y % VIEW_H, edge = round_inset(on_screen + prv_head_h() / 4, on_screen + prv_head_h()) + 5;
  // Low on the screen the corner of the bubble reaches in further than the edge
  const int16_t middle = on_screen - PAD + ROUNDING, row = ROUNDING - PAD - look()->small_h / 3;
  const int16_t corner = round_inset_in(ROUNDING + 1, middle, middle) - ROUNDING + round_inset_of(ROUNDING, row > 0 ? row : 0) + 5;
  const int16_t least = corner > FLOW ? corner : FLOW, inset = edge > least ? edge : least;
  return GRect(inset, y, PBL_DISPLAY_WIDTH - 2 * inset, look()->small_h);
}

// The sides of a bubble, and where its lines and its picture begin
typedef struct {
  int16_t left, right, indent, picture;
} Bubble;

// A name that would be cut in half is left out
static bool prv_titled(int i) {
  return s_tops[i] % VIEW_H + prv_head_h() <= VIEW_H;
}

static Bubble prv_bubble(int i) {
  const Message *m = &s_chat.messages[i];
  const bool active = i == s_selected, own = m->flags & FLAG_OWN;
  const char *text = message_text(&s_chat, i);
  char title[SENDER_LEN + 16];
  prv_title(i, title, sizeof(title));
  const GRect box = prv_title_box(s_tops[i]);
  const int16_t from = own && box.origin.x < INDENT ? INDENT : box.origin.x, middle = (PBL_DISPLAY_WIDTH - m->pic_w) / 2;
  int16_t w = graphics_text_layout_get_content_size(title, fonts_get_system_font(look()->small), GRect(0, 0, 1000, 60),
                                                    GTextOverflowModeWordWrap, GTextAlignmentLeft).w + 2;
  w += m->flags & FLAG_UNREAD ? look_draw_dot(NULL, box, look()->small_h, GColorClear).origin.x - box.origin.x : 0;
  int16_t slack = box.origin.x + box.size.w - from - w, end = from + w;
  const bool titled = prv_titled(i) && s_tops[i] >= s_min;
  if (text[0]) {
    int16_t free, last;
    const char *font = active ? look()->active : look()->text;
    const int16_t line_h = active ? look()->active_h : look()->text_h, y = s_tops[i] + prv_head_h() + prv_picture_h(i);
    rich_extent(text, font, line_h, y, prv_lines_of(i), s_min, s_max + VIEW_H, &free, &last);
    if (!last && !titled && !m->pic_h) {  // nothing can be seen but a piece of the bubble
      rich_extent(text, font, line_h, y, prv_lines_of(i), 0, INT16_MAX, &free, &last);
    }
    if (last) {
      slack = free < slack || !titled ? free : slack;
      end = last > end || !titled ? last : end;
    }
  }
  if (!own) {
    end = m->pic_h && middle + m->pic_w > end ? middle + m->pic_w : end;
    return (Bubble){.left = 0, .right = end + INSIDE < PBL_DISPLAY_WIDTH ? end + INSIDE : PBL_DISPLAY_WIDTH, .picture = middle};
  }
  // As far to the right as the widest line allows
  Bubble b = {.right = PBL_DISPLAY_WIDTH, .indent = INDENT + (slack > 0 ? slack : 0)};
  if (m->pic_h) {
    const GRect room = prv_line(s_tops[i] + prv_head_h() + 3, m->pic_h);
    const int16_t furthest = room.origin.x + room.size.w - m->pic_w;
    b.picture = furthest > middle ? furthest : middle;
    b.indent = b.picture < b.indent ? b.picture : b.indent;
    b.picture = b.indent > middle ? b.indent : b.picture;
  }
  b.left = b.indent - INSIDE;
  return b;
}

// The line around a bubble. Its shape is what a disc can reach that rolls around inside of it and of the screen. So
// all corners are equally round, also where a side follows the edge. The inner side of the line is the same with a
// smaller disc, which makes the line equally thick everywhere.
static uint8_t s_edge[VIEW_H + 2 * ROUNDING];  // where the middle of the disc can be in each row, from the edge

static int16_t prv_reach(int16_t side, int16_t first, int16_t last, int16_t row, const uint8_t *disc, int16_t radius) {
  int16_t reach = PBL_DISPLAY_WIDTH;
  const int16_t to = row + radius < last ? row + radius : last;
  for (int16_t y = row - radius > first ? row - radius : first; y <= to; y++) {
    const int16_t x = (s_edge[y + ROUNDING] > side ? s_edge[y + ROUNDING] : side) - disc[abs(y - row)];
    reach = x < reach ? x : reach;
  }
  return reach;
}

static void prv_draw_bubble(GContext *ctx, int i, const Bubble *b, int16_t screen) {
  const bool selected = i == s_selected;
  const int16_t thick = selected ? LINE + 1 : 1, top = s_tops[i] - PAD - screen, bottom = prv_bottom(i) + PAD - screen;
  const int16_t from = top > 0 ? top : 0, to = bottom < VIEW_H ? bottom : VIEW_H, tinted = top + PAD + prv_head_h();
  int16_t radius = ROUNDING;
  radius = bottom - top < 2 * radius + 1 ? (bottom - top - 1) / 2 : radius;
  radius = b->right - b->left < 2 * radius + 1 ? (b->right - b->left - 1) / 2 : radius;
  if (radius <= thick || from >= to) {
    return;
  }
  uint8_t outer[ROUNDING + 1], inner[ROUNDING + 1];
  for (int16_t n = 0; n <= radius; n++) {
    outer[n] = radius - round_inset_of(radius, n);
    inner[n] = n <= radius - thick ? radius - thick - round_inset_of(radius - thick, n) : 0;
  }
  const int16_t first = top + radius > -ROUNDING ? top + radius : -ROUNDING;
  const int16_t last = bottom - 1 - radius < VIEW_H + ROUNDING - 1 ? bottom - 1 - radius : VIEW_H + ROUNDING - 1;
  for (int16_t y = first; y <= last; y++) {
    s_edge[y + ROUNDING] = round_inset_in(radius + 1, HEAD_H + y, HEAD_H + y + 1);
  }
  if (s_tint && selected && tinted > from) {
    graphics_draw_bitmap_in_rect(ctx, s_tint, GRect(b->left, screen + from, b->right - b->left, tinted - from));
  }
  const int16_t side = b->left + radius, other = PBL_DISPLAY_WIDTH - b->right + radius;
  for (int16_t y = from; y < to; y++) {
    const int16_t left = prv_reach(side, first, last, y, outer, radius), right = PBL_DISPLAY_WIDTH - prv_reach(other, first, last, y, outer, radius);
    if (selected && y < tinted) {
      graphics_context_set_fill_color(ctx, colours()->back);
      graphics_fill_rect(ctx, GRect(b->left, screen + y, left - b->left, 1), 0, GCornerNone);
      graphics_fill_rect(ctx, GRect(right, screen + y, b->right - right, 1), 0, GCornerNone);
    }
    graphics_context_set_fill_color(ctx, s_chat.messages[i].flags & FLAG_OWN ? colours()->mine : colours()->theirs);
    if (y < top + thick || y >= bottom - thick) {
      graphics_fill_rect(ctx, GRect(left, screen + y, right - left, 1), 0, GCornerNone);
      continue;
    }
    const int16_t in = prv_reach(side, first, last, y, inner, radius - thick),
                  out = PBL_DISPLAY_WIDTH - prv_reach(other, first, last, y, inner, radius - thick);
    graphics_fill_rect(ctx, GRect(left, screen + y, in - left, 1), 0, GCornerNone);
    graphics_fill_rect(ctx, GRect(out, screen + y, right - out, 1), 0, GCornerNone);
  }
}
#endif

#if !defined(PBL_ROUND)
// Around the selected message
static void prv_draw_mark(GContext *ctx, int i) {
  const int16_t top = s_tops[i] - PAD, h = s_heights[i] + 2 * PAD, head = prv_head_h() + PAD;
  const GRect text = prv_text_box(0, 0), box = GRect(text.origin.x - 5, top, text.size.w + 8, h);
  const GRect name = GRect(box.origin.x, top, box.size.w, head);
#if defined(PBL_COLOR)
  if (s_tint) {
    graphics_draw_bitmap_in_rect(ctx, s_tint, name);
  }
#else
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, name, 4, GCornersTop);
#endif
  graphics_context_set_stroke_color(ctx, colours()->mark);
  for (int n = 0; n < LINE; n++) {
    graphics_draw_round_rect(ctx, grect_inset(box, GEdgeInsets(n)), 4 - n);
  }
}
#endif

static void prv_draw_picture(GContext *ctx, const Message *m, int16_t x, int16_t y) {
  GRect box = GRect(x, y, m->pic_w, m->pic_h);
  GBitmap *bitmap = picture_get(m->id);
  if (bitmap) {
    GRect size = gbitmap_get_bounds(bitmap);
    grect_align(&size, &box, GAlignCenter, true);
    graphics_draw_bitmap_in_rect(ctx, bitmap, size);
    return;
  }
  graphics_context_set_stroke_color(ctx, PBL_IF_COLOR_ELSE(colours()->line, GColorBlack));
  graphics_context_set_stroke_width(ctx, 1);
  graphics_draw_rect(ctx, box);
  box.origin.y += (box.size.h - look()->small_h) / 2 - 2;
  box.size.h = look()->small_h + 4;
  graphics_context_set_text_color(ctx, colours()->grey);
  graphics_draw_text(ctx, str(S_PHOTO), fonts_get_system_font(look()->small), box, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}

static void prv_draw_message(GContext *ctx, const Layer *layer, int i) {
  const Message *m = &s_chat.messages[i];
  const char *text = message_text(&s_chat, i);
  const bool own __attribute__((unused)) = m->flags & FLAG_OWN, selected = i == s_selected;
  const int16_t y = s_tops[i], head = prv_head_h();
  char line[SENDER_LEN + 16];
  prv_title(i, line, sizeof(line));
  GFont font = fonts_get_system_font(look()->small);
#if defined(PBL_ROUND)
  const Bubble bubble = prv_bubble(i);
  const int16_t picture_x = bubble.picture;
  const int16_t seen = -layer_get_frame(layer).origin.y;
  for (int16_t screen = seen / VIEW_H * VIEW_H; screen < seen + VIEW_H; screen += VIEW_H) {  // two while moving
    prv_draw_bubble(ctx, i, &bubble, screen);
  }
  GRect box = prv_title_box(y);
  if (box.origin.x < bubble.indent) {
    box.size.w -= bubble.indent - box.origin.x;
    box.origin.x = bubble.indent;
  }
#else
  GRect box = prv_text_box(y, look()->small_h);
  const int16_t picture_x = box.origin.x;
  if (selected) {
    prv_draw_mark(ctx, i);
  } else if (i + 1 < s_chat.count && i + 1 != s_selected) {
    graphics_context_set_fill_color(ctx, colours()->line);
    graphics_fill_rect(ctx, GRect(box.origin.x, prv_bottom(i) + GAP / 2, box.size.w, 1), 0, GCornerNone);
  }
#endif
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(selected ? colours()->text : own ? colours()->grey : colours()->name,
                                                         selected ? GColorWhite : GColorBlack));
  box.origin.y -= look()->small_h / 10;
  if (PBL_IF_ROUND_ELSE(prv_titled(i), true)) {
    if (m->flags & FLAG_UNREAD) {
      box = look_draw_dot(ctx, box, look()->small_h, PBL_IF_COLOR_ELSE(GColorRed, selected ? GColorWhite : GColorBlack));
    }
    graphics_draw_text(ctx, line, font, box, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  }
  if (m->pic_h) {
    prv_draw_picture(ctx, m, picture_x, y + head + 3);
  }
  if (!text[0]) {
    return;
  }
  const int16_t before = head + prv_picture_h(i);
  graphics_context_set_text_color(ctx, colours()->text);
  if (PBL_IF_ROUND_ELSE(true, rich_is(text))) {
    rich_draw(ctx, layer, text, selected ? look()->active : look()->text, selected ? look()->active_h : look()->text_h, y + before, prv_lines_of(i),
              PBL_IF_ROUND_ELSE(bubble.indent, 0), HEAD_H, HEAD_H + VIEW_H);
    return;
  }
  graphics_draw_text(ctx, text, fonts_get_system_font(selected ? look()->active : look()->text), prv_text_box(y + before - 2, s_heights[i] + look()->active_h),
                     GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
}

static void prv_draw_content(Layer *layer, GContext *ctx) {
  const int16_t top = -layer_get_frame(layer).origin.y;
  if (!s_chat.count) {
    const int16_t h = 3 * look()->title_h + 6, inset = PBL_IF_ROUND_ELSE(24, SIDE + 6);
    graphics_context_set_text_color(ctx, colours()->text);
    graphics_draw_text(ctx, s_note, fonts_get_system_font(look()->title),
                       GRect(inset, (VIEW_H - h) / 2 - 4, PBL_DISPLAY_WIDTH - 2 * inset, h), GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    return;
  }
  for (int i = 0; i < s_chat.count; i++) {
#if defined(PBL_ROUND)
    const int16_t least = s_moving ? 0 : ROUNDING;  // not just a piece of a line
#else
    const int16_t least = -GAP;
#endif
    if (prv_bottom(i) >= top + least && s_tops[i] <= top + VIEW_H - least) {
      prv_draw_message(ctx, layer, i);
    }
  }
}

// --- buttons ---

// A press meant for the previous chat must not answer the one that just appeared.
static bool prv_too_soon(void) {
  time_t s;
  uint16_t ms;
  time_ms(&s, &ms);
  return (s - s_shown_s) * 1000 + ms - s_shown_ms < 500;
}

// The wearer has seen the messages, so the other Matrix apps may know. A message that opened the app is not
// read as long as nobody does anything: the watch may be off the wrist.
static void prv_read(void) {
  if (!s_unread || !s_chat.count) {
    return;
  }
  s_unread = false;
  comm_read(s_chat.id, s_chat.messages[s_chat.count - 1].id);
  for (int i = 0; i < g_model.count; i++) {
    if (g_model.chats[i].id == s_chat.id) {
      g_model.chats[i].flags &= ~FLAG_UNREAD;
    }
  }
}

static void prv_used(void) {
  activity();
  if (!prv_too_soon()) {
    prv_read();
  }
}

static void prv_actions(void) {
  actions_window_push(s_chat.id, &s_chat.messages[s_selected], prv_newest());
}

// The same for every message. Only an empty chat has nothing to choose from.
static void prv_answer(void) {
  if (s_chat.count) {
    prv_actions();
  } else if (s_loaded) {
    reply_dictate(s_chat.id, 0);
  }
}

static void prv_select(ClickRecognizerRef ref, void *context) {
  prv_used();
  if (!prv_too_soon()) {
    prv_answer();
  }
}

// Straight to speaking, without the menu
static void prv_hold(ClickRecognizerRef ref, void *context) {
  prv_used();
  if ((s_chat.count || s_loaded) && !prv_too_soon()) {
    vibes_short_pulse();
    reply_dictate(s_chat.id, !s_chat.count || prv_newest() ? 0 : s_chat.messages[s_selected].id);
  }
}

static void prv_up(ClickRecognizerRef ref, void *context) {
  prv_used();
  if (!s_chat.count || prv_too_soon()) {
    return;
  }
  if (prv_more_above()) {
    const int16_t y = s_target - PBL_IF_ROUND_ELSE(VIEW_H, VIEW_H * 2 / 3);
    prv_scroll_to(PBL_IF_ROUND_ELSE(y, y < s_tops[s_selected] ? s_tops[s_selected] - PAD - 1 : y), true);
  } else if (s_selected > 0) {
    prv_choose(s_selected - 1, s_selected, false);
    prv_show_selected(true, true);
  }
}

static void prv_go_down(bool repeating) {
  if (prv_more_below()) {
    prv_scroll_to(s_target + PBL_IF_ROUND_ELSE(VIEW_H, VIEW_H * 2 / 3), true);
  } else if (!prv_newest()) {
    prv_choose(s_selected + 1, s_selected, true);
    prv_show_selected(false, true);
  } else if (!repeating) {
    stay();  // in the app, also when a message opened it
    window_stack_pop(true);
  }
}

static void prv_down(ClickRecognizerRef ref, void *context) {
  prv_used();
  if (s_chat.count && !prv_too_soon()) {
    prv_go_down(click_recognizer_is_repeating(ref));
  }
}

static void prv_go_back(void) {
  if (opened_by_message()) {
    leave();
  } else {
    window_stack_pop(true);
  }
}

static void prv_back(ClickRecognizerRef ref, void *context) {
  prv_used();
  prv_go_back();
}

static void prv_clicks(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
  window_long_click_subscribe(BUTTON_ID_SELECT, 500, prv_hold, NULL);
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 250, prv_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 250, prv_down);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_back);
}

// --- touch ---

#if defined(PBL_TOUCH)
static int16_t s_pan_from;

// One tap only selects, as it may be meant to light the screen. The second one opens what the first was on,
// even if that has moved since.
static enum { TAP_NOTHING, TAP_MESSAGE, TAP_PHOTO, TAP_END } s_tapped;

static void prv_tapped(const Recognizer *recognizer, RecognizerEvent event) {
  if (event != RecognizerEvent_Completed) {
    return;
  }
  prv_used();
  if (prv_too_soon()) {
    return;
  }
  const int first = s_tapped;
  s_tapped = TAP_NOTHING;
  if (first != TAP_NOTHING && touch_is_double()) {
    const Message *m = &s_chat.messages[s_selected];
    if (first == TAP_END) {
      prv_go_down(false);
    } else if (first == TAP_PHOTO && m->pic_h) {
      photo_window_push(s_chat.id, m->id, m->pic_w, m->pic_h);
    } else {
      prv_answer();
    }
    return;
  }
  const GPoint p = tap_recognizer_get_tap_point(recognizer);
  const int16_t x = prv_side(p.x);
  if (x > PBL_DISPLAY_WIDTH - 40 && abs(p.y - (HEAD_H + VIEW_H / 2)) < 30) {
    s_tapped = TAP_MESSAGE;  // the selected one, like the button there
    return;
  }
  if (!s_chat.count) {
    return;
  }
  if (PBL_IF_ROUND_ELSE(p.y > PBL_DISPLAY_HEIGHT - FOOT - 8, x > PBL_DISPLAY_WIDTH - 40 && p.y > PBL_DISPLAY_HEIGHT - 60)) {
    if (prv_newest() && !prv_more_below()) {
      s_tapped = TAP_END;
    } else {
      prv_go_down(true);
    }
    return;
  }
  const int16_t y = p.y - HEAD_H + s_target;
  for (int i = 0; p.y >= HEAD_H && i < s_chat.count; i++) {
    if (y >= s_tops[i] - GAP / 2 && y < prv_bottom(i) + GAP / 2) {
      const Message *m = &s_chat.messages[i];
      s_tapped = m->pic_h && y >= s_tops[i] + prv_head_h() && y < s_tops[i] + prv_head_h() + prv_picture_h(i) ? TAP_PHOTO : TAP_MESSAGE;
      prv_choose(i, i, false);
      prv_show_selected(false, PBL_IF_ROUND_ELSE(true, false));
      return;
    }
  }
}

#if defined(PBL_ROUND)
// On by a screen: to more of the selected message, or to the last one that can be seen in that direction
static void prv_turn(int by) {
  if (by > 0 ? prv_more_below() : prv_more_above()) {
    prv_scroll_to(s_pan_from + by * VIEW_H, true);
    return;
  }
  int to = s_selected + by;
  if (!by || to < 0 || to >= s_chat.count) {
    prv_scroll_to(s_pan_from, true);
    return;
  }
  while (to + by >= 0 && to + by < s_chat.count &&
         (by > 0 ? s_tops[to + by] + prv_head_h() < s_pan_from + VIEW_H : prv_bottom(to + by) > s_pan_from + prv_head_h())) {
    to += by;
  }
  prv_choose(to, to, by < 0);
  prv_show_selected(by < 0, true);
}
#else
// The finger decides what is in view, so select something there
static void prv_select_visible(void) {
  if (s_chat.count && s_target == s_max && s_pan_from < s_max) {
    prv_choose(s_chat.count - 1, s_chat.count - 1, true);  // back at the end, on the newest
    prv_scroll_to(s_max, true);
    return;
  }
  if (!s_chat.count || (prv_bottom(s_selected) > s_target + 8 && s_tops[s_selected] < s_target + VIEW_H - prv_head_h())) {
    return;
  }
  const bool up = s_tops[s_selected] >= s_target;
  for (int n = 0; n < s_chat.count; n++) {
    const int i = up ? s_chat.count - 1 - n : n;
    if (up ? prv_bottom(i) <= s_target + VIEW_H || s_tops[i] <= s_target : s_tops[i] >= s_target || prv_bottom(i) >= s_target + VIEW_H) {
      prv_choose(i, i, up);
      prv_scroll_to(s_target, true);
      break;
    }
  }
}

#endif

static void prv_panned(const Recognizer *recognizer, RecognizerEvent event) {
  const int16_t dy = pan_recognizer_get_delta_since_start(recognizer).y;
  switch (event) {
    case RecognizerEvent_Started:
      prv_used();
      s_pan_from = s_target;
      break;
    case RecognizerEvent_Updated:
#if defined(PBL_ROUND)
      if (s_chat.count) {
        const int16_t up = s_tops[0] < s_pan_from ? BEYOND : 0, down = prv_bottom(s_chat.count - 1) > s_pan_from + VIEW_H ? BEYOND : 0;
        prv_move(s_pan_from - (dy > up ? up : dy < -down ? -down : dy), false);
      }
#else
      prv_move(s_pan_from - dy < 0 ? 0 : s_pan_from - dy > s_max ? s_max : s_pan_from - dy, false);
#endif
      break;
    case RecognizerEvent_Completed: {
      const int16_t speed = pan_recognizer_get_velocity(recognizer).y;
#if defined(PBL_ROUND)
      prv_turn(dy + speed / 4 > VIEW_H / 4 ? -1 : dy + speed / 4 < -VIEW_H / 4 ? 1 : 0);
#else
      prv_scroll_to(s_pan_from - dy - speed / 4, true);
      prv_select_visible();
#endif
      break;
    }
    default:
      prv_scroll_to(s_pan_from, true);
      break;
  }
}

static void prv_swiped(const Recognizer *recognizer, RecognizerEvent event) {
  if (event == RecognizerEvent_Completed) {
    prv_used();
    prv_go_back();
  }
}

// Recognizers that were there during the touch that brought this screen up would miss the next one. So
// there are fresh ones each time, once that touch is over.
static Recognizer *s_touch[3];
static AppTimer *s_touch_timer;

static void prv_listen_to_touch(void *data) {
  s_touch_timer = NULL;
  for (int i = 0; i < 3; i++) {
    if (s_touch[i]) {
      window_detach_recognizer(s_window, s_touch[i]);
      recognizer_destroy(s_touch[i]);
    }
    s_touch[i] = i == 0   ? tap_recognizer_create(prv_tapped, NULL)
                 : i == 1 ? pan_recognizer_create(prv_panned, NULL, PanAxis_Vertical)
                          : swipe_recognizer_create(prv_swiped, NULL, SwipeDirection_Right);
    window_attach_recognizer(s_window, s_touch[i]);
  }
  s_tapped = TAP_NOTHING;
  touch_watch(true);
}
#endif

// --- window ---

static void prv_colour(void) {
  window_set_background_color(s_window, colours()->back);
#if defined(PBL_COLOR)
  for (int i = 0; s_tint && i < 64; i++) {
    gbitmap_get_data(s_tint)[i / 8 * gbitmap_get_bytes_per_row(s_tint) + i % 8] = ((i / 8 + i) % 2 ? colours()->back : colours()->soft).argb;
  }
#endif
}

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  const GRect b = layer_get_bounds(root);
  s_view = layer_create(GRect(0, HEAD_H, b.size.w, VIEW_H));
  s_content = layer_create(GRect(0, 0, b.size.w, VIEW_H));
  layer_set_update_proc(s_content, prv_draw_content);
#if defined(PBL_COLOR)
  s_tint = gbitmap_create_blank(GSize(8, 8), GBitmapFormat8Bit);
#endif
  layer_add_child(s_view, s_content);
  layer_add_child(root, s_view);
  s_frame = layer_create(b);
  layer_set_update_proc(s_frame, prv_draw_frame);
  layer_add_child(root, s_frame);
  prv_colour();
  window_set_click_config_provider(window, prv_clicks);
#if defined(PBL_TOUCH)
  window_set_touch_bridge_disabled(window, true);  // a tap means the message under the finger here
#endif
  prv_relayout();
  prv_show_selected(false, false);
}

static void prv_appear(Window *window) {
#if defined(PBL_TOUCH)
  if (!s_touch_timer) {
    s_touch_timer = app_timer_register(100, prv_listen_to_touch, NULL);
  }
#endif
  prv_pictures_soon();  // looking at a photo needed their memory
  on_chat_visible();
}

static void prv_disappear(Window *window) {
#if defined(PBL_TOUCH)
  if (s_touch_timer) {
    app_timer_cancel(s_touch_timer);
    s_touch_timer = NULL;
  }
  touch_watch(false);
#endif
}

static void prv_unload(Window *window) {
#if defined(PBL_TOUCH)
  memset(s_touch, 0, sizeof(s_touch));  // the window destroys them
#endif
  if (s_moving) {
    animation_unschedule(s_moving);
    s_moving = NULL;
  }
  if (s_picture_timer) {
    app_timer_cancel(s_picture_timer);
    s_picture_timer = NULL;
  }
  picture_clear();
  rich_forget();
  layer_destroy(s_frame);
  layer_destroy(s_content);
  layer_destroy(s_view);
#if defined(PBL_COLOR)
  if (s_tint) {
    gbitmap_destroy(s_tint);
    s_tint = NULL;
  }
#endif
  window_destroy(window);
  s_window = NULL;
  s_chat.id = -1;
}

static void prv_push(void) {
  if (!s_window) {
    s_window = window_create();
    window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .appear = prv_appear, .disappear = prv_disappear, .unload = prv_unload});
    window_stack_push(s_window, true);
  } else {
    prv_relayout();
    prv_show_selected(false, false);
  }
}

void chat_window_open(int32_t id, const char *name) {
  s_chat.id = id;
  s_chat.flags = 0;
  s_chat.count = 0;
  s_selected = 0;
  s_target = 0;
  s_loaded = false;
  s_unread = false;
  utf8_copy(s_chat.name, name, sizeof(s_chat.name));
  utf8_copy(s_note, str(S_LOADING), sizeof(s_note));
  prv_push();
}

void chat_window_show(const Conversation *c) {
  const bool same = s_window && s_chat.id == c->id;
  if (!same) {
    time_ms(&s_shown_s, &s_shown_ms);
  }
  // Somebody reading older messages stays there when something new comes in
  const bool reading = same && s_chat.count && (!prv_newest() || (c->count && c->messages[c->count - 1].id == s_chat.messages[s_selected].id));
  const int32_t selected = reading ? s_chat.messages[s_selected].id : -1;
  const int16_t offset = reading ? s_target - s_tops[s_selected] : 0;
  const bool opened = !same || !s_loaded, incoming = c->flags & FLAG_INCOMING;
  s_unread = (same && s_unread) || incoming || (c->flags & FLAG_UNREAD);
  s_chat = *c;
  rich_forget();
  s_loaded = true;
  s_selected = c->count ? c->count - 1 : 0;
  bool found = false;
  for (int i = 0; reading && i < c->count; i++) {
    if (c->messages[i].id == selected) {
      s_selected = i;
      found = true;
    }
  }
  utf8_copy(s_note, str(c->flags & FLAG_DM ? S_START : S_EMPTY), sizeof(s_note));
  if (!found) {
    s_target = 0;
  }
  prv_push();
  if (found && window_is_loaded(s_window)) {
    const int16_t y = s_tops[s_selected] + offset;
    prv_scroll_to(PBL_IF_ROUND_ELSE((y < 0 ? 0 : y + VIEW_H / 2) / VIEW_H * VIEW_H, y), false);
    if (s_heights[s_selected] <= VIEW_H) {
      prv_show_selected(false, false);
    }
  }
  if (opened && !incoming && !opened_by_message()) {
    prv_read();  // somebody picked this chat to read it
  }
}

void chat_window_look(void) {
  if (s_window && window_is_loaded(s_window)) {
    prv_colour();
    prv_relayout();
    prv_show_selected(false, false);
  }
}

void chat_window_note(const char *text) {
  if (s_window && !s_chat.count && !s_loaded) {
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
