#include "app.h"

// Text sizes (a setting on the phone) and everything that makes lists follow a round screen

#define KEY_SIZE 2
#define KEY_LEFT 3
#define EDGE 6  // between text and the edge of a round screen

// Bold wherever it fits: thin strokes are hard to read on these displays
// The regular 24 is too thin for reading, the bold 28 too heavy for anything but the large size
static const Look s_looks[SIZE_COUNT] = {
#if PBL_DISPLAY_WIDTH >= 200
  {FONT_KEY_GOTHIC_18_BOLD, FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_14_BOLD, 18, 24, 28, 16, FONT_KEY_GOTHIC_18_BOLD, 21},
  {FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_18_BOLD, 24, 24, 28, 21, FONT_KEY_GOTHIC_18_BOLD, 21},
  {FONT_KEY_GOTHIC_28_BOLD, FONT_KEY_GOTHIC_28_BOLD, FONT_KEY_GOTHIC_28_BOLD, FONT_KEY_GOTHIC_24_BOLD, 28, 28, 33, 27, FONT_KEY_GOTHIC_28_BOLD, 32},
#else
  {FONT_KEY_GOTHIC_18, FONT_KEY_GOTHIC_18_BOLD, FONT_KEY_GOTHIC_18_BOLD, FONT_KEY_GOTHIC_14_BOLD, 18, 18, 22, 16, FONT_KEY_GOTHIC_14, 17},
  {FONT_KEY_GOTHIC_18_BOLD, FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_14_BOLD, 18, 24, 28, 16, FONT_KEY_GOTHIC_18, 21},
  {FONT_KEY_GOTHIC_24_BOLD, FONT_KEY_GOTHIC_28_BOLD, FONT_KEY_GOTHIC_28_BOLD, FONT_KEY_GOTHIC_18_BOLD, 24, 28, 33, 21, FONT_KEY_GOTHIC_24, 27},
#endif
};
static uint8_t s_size = SIZE_MEDIUM;
static bool s_left;

const Look *look(void) {
  return &s_looks[s_size];
}

void look_load(void) {
  if (persist_exists(KEY_SIZE)) {
    s_size = persist_read_int(KEY_SIZE) % SIZE_COUNT;
  }
  s_left = persist_read_bool(KEY_LEFT);
}

bool look_set(int flags) {
  const int size = flags & 3;
  const bool left = flags & LOOK_LEFT;
  if (size >= SIZE_COUNT || (size == s_size && left == s_left)) {
    return false;
  }
  s_size = size;
  s_left = left;
  persist_write_int(KEY_SIZE, size);
  persist_write_bool(KEY_LEFT, left);
  return true;
}

// PebbleOS turns the picture around in left-handed mode, but doesn't tell apps: only since 4.48, with
// action_bar_layer_is_on_left(), which the SDK does not have yet. Until then it is a setting.
bool look_left(void) {
  return s_left;
}

#if defined(PBL_ROUND)
static int32_t prv_sqrt(int32_t n) {
  int32_t x = n, y = (x + 1) / 2;
  while (y < x) {
    x = y;
    y = (x + n / x) / 2;
  }
  return x;
}
#endif

int16_t round_inset(int16_t top, int16_t bottom) {
#if defined(PBL_ROUND)
  const int32_t r = PBL_DISPLAY_WIDTH / 2;
  const int32_t a = abs(top - r), b = abs(bottom - r), far = a > b ? a : b;
  return far >= r ? r : r - prv_sqrt(r * r - far * far);
#else
  return 0;
#endif
}

// Where a line of text fits into a cell
static GRect prv_line(const Layer *cell, int16_t y, int16_t h) {
  const int16_t w = layer_get_bounds(cell).size.w;
#if defined(PBL_ROUND)
  // Letters are lower in their line than its top, so measure there
  const GPoint at = layer_convert_point_to_screen(cell, GPoint(0, y));
  const int16_t inset = round_inset(at.y + h / 4, at.y + h) + EDGE;
#else
  const int16_t inset = 6;
#endif
  return GRect(inset, y, w > 2 * inset ? w - 2 * inset : 0, h);
}

int16_t look_row_height(bool sub, bool selected) {
  const Look *l = look();
  return l->title_h + (sub && PBL_IF_ROUND_ELSE(selected, true) ? l->sub_h : 0) + PBL_IF_ROUND_ELSE(selected ? 18 : 10, 6);
}

void look_draw_row(GContext *ctx, const Layer *cell, const char *title, const char *sub, GColor dot) {
  const Look *l = look();
  const bool two = sub && sub[0] && PBL_IF_ROUND_ELSE(menu_cell_layer_is_highlighted(cell), true);
  const GTextAlignment align = PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft);
  const int16_t h = layer_get_bounds(cell).size.h;
  const int16_t y = (h - l->title_h - (two ? l->sub_h : 0)) / 2 - l->title_h / 8;
  GFont font = fonts_get_system_font(l->title);
  GRect line = prv_line(cell, y, l->title_h);
  if (!gcolor_equal(dot, GColorClear)) {
    const int r = BIG ? 5 : 4, room = 2 * r + 5;
    int16_t x = line.origin.x + r;
#if defined(PBL_ROUND)
    line.origin.x += room / 2 + 1;
    line.size.w -= room;
    const GSize size = graphics_text_layout_get_content_size(title, font, line, GTextOverflowModeTrailingEllipsis, align);
    x = line.origin.x + (line.size.w - size.w) / 2 - r - 4;
#else
    line.origin.x += room;
    line.size.w -= room;
#endif
    graphics_context_set_fill_color(ctx, dot);
    graphics_fill_circle(ctx, GPoint(x, y + l->title_h * 5 / 8), r);
  }
  graphics_draw_text(ctx, title, font, line, GTextOverflowModeTrailingEllipsis, align, NULL);
  if (two) {
    graphics_draw_text(ctx, sub, fonts_get_system_font(l->sub), prv_line(cell, y + l->title_h - 1, l->sub_h),
                       GTextOverflowModeTrailingEllipsis, align, NULL);
  }
}

int16_t look_header_height(void) {
  return BIG ? 24 : 18;
}

void look_draw_header(GContext *ctx, const Layer *cell, const char *text) {
  const int16_t h = layer_get_bounds(cell).size.h;
  graphics_context_set_fill_color(ctx, PBL_IF_COLOR_ELSE(GColorMintGreen, GColorWhite));
  graphics_fill_rect(ctx, layer_get_bounds(cell), 0, GCornerNone);
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(GColorDarkGreen, GColorBlack));
  graphics_draw_text(ctx, text, fonts_get_system_font(BIG ? FONT_KEY_GOTHIC_18_BOLD : FONT_KEY_GOTHIC_14_BOLD), prv_line(cell, BIG ? -1 : -2, h),
                     GTextOverflowModeTrailingEllipsis, PBL_IF_ROUND_ELSE(GTextAlignmentCenter, GTextAlignmentLeft), NULL);
}

void look_setup_menu(MenuLayer *menu, Window *window) {
  menu_layer_set_highlight_colors(menu, ACCENT, GColorWhite);
  menu_layer_set_click_config_onto_window(menu, window);
  layer_add_child(window_get_root_layer(window), menu_layer_get_layer(menu));
}
