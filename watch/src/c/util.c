#include "app.h"

Model g_model;

void utf8_copy(char *dst, const char *src, size_t size) {
  size_t n = 0;
  if (size == 0) {
    return;
  }
  while (src[n] && n < size - 1) {
    n++;
  }
  // Step back if the cut lands inside a multi-byte character
  if (src[n]) {
    while (n > 0 && ((uint8_t)src[n] & 0xC0) == 0x80) {
      n--;
    }
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

void format_time(char *dst, size_t size, uint32_t at) {
  time_t t = (time_t)at, now = time(NULL);
  struct tm then = *localtime(&t);
  const struct tm *today = localtime(&now);
  if (then.tm_yday == today->tm_yday && then.tm_year == today->tm_year) {
    strftime(dst, size, clock_is_24h_style() ? "%H:%M" : "%l:%M", &then);
  } else if (now - t < 6 * 24 * 3600) {
    strftime(dst, size, "%a", &then);
  } else {
    strftime(dst, size, "%d.%m.", &then);
  }
}

// --- text ---

static int s_lang;
static const char *const s_strings[2][S_COUNT] = {
  {
    [S_LOADING] = "Loading…", [S_NO_PHONE] = "Can’t reach your phone", [S_OFFLINE] = "No connection to your bridge",
    [S_SIGNED_OUT] = "Please sign in again at", [S_PAIR] = "Type this code at", [S_YOU] = "You", [S_SENDING] = "Sending…",
    [S_SENT] = "Sent", [S_NOT_SENT] = "Not sent\nSelect: try again", [S_NO_CHATS] = "No chats yet",
    [S_REPLY] = "Reply", [S_REACT] = "React", [S_EMPTY] = "No messages",
  },
  {
    [S_LOADING] = "Lädt…", [S_NO_PHONE] = "Handy nicht erreichbar", [S_OFFLINE] = "Keine Verbindung zur Bridge",
    [S_SIGNED_OUT] = "Bitte neu anmelden auf", [S_PAIR] = "Code eingeben auf", [S_YOU] = "Du", [S_SENDING] = "Sendet…",
    [S_SENT] = "Gesendet", [S_NOT_SENT] = "Nicht gesendet\nMitte: nochmal", [S_NO_CHATS] = "Noch keine Chats",
    [S_REPLY] = "Antworten", [S_REACT] = "Reagieren", [S_EMPTY] = "Keine Nachrichten",
  },
};

const char *str(StringId id) {
  return s_strings[s_lang][id];
}

void set_lang(int lang) {
  s_lang = lang == 1;
}

// --- chat list kept on the watch, so the app never starts empty ---

#define CACHE_VERSION 1
#define KEY_HEADER 1
#define KEY_CHATS 10
#define PER_KEY 2

typedef struct {
  uint8_t version, count, lang;
} CacheHeader;

typedef struct {
  int32_t id;
  uint32_t at;
  uint8_t flags;
  char name[NAME_LEN];
  char preview[PREVIEW_LEN];
} CachedChat;  // two fit into the 256 bytes of one key

void cache_load(void) {
  CacheHeader h;
  if (persist_read_data(KEY_HEADER, &h, sizeof(h)) != sizeof(h) || h.version != CACHE_VERSION) {
    s_lang = strncmp(i18n_get_system_locale(), "de", 2) == 0;
    return;
  }
  set_lang(h.lang);
  CachedChat part[PER_KEY];
  for (int i = 0; i < h.count && i < MAX_CHATS; i++) {
    if (i % PER_KEY == 0 && persist_read_data(KEY_CHATS + i / PER_KEY, part, sizeof(part)) != sizeof(part)) {
      return;
    }
    const CachedChat *from = &part[i % PER_KEY];
    Chat *to = &g_model.chats[i];
    to->id = from->id;
    to->at = from->at;
    to->flags = from->flags;
    utf8_copy(to->name, from->name, sizeof(to->name));
    utf8_copy(to->preview, from->preview, sizeof(to->preview));
    g_model.count = i + 1;
  }
}

void cache_save(void) {
  CachedChat part[PER_KEY];
  for (int i = 0; i < g_model.count; i += PER_KEY) {
    memset(part, 0, sizeof(part));
    for (int j = 0; j < PER_KEY && i + j < g_model.count; j++) {
      const Chat *from = &g_model.chats[i + j];
      part[j].id = from->id;
      part[j].at = from->at;
      part[j].flags = from->flags;
      utf8_copy(part[j].name, from->name, sizeof(part[j].name));
      utf8_copy(part[j].preview, from->preview, sizeof(part[j].preview));
    }
    persist_write_data(KEY_CHATS + i / PER_KEY, part, sizeof(part));
  }
  const CacheHeader h = {.version = CACHE_VERSION, .count = g_model.count, .lang = s_lang};
  persist_write_data(KEY_HEADER, &h, sizeof(h));
}
