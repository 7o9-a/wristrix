#include "app.h"

// One photo on the whole screen. Select makes it bigger, and in the end small again. Up and Down go through
// its parts, column by column. With a touchscreen: tap where it should get bigger, drag to look around.
//
// A photo does not fit into the memory when it is bigger than the screen, so the phone sends the part in
// view. Until that is here, what the screen already shows is moved and enlarged.

#define W PBL_DISPLAY_WIDTH
#define H PBL_DISPLAY_HEIGHT
#define MAX_ZOOM 4
#define PAUSE_MS 250  // fetch nothing while the wearer is still moving
#define HEAD PBL_IF_COLOR_ELSE(16, 0)  // the palette, before the rows
#define MARGIN PBL_IF_ROUND_ELSE(W * 15 / 100, 0)  // so that the corners of a photo can be seen on a round screen

static Window *s_window;
static Layer *s_layer;
static GBitmap *s_bitmap;  // what is on the screen. Colour 0 is black in every photo.
static int32_t s_chat, s_message;
static int s_fit_w, s_fit_h, s_zoom;  // the size of the whole photo is fit * zoom
static GPoint s_at;        // where the screen is on it
static GPoint s_drag;
static bool s_empty, s_failed;
static AppTimer *s_timer;
static int32_t s_request;  // pieces of earlier ones are ignored
static GRect s_part;       // what is on its way, and how much of it is here
static int s_got;

static int prv_get(const uint8_t *row, int x) {
#if defined(PBL_COLOR)
  return x & 1 ? row[x / 2] & 15 : row[x / 2] >> 4;
#else
  return row[x / 8] >> (x % 8) & 1;
#endif
}

static void prv_set(uint8_t *row, int x, int value) {
#if defined(PBL_COLOR)
  row[x / 2] = x & 1 ? (row[x / 2] & 0xf0) | value : (row[x / 2] & 15) | value << 4;
#else
  row[x / 8] = (row[x / 8] & ~(1 << x % 8)) | value << x % 8;
#endif
}

static int prv_down(int n, int by) {  // divides and rounds down, also below zero
  return n >= 0 ? n / by : -((by - 1 - n) / by);
}

// Fills the screen from another picture, or from itself: (at + x) * times / by - from is where x was before.
static void prv_redraw(const GBitmap *old, GPoint from, int times_x, int by_x, int times_y, int by_y) {
  const GRect size = gbitmap_get_bounds(old);
  const uint8_t *source = gbitmap_get_data(old);
  uint8_t *target = gbitmap_get_data(s_bitmap);
  const int old_stride = gbitmap_get_bytes_per_row(old), stride = gbitmap_get_bytes_per_row(s_bitmap);
  uint8_t line[(W + 1) / 2 + 4];
  static int16_t columns[W];
  for (int x = 0; x < W; x++) {
    const int was = prv_down((s_at.x + x) * times_x, by_x) - from.x;
    columns[x] = was >= 0 && was < size.size.w ? was : -1;
  }
  // Rows that come from further down go first from the top, the others then from the bottom. So no row is
  // overwritten before it was needed, and there is no need for a second copy.
  for (int pass = 0; pass < 2; pass++) {
    for (int n = 0; n < H; n++) {
      const int y = pass ? H - 1 - n : n, was = prv_down((s_at.y + y) * times_y, by_y) - from.y;
      if ((was < y) != pass) {
        continue;
      }
      uint8_t *row = target + y * stride;
      const bool there = was >= 0 && was < size.size.h;
      if (there) {
        memcpy(line, source + was * old_stride, old_stride < (int)sizeof(line) ? old_stride : (int)sizeof(line));
      }
      for (int x = 0; x < W; x++) {
        prv_set(row, x, there && columns[x] >= 0 ? prv_get(line, columns[x]) : 0);
      }
    }
  }
}

// --- what is in view ---

static int prv_within(int at, int photo, int screen, int margin) {
  if (photo <= screen || s_zoom == 1) {
    return (photo - screen) / 2;
  }
  return at < -margin ? -margin : at > photo - screen + margin ? photo - screen + margin : at;
}

static GPoint prv_allowed(GPoint at) {
  return GPoint(prv_within(at.x, s_fit_w * s_zoom, W, MARGIN), prv_within(at.y, s_fit_h * s_zoom, H, MARGIN));
}

static void prv_fetch(void *data) {
  s_timer = NULL;
  const GRect photo = GRect(-s_at.x, -s_at.y, s_fit_w * s_zoom, s_fit_h * s_zoom);
  s_part = GRect(0, 0, W, H);
  grect_clip(&s_part, &photo);
  s_got = 0;
  char what[40];
  snprintf(what, sizeof(what), "%d %d %d %d %d %d", photo.size.w, photo.size.h, s_part.origin.x + s_at.x, s_part.origin.y + s_at.y,
           s_part.size.w, s_part.size.h);
  comm_photo(s_chat, s_message, s_request, what);
}

