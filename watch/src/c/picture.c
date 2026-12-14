#include "app.h"

// Pictures in messages. They are big, so they are fetched one at a time, only when they are in view, and
// only the last few are kept.

#define KEPT 2
#define FAILED 8
#define PATIENCE_S 20

typedef struct {
  int32_t message;  // 0 = free
  GBitmap *bitmap;
} Picture;

static Picture s_kept[KEPT];
static int32_t s_failed[FAILED];  // not asked for again
static int s_next_failed;
static struct {
  int32_t message;  // 0 = nothing on its way
  time_t since;
  GBitmap *bitmap;
  int got;
} s_coming;

static void prv_forget_coming(void) {
  if (s_coming.bitmap) {
    gbitmap_destroy(s_coming.bitmap);
    s_coming.bitmap = NULL;
  }
  s_coming.message = 0;
}

static void prv_free(Picture *p) {
  if (p->bitmap) {
    gbitmap_destroy(p->bitmap);
    p->bitmap = NULL;
  }
  p->message = 0;
}

GBitmap *picture_get(int32_t message) {
  for (int i = 0; i < KEPT; i++) {
    if (s_kept[i].message == message) {
      return s_kept[i].bitmap;
    }
  }
  return NULL;
}

// A place for another picture, at the expense of one that is out of sight
static Picture *prv_room(void) {
  Picture *room = NULL;
  for (int i = 0; i < KEPT; i++) {
    if (!s_kept[i].message) {
      return &s_kept[i];
    }
    if (!chat_window_sees(s_kept[i].message)) {
      room = &s_kept[i];
    }
  }
  return room;
}

void picture_want(int32_t chat, int32_t message, int w, int h) {
  if (s_coming.message == message || picture_get(message)) {
    return;
  }
  if (s_coming.message && chat_window_sees(s_coming.message) && time(NULL) - s_coming.since < PATIENCE_S) {
    return;  // one after the other
  }
  for (int i = 0; i < FAILED; i++) {
    if (s_failed[i] == message) {
      return;
    }
  }
  Picture *room = prv_room();
  if (!room) {
    return;
  }
  prv_free(room);
  prv_forget_coming();
  s_coming.message = message;
  s_coming.since = time(NULL);
  comm_picture(chat, message, w, h);
}

static void prv_failed(void) {
  s_failed[s_next_failed] = s_coming.message;
  s_next_failed = (s_next_failed + 1) % FAILED;
  prv_forget_coming();
  chat_window_picture();
}

void picture_unreachable(void) {
  prv_forget_coming();
}

// The first 16 bytes are the palette on watches with colour, then come the rows.
void picture_received(int32_t message, int w, int h, int index, int count, const uint8_t *data, int length) {
  if (message != s_coming.message) {
    return;  // scrolled on meanwhile
  }
  const int head = PBL_IF_COLOR_ELSE(16, 0), row = PBL_IF_COLOR_ELSE((w + 1) / 2, (w + 7) / 8);
  if (index == 0) {
    if (s_coming.bitmap) {
      gbitmap_destroy(s_coming.bitmap);
    }
    s_coming.bitmap = w > 0 && h > 0 && w < 256 && h < 256 && count == head + row * h
                        ? gbitmap_create_blank(GSize(w, h), PBL_IF_COLOR_ELSE(GBitmapFormat4BitPalette, GBitmapFormat1Bit)) : NULL;
    s_coming.got = 0;
  }
  if (!s_coming.bitmap || index != s_coming.got || index + length > count || length <= 0) {
    prv_failed();
    return;
  }
  uint8_t *pixels = gbitmap_get_data(s_coming.bitmap);
  const int stride = gbitmap_get_bytes_per_row(s_coming.bitmap);
  for (int i = 0; i < length; i++) {
    const int at = index + i - head;
    if (at >= 0) {
      pixels[at / row * stride + at % row] = data[i];
    } else {
#if defined(PBL_COLOR)
      gbitmap_get_palette(s_coming.bitmap)[index + i].argb = data[i];
#endif
    }
  }
  s_coming.got += length;
  if (s_coming.got < count) {
    return;
  }
  Picture *room = prv_room();
  if (room) {
    prv_free(room);
    *room = (Picture){.message = message, .bitmap = s_coming.bitmap};
    s_coming.bitmap = NULL;
  }
  prv_forget_coming();
  chat_window_picture();
}

void picture_keep(int32_t message) {
  for (int i = 0; i < KEPT; i++) {
    if (s_kept[i].message != message) {
      prv_free(&s_kept[i]);
    }
  }
  prv_forget_coming();
}

void picture_clear(void) {
  for (int i = 0; i < KEPT; i++) {
    prv_free(&s_kept[i]);
  }
  prv_forget_coming();
  memset(s_failed, 0, sizeof(s_failed));
}
