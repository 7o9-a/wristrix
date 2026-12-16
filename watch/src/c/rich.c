#include "app.h"

// Messages with formatting. The system draws a text in one font only, so these are laid out here word by word.
// The bridge puts marks of one byte into the text (bridge/rich.go). Each turns something on, and the next one
// of the same kind turns it off.

enum { BOLD = 1 << 1, ITALIC = 1 << 2, STRIKE = 1 << 3, UNDERLINE = 1 << 4, CODE = 1 << 5, QUOTE = 1 << 6, BLOCK = 1 << 7 };
#define HANG 8          // the next lines of this paragraph begin here
#define PIECE 60        // wider words are kept in pieces, so that one fits even where a round screen is narrow
#define INDENT 9        // of quotes and lines of code, with a bar in front
#define KEPT PBL_IF_COLOR_ELSE(4, 2)  // texts whose words have been measured

typedef struct {
  uint16_t at;
  uint8_t length, w;
  uint8_t style;
  uint8_t spaces : 4;   // before it
  uint8_t breaks : 2;   // line breaks before it
  uint8_t hang : 1;
} Word;

typedef struct {
  const char *text, *font;
  Word *words;
  uint16_t count;
  uint8_t space;        // width of one
  uint32_t used;
} Measured;

static Measured s_kept[KEPT];
static uint32_t s_clock;

bool rich_is(const char *text) {
  for (; *text; text++) {
    if ((uint8_t)*text <= HANG) {
      return true;
    }
  }
  return false;
}

static void prv_drop(Measured *m) {
  free(m->words);
  *m = (Measured){.text = NULL};
}

void rich_forget(void) {
  for (int i = 0; i < KEPT; i++) {
    prv_drop(&s_kept[i]);
  }
}

static int16_t prv_width(const char *text, int length, GFont font) {
  char part[PIECE + 8];
  if (length >= (int)sizeof(part)) {
    length = sizeof(part) - 1;
  }
  memcpy(part, text, length);
  part[length] = '\0';
  return graphics_text_layout_get_content_size(part, font, GRect(0, 0, 1000, 60), GTextOverflowModeWordWrap, GTextAlignmentLeft).w;
}

static int prv_letter(const char *s) {  // bytes of the first one
  int n = 1;
  while ((s[n] & 0xc0) == 0x80) {
    n++;
  }
  return n;
}

// Finds the words of a text. Without room for them it only counts.
static int prv_split(const char *text, GFont font, Word *words) {
  int count = 0, spaces = 0, breaks = 0;
  uint8_t style = 0;
  bool hang = false;
  for (const char *p = text; *p;) {
    if ((uint8_t)*p < HANG) {
      style ^= 1 << *p++;
    } else if (*p == HANG) {
      hang = true;
      p++;
    } else if (*p == '\n') {
      breaks += breaks < 3;
      spaces = 0;
      p++;
    } else if (*p == ' ') {
      spaces += spaces < 12;
      p++;
    } else {
      int length = 0;
      while ((uint8_t)p[length] > ' ') {
        length += prv_letter(p + length);
      }
      while (length > 0) {
        int part = length, w = length > PIECE ? PIECE + 1 : prv_width(p, length, font);
        if (w > PIECE) {
          part = 0;
          for (int next = prv_letter(p); part + next <= length; next = prv_letter(p + part)) {
            const int wider = prv_width(p, part + next, font);
            if (part && (wider > PIECE || part + next > PIECE)) {
              break;
            }
            part += next;
            w = wider;
            if (part == length) {
              break;
            }
          }
        }
        if (words) {
          words[count] = (Word){.at = p - text, .length = part, .w = w, .style = style, .spaces = spaces, .breaks = breaks, .hang = hang};
        }
        count++;
        spaces = breaks = 0;
        hang = false;
        p += part;
        length -= part;
      }
    }
  }
  return count;
}

static const Measured *prv_measure(const char *text, const char *key) {
  Measured *m = &s_kept[0];
  for (int i = 0; i < KEPT; i++) {
    if (s_kept[i].text == text && s_kept[i].font == key) {
      s_kept[i].used = ++s_clock;
      return &s_kept[i];
    }
    if (s_kept[i].used < m->used) {
      m = &s_kept[i];
    }
  }
  prv_drop(m);
  GFont font = fonts_get_system_font(key);
  const int count = prv_split(text, font, NULL);
  if (!count) {
    return NULL;
  }
  Word *words = malloc(count * sizeof(Word));
  if (!words) {
    rich_forget();
    words = malloc(count * sizeof(Word));
    if (!words) {
      return NULL;
    }
  }
  prv_split(text, font, words);
  *m = (Measured){.text = text, .font = key, .words = words, .count = count, .used = ++s_clock,
                  .space = prv_width("n n", 3, font) - prv_width("nn", 2, font)};
  return m;
}

