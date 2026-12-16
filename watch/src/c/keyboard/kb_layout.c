/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#include "kb_layout.h"

#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define MAX(a, b) (((a) > (b)) ? (a) : (b))

// The round layout is drawn for a 260 px screen and scaled to the display
#define SCALE(v, size) ((v) * (size) / 260)

int kb_isqrt(int value) {
  if (value <= 0) {
    return 0;
  }
  int root = 0;
  int bit = 1 << 28;
  while (bit > value) {
    bit >>= 2;
  }
  while (bit) {
    if (value >= root + bit) {
      value -= root + bit;
      root = (root >> 1) + bit;
    } else {
      root >>= 1;
    }
    bit >>= 2;
  }
  return root;
}

void kb_layout_chord(int width, int height, int y0, int y1, int inset, int *x, int *w) {
  int r = width / 2 - inset;
  int mid = height / 2;
  int dy = MAX(MAX(y0, y1) - mid, mid - MIN(y0, y1));
  int half = dy < r ? kb_isqrt(r * r - dy * dy) : 0;
  *x = width / 2 - half;
  *w = half * 2;
}

static void prv_set_key(KbRow *row, int at, KbKind kind, int index, char fixed, int x0, int x1,
                        int top, int height) {
  row->keys[at] = (KbKey){
    .kind = kind,
    .index = (int8_t)index,
    .fixed = fixed,
    .rect =
        {(int16_t)(x0 + 1), (int16_t)(top + 1), (int16_t)MAX(1, x1 - x0 - 2),
         (int16_t)(height - 2)},
    .x0 = (int16_t)x0,
    .x1 = (int16_t)x1,
  };
}

static void prv_row_init(KbRow *row, int top, int height) {
  row->count = 0;
  row->top = (int16_t)top;
  row->bottom = (int16_t)(top + height);
}

//! A row of `count` keys filling [left, left + span)
static void prv_even_row(KbRow *row, int count, int left, int span) {
  for (int i = 0; i < count; i++) {
    int x0 = left + span * i / count;
    int x1 = left + span * (i + 1) / count;
    prv_set_key(row, i, KbKindChar, i, '\0', x0, x1, row->top, row->bottom - row->top);
  }
  row->count = (uint8_t)count;
}

// The overlay has shorter rows, and the keys go down until the space bar is a cap 28 px deep, so
// that the app's own content keeps the top of the circle
static void prv_round(KbLayout *l, int size, bool overlay) {
  int rh = SCALE(overlay ? 24 : 28, size);
  int top0 = overlay ? l->height - SCALE(29, size) - 4 * rh : l->height / 2 - SCALE(18, size);
  int inset = 2;

  for (int r = 0; r < 4; r++) {
    prv_row_init(&l->rows[r], top0 + r * rh, rh);
  }
  int x;
  int w;

  // Rows of letters fill the circle's width at their height, the lower edge being the narrow one
  KbRow *row = &l->rows[0];
  kb_layout_chord(l->width, l->height, row->top, row->bottom, inset, &x, &w);
  prv_even_row(row, 10, x, w);
  int pitch = w / 10;

  row = &l->rows[1];
  kb_layout_chord(l->width, l->height, row->top, row->bottom, inset, &x, &w);
  prv_even_row(row, 9, x, w);

  // z to m are as wide as the others, and delete takes what is left
  row = &l->rows[2];
  kb_layout_chord(l->width, l->height, row->top, row->bottom, inset, &x, &w);
  for (int i = 0; i < 7; i++) {
    prv_set_key(row, i, KbKindChar, i, '\0', x + pitch * i, x + pitch * (i + 1), row->top, rh);
  }
  prv_set_key(row, 7, KbKindDelete, -1, '\0', x + pitch * 7, x + w, row->top, rh);
  row->count = 8;

  // Shift, 123 and send share what the comma and the period leave
  row = &l->rows[3];
  kb_layout_chord(l->width, l->height, row->top, row->bottom, inset, &x, &w);
  int big = (w - pitch * 2) / 3;
  int edge = x + big;
  prv_set_key(row, 0, KbKindShift, -1, '\0', x, edge, row->top, rh);
  prv_set_key(row, 1, KbKindSymbols, -1, '\0', edge, edge + big, row->top, rh);
  edge += big;
  prv_set_key(row, 2, KbKindChar, -1, ',', edge, edge + pitch, row->top, rh);
  prv_set_key(row, 3, KbKindChar, -1, '.', edge + pitch, edge + pitch * 2, row->top, rh);
  prv_set_key(row, 4, KbKindSend, -1, '\0', edge + pitch * 2, x + w, row->top, rh);
  row->count = 5;

  // The space bar is the cap of the circle below the keys, a key gap inside the display's edge
  l->moon_top = (int16_t)(top0 + 4 * rh + 1);
  l->moon_cx = (int16_t)(l->width / 2);
  l->moon_cy = (int16_t)(l->height / 2);
  l->moon_r = (int16_t)(size / 2 - inset - 1);
  int dy = l->moon_top - l->moon_cy;
  l->moon_rx = (int16_t)(dy < l->moon_r ? kb_isqrt(l->moon_r * l->moon_r - dy * dy) : 0);
  l->moon_ry = (int16_t)MAX(0, l->moon_cy + l->moon_r - l->moon_top);
  row = &l->rows[4];
  prv_row_init(row, l->moon_top - 1, l->height - l->moon_top + 1);
  row->keys[0] = (KbKey){
    .kind = KbKindSpace,
    .index = -1,
    .rect =
        {(int16_t)(l->moon_cx - l->moon_rx), l->moon_top, (int16_t)(l->moon_rx * 2), l->moon_ry},
    .x0 = 0,
    .x1 = (int16_t)l->width,
  };
  row->count = 1;
  l->row_count = 5;

  l->strip.h = KB_STRIP_H;
  l->strip.y = (int16_t)(top0 - KB_STRIP_H);
  kb_layout_chord(l->width, l->height, l->strip.y, l->strip.y + KB_STRIP_H, inset, &x, &w);
  l->strip.x = (int16_t)x;
  l->strip.w = (int16_t)w;
  l->field_max_lines = 2;
}

