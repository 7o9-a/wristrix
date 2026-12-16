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
  KbRect strip;             // the three suggestions, over the keys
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
#define KB_STRIP_H   22
#define KB_FIELD_GAP 3 // above the field, where the keyboard's colour begins

typedef enum KbTarget {
  KbTargetNone,
  KbTargetKey,
  KbTargetSuggestion,
  KbTargetField,
} KbTarget;

typedef struct KbHit {
  uint8_t target; // KbTarget
  int8_t row;     // KbTargetKey
  int8_t index;   // KbTargetKey: the key in its row; KbTargetSuggestion: the slot
} KbHit;

//! Lays the keys out for a screen. Round screens get the round layout. An overlay is the keyboard
//! over the app's own content, which is left as much of the screen as the keys can spare; the
//! title does not fit in it.
void kb_layout_compute(KbLayout *layout, int width, int height, bool round, bool overlay);

//! The text field with this many lines
KbRect kb_layout_field(const KbLayout *layout, int lines);

//! The top of everything the keyboard draws, when the text field has this many lines
int kb_layout_top(const KbLayout *layout, int lines);

//! The slot's rect in the suggestion strip
KbRect kb_layout_strip_slot(const KbLayout *layout, int slot);

const KbKey *kb_layout_key(const KbLayout *layout, int row, int index);

//! What a touch at (x, y) is on. Keys take the nearest column of their row, so there are no dead
//! spots between them.
KbHit kb_layout_hit(const KbLayout *layout, int x, int y);

//! A touch in the units the word engine reads: x is 8 to a half key across the ten letters of
//! the top row, y 16 to a row of letters. The staggered rows of a QWERTY keyboard are put back,
//! whatever the layout does to them.
void kb_layout_word_point(const KbLayout *layout, int x, int y, int *wx, int *wy);

//! The span of the circle's width over rows y0..y1, shrunk by inset
void kb_layout_chord(int width, int height, int y0, int y1, int inset, int *x, int *w);

int kb_isqrt(int value);