// The space in front of a word, if it isn't the first in its line. Code has a box around it, which needs some too.
static int16_t prv_gap(const Measured *m, int i) {
  return m->words[i].spaces * m->space + ((m->words[i].style ^ m->words[i - 1].style) & CODE ? 4 : 0);
}

// --- drawing ---

typedef struct {
  GContext *ctx;
  GFont font;
  int16_t line_h;
  int16_t off;          // from the layer to the screen
  int16_t top, bottom;  // of what can be seen, on the screen
  int16_t least;        // where lines begin, if not further to the right
} Canvas;

// There are no italic letters on the watch, so this slants what has just been drawn.
static void prv_slant(const Canvas *c, GRect box) {
  GBitmap *screen = graphics_capture_frame_buffer(c->ctx);
  if (!screen) {
    return;
  }
#if defined(PBL_COLOR)
  const uint8_t back = colours()->back.argb;
#endif
  const int16_t base = box.origin.y + box.size.h;
  for (int16_t y = box.origin.y; y < base; y++) {
    const int16_t by = (base - y) / 5, on_screen = y + c->off;
    if (!by || on_screen < c->top || on_screen >= c->bottom) {
      continue;
    }
    const GBitmapDataRowInfo row = gbitmap_get_data_row_info(screen, on_screen);
    for (int16_t x = box.origin.x + box.size.w + by - 1; x >= box.origin.x; x--) {
      if (x > row.max_x || x - by < row.min_x) {
        continue;
      }
#if defined(PBL_COLOR)
      row.data[x] = x - by >= box.origin.x ? row.data[x - by] : back;
#else
      const int16_t from = x - by;
      const bool white = from < box.origin.x || (row.data[from / 8] >> (from % 8) & 1);
      row.data[x / 8] = (row.data[x / 8] & ~(1 << (x % 8))) | (white << (x % 8));
#endif
    }
  }
  graphics_release_frame_buffer(c->ctx, screen);
}