// Rectangular screens: a grid 20 units wide, as the keyboard of Pebblegram has always had. The
// overlay has its rows, 22 px tall.
static void prv_rect(KbLayout *l, bool overlay) {
  int rh = overlay ? 22 : 26;
  int span = l->width - 4;
  int top0 = l->height - 3 - rh * 4;
  for (int r = 0; r < 4; r++) {
    prv_row_init(&l->rows[r], top0 + r * rh, rh);
  }
  KbRow *row = &l->rows[0];
  prv_even_row(row, 10, 2, span);
  row = &l->rows[1];
  for (int i = 0; i < 9; i++) {
    int x0 = 2 + span * (1 + i * 2) / 20;
    int x1 = 2 + span * (3 + i * 2) / 20;
    prv_set_key(row, i, KbKindChar, i, '\0', x0, x1, row->top, rh);
  }
  row->count = 9;
  row = &l->rows[2];
  prv_set_key(row, 0, KbKindShift, -1, '\0', 2, 2 + span * 3 / 20, row->top, rh);
  for (int i = 0; i < 7; i++) {
    int x0 = 2 + span * (3 + i * 2) / 20;
    int x1 = 2 + span * (5 + i * 2) / 20;
    prv_set_key(row, 1 + i, KbKindChar, i, '\0', x0, x1, row->top, rh);
  }
  prv_set_key(row, 8, KbKindDelete, -1, '\0', 2 + span * 17 / 20, 2 + span, row->top, rh);
  row->count = 9;
  row = &l->rows[3];
  static const uint8_t starts[6] = {0, 4, 6, 14, 16, 20};
  static const uint8_t kinds[5] = {KbKindSymbols, KbKindChar, KbKindSpace, KbKindChar, KbKindSend};
  for (int i = 0; i < 5; i++) {
    char fixed = i == 1 ? ',' : i == 3 ? '.' : '\0';
    prv_set_key(row, i, (KbKind)kinds[i], -1, fixed, 2 + span * starts[i] / 20,
                2 + span * starts[i + 1] / 20, row->top, rh);
  }
  row->count = 5;
  l->row_count = 4;

  l->strip = (KbRect){2, (int16_t)(top0 - KB_STRIP_H), (int16_t)span, KB_STRIP_H};
  l->field_max_lines = 3;
}

