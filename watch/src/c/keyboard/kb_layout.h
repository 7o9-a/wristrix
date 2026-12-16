/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

// Geometry of the keys, with no dependency on the SDK so that it can be tested on a host.

#include <stdbool.h>
#include <stdint.h>

typedef struct KbRect {
  int16_t x, y, w, h;
} KbRect;

typedef enum KbKind {
  KbKindChar,
  KbKindShift,
  KbKindDelete,
  KbKindSymbols,
  KbKindSpace,
  KbKindSend,
} KbKind;

#define KB_MAX_ROWS     5
#define KB_MAX_ROW_KEYS 10

typedef struct KbKey {
  uint8_t kind; // KbKind
  // A letter or symbol: its index in the layer's row of characters, or -1 for a fixed one
  int8_t index;
  char fixed;     // the comma and the period
  KbRect rect;    // as drawn, with the gap between keys
  int16_t x0, x1; // the columns a touch picks the key from, [x0, x1)
} KbKey;

typedef struct KbRow {
  uint8_t count;
  int16_t top, bottom; // the rows a touch picks the row from, [top, bottom)
  KbKey keys[KB_MAX_ROW_KEYS];
} KbRow;

typedef struct KbLayout {
  int16_t width, height;
  bool round;
  uint8_t row_count;
  KbRow rows[KB_MAX_ROWS];
  int16_t field_x, field_w; // the text field's span, the same for every number of lines
  int16_t field_bottom;     // the field grows up from here
  uint8_t field_max_lines;
  int16_t title_y; // the top of the title line
  // Round: the space bar, the cap of the screen's circle below moon_top, inset by a key gap.
  // moon_r is that circle's radius about (moon_cx, moon_cy); moon_rx is the half width of its flat
  // top and moon_ry its depth.
  int16_t moon_cx, moon_cy, moon_r, moon_top, moon_rx, moon_ry;
} KbLayout;

#define KB_LINE_H    20
#define KB_FIELD_PAD 2
#define KB_FIELD_GAP 3 // above the field, where the keyboard's colour begins

typedef enum KbTarget {
  KbTargetNone,
  KbTargetKey,
  KbTargetField,
} KbTarget;

typedef struct KbHit {
  uint8_t target; // KbTarget
  int8_t row;     // KbTargetKey
  int8_t index;   // KbTargetKey: the key in its row
} KbHit;

//! Lays the keys out for a screen. Round screens get the round layout. An overlay is the keyboard
//! over the app's own content, which is left as much of the screen as the keys can spare; the
//! title does not fit in it.
void kb_layout_compute(KbLayout *layout, int width, int height, bool round, bool overlay);

//! The text field with this many lines
KbRect kb_layout_field(const KbLayout *layout, int lines);

//! The top of everything the keyboard draws, when the text field has this many lines
int kb_layout_top(const KbLayout *layout, int lines);

const KbKey *kb_layout_key(const KbLayout *layout, int row, int index);

//! What a touch at (x, y) is on. Keys take the nearest column of their row, so there are no dead
//! spots between them.
KbHit kb_layout_hit(const KbLayout *layout, int x, int y);

//! The span of the circle's width over rows y0..y1, shrunk by inset
void kb_layout_chord(int width, int height, int y0, int y1, int inset, int *x, int *w);

int kb_isqrt(int value);