static void prv_fetch_soon(void) {
  s_request++;
  if (s_timer) {
    app_timer_reschedule(s_timer, PAUSE_MS);
  } else {
    s_timer = app_timer_register(PAUSE_MS, prv_fetch, NULL);
  }
  layer_mark_dirty(s_layer);
}

static void prv_go(GPoint to) {
  const GPoint from = s_at, at = prv_allowed(to);
  s_drag = GPointZero;
  if (gpoint_equal(&from, &at)) {
    layer_mark_dirty(s_layer);
    return;
  }
  s_at = at;
  prv_redraw(s_bitmap, from, 1, 1, 1, 1);
  prv_fetch_soon();
}

// What was at this point of the screen gets into the middle
static void prv_zoom(GPoint to) {
  const GPoint from = s_at;
  const int before = s_zoom;
  s_zoom = s_zoom < MAX_ZOOM ? s_zoom * 2 : 1;
  s_at = prv_allowed(GPoint((from.x + to.x) * s_zoom / before - W / 2, (from.y + to.y) * s_zoom / before - H / 2));
  prv_redraw(s_bitmap, from, before, s_zoom, before, s_zoom);
  prv_fetch_soon();
}

void photo_received(int32_t request, int index, int count, const uint8_t *data, int length) {
  if (!s_window || request != s_request || s_timer) {
    return;  // the wearer is somewhere else by now
  }
  const int row = PBL_IF_COLOR_ELSE((s_part.size.w + 1) / 2, (s_part.size.w + 7) / 8);
  if (!data || index != s_got || index + length > count || count != HEAD + row * s_part.size.h) {
    s_failed = true;
    layer_mark_dirty(s_layer);
    return;
  }
  s_got += length;
  s_empty = s_failed = false;
  uint8_t *pixels = gbitmap_get_data(s_bitmap);
  const int stride = gbitmap_get_bytes_per_row(s_bitmap), each = PBL_IF_COLOR_ELSE(2, 8);
  for (int i = 0; i < length; i++) {
    const int at = index + i - HEAD;
    if (at < 0) {
#if defined(PBL_COLOR)
      gbitmap_get_palette(s_bitmap)[index + i].argb = data[i];
#endif
      continue;
    }
    uint8_t *line = pixels + (s_part.origin.y + at / row) * stride;
    const int x = at % row * each;
    for (int n = 0; n < each && x + n < s_part.size.w; n++) {
      prv_set(line, s_part.origin.x + x + n, prv_get(&data[i], n));
    }
  }
  layer_mark_dirty(s_layer);
}

// --- drawing ---

static void prv_draw(Layer *layer, GContext *ctx) {
  const GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  if (s_empty) {
    const int16_t h = 2 * look()->title_h + 6, inset = PBL_IF_ROUND_ELSE(24, 8);
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, str(s_failed ? S_NO_PICTURE : S_LOADING), fonts_get_system_font(look()->title), GRect(inset, (H - h) / 2, W - 2 * inset, h),
                       GTextOverflowModeWordWrap, GTextAlignmentCenter, NULL);
    return;
  }
  graphics_draw_bitmap_in_rect(ctx, s_bitmap, GRect(s_drag.x, s_drag.y, W, H));
  // What Select does: bigger, or small again
  const int r = PBL_IF_ROUND_ELSE(24, 16), in = PBL_IF_ROUND_ELSE(15, 14), u = BIG ? 4 : 3;
  const int x = look_left() ? in - r : W - 1 - in + r, sign = look_left() ? in / 2 - 1 : W - in / 2;
  graphics_context_set_fill_color(ctx, colours()->accent);
  graphics_fill_circle(ctx, GPoint(x, H / 2), r);
  graphics_context_set_fill_color(ctx, colours()->on_accent);
  graphics_fill_rect(ctx, GRect(sign - u, H / 2 - 1, 2 * u + 1, 2), 0, GCornerNone);
  if (s_zoom < MAX_ZOOM) {
    graphics_fill_rect(ctx, GRect(sign - 1, H / 2 - u, 2, 2 * u + 1), 0, GCornerNone);
  }
}

// --- buttons and touch ---

static void prv_select(ClickRecognizerRef ref, void *context) {
  activity();
  prv_zoom(GPoint(W / 2, H / 2));
}

static void prv_step(int direction) {
  activity();
  const GPoint first = prv_allowed(GPoint(-9999, -9999)), last = prv_allowed(GPoint(9999, 9999));
  const GPoint start = direction > 0 ? first : last, end = direction > 0 ? last : first;
  if (s_at.y != end.y) {
    prv_go(GPoint(s_at.x, s_at.y + direction * H * 7 / 10));
  } else if (s_at.x != end.x) {
    prv_go(GPoint(s_at.x + direction * W * 7 / 10, start.y));  // the next column
  }
}