void kb_layout_compute(KbLayout *l, int width, int height, bool round, bool overlay) {
  *l = (KbLayout){.width = (int16_t)width, .height = (int16_t)height, .round = round};
  if (round) {
    prv_round(l, MIN(width, height), overlay);
  } else {
    prv_rect(l, overlay);
  }
  l->field_bottom = (int16_t)(l->strip.y - 2);
  int top = l->field_bottom - (l->field_max_lines * KB_LINE_H + KB_FIELD_PAD * 2);
  int x = 2;
  int w = width - 4;
  if (round) {
    kb_layout_chord(width, height, top, l->field_bottom, 2, &x, &w);
  }
  l->field_x = (int16_t)(x + 4);
  l->field_w = (int16_t)(w - 8);
  l->title_y = (int16_t)(top - 22);
}

KbRect kb_layout_field(const KbLayout *l, int lines) {
  int h = lines * KB_LINE_H + KB_FIELD_PAD * 2;
  return (KbRect){l->field_x, (int16_t)(l->field_bottom - h), l->field_w, (int16_t)h};
}

int kb_layout_top(const KbLayout *l, int lines) {
  return kb_layout_field(l, lines).y - KB_FIELD_GAP;
}

KbRect kb_layout_strip_slot(const KbLayout *l, int slot) {
  int left = l->strip.x + l->strip.w * slot / 3;
  int right = l->strip.x + l->strip.w * (slot + 1) / 3;
  return (KbRect){
    (int16_t)(left + 1), (int16_t)(l->strip.y + 1), (int16_t)(right - left - 2),
    (int16_t)(l->strip.h - 2)
  };
}

const KbKey *kb_layout_key(const KbLayout *l, int row, int index) {
  return &l->rows[row].keys[index];
}

KbHit kb_layout_hit(const KbLayout *l, int x, int y) {
  KbHit none = {KbTargetNone, -1, -1};
  int field_top = l->field_bottom - (l->field_max_lines * KB_LINE_H + KB_FIELD_PAD * 2);
  if (y < field_top) {
    return none;
  }
  if (y < l->strip.y) {
    return (KbHit){KbTargetField, -1, -1};
  }
  if (y < l->rows[0].top) {
    int slot = l->strip.w > 0 ? (x - l->strip.x) * 3 / l->strip.w : 0;
    return (KbHit){KbTargetSuggestion, -1, (int8_t)MAX(0, MIN(2, slot))};
  }
  // A little slack below the last row, where the bezel is
  const KbRow *last = &l->rows[l->row_count - 1];
  if (y >= last->bottom + 10) {
    return none;
  }
  int r = l->row_count - 1;
  while (r > 0 && y < l->rows[r].top) {
    r--;
  }
  const KbRow *row = &l->rows[r];
  if (l->round && r == l->row_count - 1) {
    return (KbHit){KbTargetKey, (int8_t)r, 0};
  }
  for (int i = 0; i < row->count; i++) {
    if (x < row->keys[i].x1 || i == row->count - 1) {
      return (KbHit){KbTargetKey, (int8_t)r, (int8_t)i};
    }
  }
  return none;
}

void kb_layout_word_point(const KbLayout *l, int x, int y, int *wx, int *wy) {
  int top = l->rows[0].top;
  int row_h = l->rows[0].bottom - l->rows[0].top;
  int vy = (y - top) * 16 / row_h;
  vy = MAX(0, MIN(47, vy));
  const KbRow *row = &l->rows[vy / 16];
  int letters = row == &l->rows[1] ? 9 : row == &l->rows[2] ? 7 : 10;
  // Where the first letter of the row sits among the ten, in half keys
  int offset = row == &l->rows[1] ? 1 : row == &l->rows[2] ? 3 : 0;
  int first = l->round || row == &l->rows[0] || row == &l->rows[1] ? 0 : 1;
  const KbKey *keys = &row->keys[first];
  int vx;
  if (x < keys[0].x0) {
    vx = (offset * 8) + 0;
  } else if (x >= keys[letters - 1].x1) {
    vx = (offset + letters * 2) * 8 - 1;
  } else {
    int i = 0;
    while (i < letters - 1 && x >= keys[i].x1) {
      i++;
    }
    int width = MAX(1, keys[i].x1 - keys[i].x0);
    vx = (offset + i * 2) * 8 + (x - keys[i].x0) * 16 / width;
  }
  *wx = MAX(0, MIN(159, vx));
  *wy = vy;
}