static void prv_draw_line(const Canvas *c, const Measured *m, int from, int to, RichLine line, int16_t x, int16_t y) {
  const int16_t base = y + c->line_h * 7 / 8, thick = c->line_h >= 24 ? 2 : 1;
  const uint8_t first = m->words[from].style;
  if (first & (QUOTE | BLOCK)) {
    graphics_context_set_fill_color(c->ctx, first & QUOTE ? colours()->mark : colours()->grey);
    for (int16_t row = y; row < y + c->line_h; row++) {  // along the edge, where that is round
      const GRect at = line(row, 1);
      graphics_fill_rect(c->ctx, GRect(at.origin.x > c->least ? at.origin.x : c->least, row + 2, 3, 1), 0, GCornerNone);
    }
  }
  int16_t start = x;  // of a stretch in the same style
  for (int i = from; i < to; i++) {
    const Word *w = &m->words[i];
    const int16_t gap = i > from ? prv_gap(m, i) : 0;
    if (i == from || w->style != w[-1].style) {
      start = x + gap;
    }
    x += gap;
    char part[PIECE + 8];
    memcpy(part, m->text + w->at, w->length);
    part[w->length] = '\0';
    graphics_context_set_text_color(c->ctx, PBL_IF_COLOR_ELSE(w->style & (BOLD | UNDERLINE) ? colours()->name : colours()->text, colours()->text));
    const GRect at = GRect(x, y - 2, w->w + 20, c->line_h + 8);
    graphics_draw_text(c->ctx, part, c->font, at, GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    if (w->style & BOLD) {  // most of these fonts are bold already
      graphics_draw_text(c->ctx, part, c->font, GRect(at.origin.x + 1, at.origin.y, at.size.w, at.size.h), GTextOverflowModeWordWrap, GTextAlignmentLeft, NULL);
    }
    x += w->w;
    if (i + 1 < to && w[1].style == w->style) {
      continue;
    }
    if (w->style & ITALIC) {
      prv_slant(c, GRect(start, y, x - start, base - y + 1));
    }
    graphics_context_set_fill_color(c->ctx, PBL_IF_COLOR_ELSE(w->style & UNDERLINE ? colours()->name : colours()->text, colours()->text));
    if (w->style & UNDERLINE) {
      graphics_fill_rect(c->ctx, GRect(start, base + 2, x - start, 1), 0, GCornerNone);
    }
    if (w->style & STRIKE) {
      graphics_fill_rect(c->ctx, GRect(start - 1, y + c->line_h * 5 / 8, x - start + 2, thick), 0, GCornerNone);
    }
    if (w->style & CODE) {
      graphics_context_set_stroke_color(c->ctx, colours()->grey);
      graphics_context_set_stroke_width(c->ctx, 1);
      graphics_draw_round_rect(c->ctx, GRect(start - 2, y + c->line_h / 5, x - start + 4, c->line_h), 3);
    }
  }
}

// Goes through the lines of a text and draws them if there is a canvas. Returns where it ends.
static int16_t prv_lines(const Measured *m, int16_t line_h, int16_t y, RichLine line, const Canvas *canvas, int16_t from, int16_t below, int16_t *slack, int16_t *end) {
  int16_t hang = 0;
  for (int i = 0; i < m->count;) {
    const Word *first = &m->words[i];
    const bool paragraph = i == 0 || first->breaks;
    if (first->breaks > 1 && i) {
      y += line_h / 2;
    }
    const int16_t indent = first->style & (QUOTE | BLOCK) ? INDENT : 0, begin = paragraph ? first->spaces * m->space : 0;
    if (paragraph) {
      hang = 0;
    }
    const GRect box = line(y, line_h);
    const int16_t room = box.size.w - indent;
    int16_t x = begin ? begin : hang;
    if (x > room / 3) {
      x = room / 3;
    }
    const int16_t left = (canvas && canvas->least > box.origin.x ? canvas->least : box.origin.x) + indent + x;
    int to = i;
    while (to < m->count && (to == i || !m->words[to].breaks)) {
      // Words that belong together, such as one in bold with a comma behind it
      int next = to;
      int16_t w = 0;
      do {
        w += m->words[next].w + (next > to ? prv_gap(m, next) : 0);
        next++;
      } while (next < m->count && !m->words[next].spaces && !m->words[next].breaks && !m->words[next].hang);
      const int16_t gap = to > i ? prv_gap(m, to) : 0;
      if (m->words[to].hang) {
        hang = x + gap;
      }
      if (x + gap + w <= room) {
        x += gap + w;
        to = next;
        continue;
      }
      if (to == i) {  // too long for any line
        do {
          x += m->words[to].w + (to > i ? prv_gap(m, to) : 0);
          to++;
        } while (to < next && x + prv_gap(m, to) + m->words[to].w <= room);
      }
      break;
    }
    const bool counts = box.origin.y >= from && box.origin.y < below;
    if (slack && counts && room - x < *slack) {
      *slack = room - x;
    }
    if (end && counts && box.origin.x + indent + x > *end) {
      *end = box.origin.x + indent + x;
    }
    if (canvas && box.origin.y + canvas->off < canvas->bottom && box.origin.y + line_h + 6 + canvas->off > canvas->top) {
      prv_draw_line(canvas, m, i, to, line, left, box.origin.y);
    }
    i = to;
    y = box.origin.y + line_h;
  }
  return y;
}

int16_t rich_height(const char *text, const char *font, int16_t line_h, int16_t y, RichLine line) {
  const Measured *m = prv_measure(text, font);
  return m ? prv_lines(m, line_h, y, line, NULL, 0, 0, NULL, NULL) - y : line_h;
}

void rich_extent(const char *text, const char *font, int16_t line_h, int16_t y, RichLine line, int16_t from, int16_t to, int16_t *slack, int16_t *end) {
  const Measured *m = prv_measure(text, font);
  *slack = PBL_DISPLAY_WIDTH;
  *end = 0;
  if (m) {
    prv_lines(m, line_h, y, line, NULL, from, to, slack, end);
  }
}

void rich_draw(GContext *ctx, const Layer *layer, const char *text, const char *font, int16_t line_h, int16_t y, RichLine line, int16_t least, int16_t top, int16_t bottom) {
  const Measured *m = prv_measure(text, font);
  if (m) {
    const Canvas canvas = {.ctx = ctx, .font = fonts_get_system_font(font), .line_h = line_h,
                           .off = layer_convert_point_to_screen(layer, GPointZero).y, .top = top, .bottom = bottom, .least = least};
    prv_lines(m, line_h, y, line, &canvas, 0, 0, NULL, NULL);
  }
}