static void prv_up(ClickRecognizerRef ref, void *context) {
  prv_step(-1);
}

static void prv_further(ClickRecognizerRef ref, void *context) {
  prv_step(1);
}

static void prv_clicks(void *context) {
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select);
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 400, prv_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 400, prv_further);
}

#if defined(PBL_TOUCH)
static GPoint s_finger;
static bool s_touched, s_moved;

static void prv_touch(const TouchEvent *event, void *context) {
  const GPoint p = GPoint(event->x, event->y), by = GPoint(p.x - s_finger.x, p.y - s_finger.y);
  switch (event->type) {
    case TouchEvent_Touchdown:
      activity();
      s_finger = p;
      s_touched = !event->non_navigational;
      s_moved = false;
      break;
    case TouchEvent_PositionUpdate:
      if (s_touched && (s_moved || abs(by.x) > 8 || abs(by.y) > 8)) {
        s_moved = true;
        const GPoint at = prv_allowed(GPoint(s_at.x - by.x, s_at.y - by.y));
        s_drag = GPoint(s_at.x - at.x, s_at.y - at.y);
        layer_mark_dirty(s_layer);
      }
      break;
    case TouchEvent_Liftoff:
      if (!s_touched) {
        break;  // the finger that opened this
      }
      s_touched = false;
      if (!s_moved) {
        prv_zoom(p);
      } else if (s_zoom == 1 && by.x > W / 4 && abs(by.y) < by.x) {
        window_stack_remove(s_window, true);  // swiped right, as everywhere
      } else {
        prv_go(GPoint(s_at.x - s_drag.x, s_at.y - s_drag.y));
      }
      break;
  }
}
#endif

// --- window ---

static void prv_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_layer = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_layer, prv_draw);
  layer_add_child(root, s_layer);
  window_set_click_config_provider(window, prv_clicks);
#if defined(PBL_TOUCH)
  window_set_touch_bridge_disabled(window, true);
#endif
  prv_fetch_soon();
}

static void prv_appear(Window *window) {
#if defined(PBL_TOUCH)
  s_touched = false;
  touch_service_subscribe(prv_touch, NULL);
#endif
}

static void prv_disappear(Window *window) {
#if defined(PBL_TOUCH)
  touch_service_unsubscribe();
#endif
}

static void prv_unload(Window *window) {
  if (s_timer) {
    app_timer_cancel(s_timer);
    s_timer = NULL;
  } else if (s_got < HEAD + PBL_IF_COLOR_ELSE((s_part.size.w + 1) / 2, (s_part.size.w + 7) / 8) * s_part.size.h) {
    comm_photo(s_chat, s_message, 0, "");  // the phone need not send the rest
  }
  layer_destroy(s_layer);
  gbitmap_destroy(s_bitmap);
  s_bitmap = NULL;
  window_destroy(window);
  s_window = NULL;
}

bool photo_window_open(void) {
  return s_window;
}

void photo_window_push(int32_t chat, int32_t message, int w, int h) {
  if (s_window || w <= 0 || h <= 0) {
    return;
  }
  picture_keep(message);  // it needs the memory of the others
  rich_forget();
  const GSize size = GSize(W, H);
  const GBitmapFormat format = PBL_IF_COLOR_ELSE(GBitmapFormat4BitPalette, GBitmapFormat1Bit);
  s_bitmap = gbitmap_create_blank(size, format);
  if (!s_bitmap) {
    picture_keep(0);
    s_bitmap = gbitmap_create_blank(size, format);
  }
  if (!s_bitmap) {
    return;
  }
  const GBitmap *small = picture_get(message);
  if (small) {
    w = gbitmap_get_bounds(small).size.w;  // the size in the message may be wrong
    h = gbitmap_get_bounds(small).size.h;
  }
  s_fit_w = W;
  s_fit_h = h * W / w;
  if (s_fit_h > H) {
    s_fit_h = H;
    s_fit_w = w * H / h;
  }
  s_fit_w = s_fit_w < 1 ? 1 : s_fit_w;
  s_fit_h = s_fit_h < 1 ? 1 : s_fit_h;
  s_chat = chat;
  s_message = message;
  s_zoom = 1;
  s_at = prv_allowed(GPointZero);
  s_drag = GPointZero;
  s_empty = !small;
  s_failed = false;
  s_got = 0;
#if defined(PBL_COLOR)
  for (int i = 0; i < 16; i++) {
    gbitmap_get_palette(s_bitmap)[i] = small ? gbitmap_get_palette(small)[i] : GColorBlack;
  }
#endif
  if (small) {
    prv_redraw(small, GPointZero, w, s_fit_w, h, s_fit_h);
  }
  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_window_handlers(s_window, (WindowHandlers){.load = prv_load, .appear = prv_appear, .disappear = prv_disappear, .unload = prv_unload});
  window_stack_push(s_window, true);
}
