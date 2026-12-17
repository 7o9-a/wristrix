#include "app.h"

// Watch -> phone messages are queued and sent one at a time. Lists from the phone arrive in chunks:
// Count (total), Index (first in this chunk) and Text with records ended by 0x1E, fields split by 0x1F.

#define QUEUE_LEN 8
#define MAX_ATTEMPTS 5
#define RECORD_SEP '\x1e'
#define FIELD_SEP '\x1f'

typedef struct {
  Command cmd;
  int32_t chat, op, message;
  char *text;  // owned
} Outgoing;

static Outgoing s_queue[QUEUE_LEN];
static int s_head, s_len, s_attempts;
static bool s_sending, s_reading;
static AppTimer *s_retry;

// Conversations are received into a copy, so the screen never shows half a transfer.
static Conversation s_staging;

static void prv_next(void);

static void prv_retry(void *data) {
  s_retry = NULL;
  prv_next();
}

static void prv_pop(void) {
  free(s_queue[s_head].text);
  s_queue[s_head].text = NULL;
  s_head = (s_head + 1) % QUEUE_LEN;
  s_len--;
  s_attempts = 0;
}

static void prv_failed(void) {
  if (++s_attempts >= MAX_ATTEMPTS) {
    const Command cmd = s_queue[s_head].cmd;
    prv_pop();
    on_send_failed(cmd);
  }
  if (!s_retry) {
    s_retry = app_timer_register(300 * s_attempts + 200, prv_retry, NULL);
  }
}

static void prv_next(void) {
  if (s_sending || s_len == 0 || s_retry) {
    return;
  }
  const Outgoing *out = &s_queue[s_head];
  DictionaryIterator *iter;
  if (app_message_outbox_begin(&iter) != APP_MSG_OK) {
    prv_failed();
    return;
  }
  dict_write_uint8(iter, MESSAGE_KEY_Type, out->cmd);
  dict_write_int32(iter, MESSAGE_KEY_Id, out->chat);
  dict_write_int32(iter, MESSAGE_KEY_Op, out->op);
  dict_write_int32(iter, MESSAGE_KEY_Msg, out->message);
  if (out->text) {
    dict_write_cstring(iter, MESSAGE_KEY_Text, out->text);
  }
  if (app_message_outbox_send() == APP_MSG_OK) {
    s_sending = true;
  } else {
    prv_failed();
  }
}

static void prv_enqueue(Command cmd, int32_t chat, int32_t op, int32_t message, const char *text) {
  if (s_len == QUEUE_LEN) {
    on_send_failed(cmd);
    return;
  }
  Outgoing *out = &s_queue[(s_head + s_len) % QUEUE_LEN];
  *out = (Outgoing){.cmd = cmd, .chat = chat, .op = op, .message = message};
  if (text) {
    out->text = malloc(strlen(text) + 1);
    if (!out->text) {
      on_send_failed(cmd);
      return;
    }
    strcpy(out->text, text);
  }
  s_len++;
  prv_next();
}

static void prv_sent(DictionaryIterator *iter, void *context) {
  s_sending = false;
  prv_pop();
  prv_next();
}

static void prv_outbox_failed(DictionaryIterator *iter, AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_WARNING, "Outbox failed: %d", (int)reason);
  s_sending = false;
  prv_failed();
}

// --- receiving ---

// Copies one field into dst and returns the position after it.
static const char *prv_field(const char *p, char *dst, size_t size) {
  size_t n = 0;
  while (*p && *p != FIELD_SEP && *p != RECORD_SEP) {
    if (n < size - 1) {
      dst[n++] = *p;
    }
    p++;
  }
  dst[n] = '\0';  // the phone already cut it to size
  return *p == FIELD_SEP ? p + 1 : p;
}

static const char *prv_number(const char *p, uint32_t *value) {
  char num[12];
  p = prv_field(p, num, sizeof(num));
  *value = (uint32_t)atol(num);
  return p;
}

static const char *prv_end_record(const char *p) {
  while (*p && *p != RECORD_SEP) {
    p++;
  }
  return *p ? p + 1 : p;
}

static int32_t prv_int(DictionaryIterator *iter, uint32_t key) {
  const Tuple *t = dict_find(iter, key);
  if (!t) {
    return 0;
  }
  switch (t->length) {
    case 1: return t->value->uint8;
    case 2: return t->value->int16;
    default: return t->value->int32;
  }
}

static void prv_options(Options *options, const char *p, int index) {
  while (*p && index < MAX_OPTIONS) {
    p = prv_end_record(prv_field(p, options->items[index++], OPTION_LEN));
  }
  options->count = index;
}

static void prv_chats(const char *p, int index, int count) {
  uint32_t n;
  while (*p && index < MAX_CHATS) {
    Chat *c = &g_model.chats[index++];
    p = prv_number(p, &n);
    c->id = (int32_t)n;
    p = prv_number(p, &n);
    c->flags = (uint8_t)n;
    p = prv_number(p, &c->at);
    p = prv_field(p, c->name, sizeof(c->name));
    p = prv_end_record(prv_field(p, c->preview, sizeof(c->preview)));
  }
  if (index >= count || index == MAX_CHATS) {
    g_model.count = index;
    on_chats();
  }
}

static void prv_found(const char *p, bool failed) {
  static Found s_found[MAX_FOUND];
  uint32_t n;
  int count = 0;
  while (*p && count < MAX_FOUND) {
    Found *f = &s_found[count++];
    p = prv_number(p, &n);
    f->id = (int32_t)n;
    p = prv_field(p, f->name, sizeof(f->name));
    p = prv_end_record(prv_field(p, f->detail, sizeof(f->detail)));
  }
  find_results(s_found, count, failed);
}

static void prv_messages(int32_t chat, const char *p, int index, int count) {
  uint32_t n;
  if (chat != s_staging.id || index != s_staging.count) {
    return;  // a newer transfer has started, or a piece is missing
  }
  while (*p && index < MAX_MESSAGES) {
    Message *m = &s_staging.messages[index++];
    p = prv_number(p, &n);
    m->id = (int32_t)n;
    p = prv_number(p, &n);
    m->flags = (uint8_t)n;
    p = prv_number(p, &m->at);
    p = prv_field(p, m->sender, sizeof(m->sender));
    const int before = index - 2;  // index is the next one already
    size_t from = 0;  // after the text and the reactions of the one before
    if (before >= 0) {
      from = s_staging.messages[before].text + strlen(message_text(&s_staging, before)) + 1;
      if (from < TEXTS_LEN) {
        from += strlen(s_staging.texts + from) + 1;
      }
    }
    m->text = from < TEXTS_LEN ? from : TEXTS_LEN - 1;
    const size_t room = TEXTS_LEN - m->text;
    p = prv_field(p, s_staging.texts + m->text, room < TEXT_LEN ? room : TEXT_LEN);
    const size_t at = m->text + strlen(message_text(&s_staging, index - 1)) + 1;
    char ignored[2];
    if (at < TEXTS_LEN) {
      p = prv_field(p, s_staging.texts + at, TEXTS_LEN - at < REACTIONS_LEN ? TEXTS_LEN - at : REACTIONS_LEN);
    } else {
      p = prv_field(p, ignored, sizeof(ignored));  // no room left
    }
    p = prv_number(p, &n);
    m->pic_w = (uint8_t)n;
    p = prv_end_record(prv_number(p, &n));
    m->pic_h = m->pic_w ? (uint8_t)n : 0;
  }
  s_staging.count = index;
  if (index >= count || index == MAX_MESSAGES) {
    on_conversation(&s_staging);
  }
}

static void prv_received(DictionaryIterator *iter, void *context) {
  const Tuple *t = dict_find(iter, MESSAGE_KEY_Text);
  const char *text = t && t->type == TUPLE_CSTRING ? t->value->cstring : "";
  const int index = prv_int(iter, MESSAGE_KEY_Index), count = prv_int(iter, MESSAGE_KEY_Count);
  const int32_t id = prv_int(iter, MESSAGE_KEY_Id), flags = prv_int(iter, MESSAGE_KEY_Flags);

  switch ((Type)prv_int(iter, MESSAGE_KEY_Type)) {
    case TYPE_STATUS:
      set_lang(prv_int(iter, MESSAGE_KEY_Lang));
      on_status((Status)flags, text);
      break;
    case TYPE_PAIR: {
      char code[8], address[64];
      set_lang(prv_int(iter, MESSAGE_KEY_Lang));
      prv_field(prv_field(text, code, sizeof(code)), address, sizeof(address));
      on_pair(code, address);
      break;
    }
    case TYPE_CHATS:
      prv_chats(text, index, count);
      break;
    case TYPE_CHAT:
      s_staging.id = id;
      s_staging.flags = (uint8_t)flags;
      s_staging.count = 0;
      utf8_copy(s_staging.name, text, sizeof(s_staging.name));
      break;
    case TYPE_MESSAGES:
      prv_messages(id, text, index, count);
      break;
    case TYPE_QUICK:
      prv_options(&g_model.quick, text, index);
      break;
    case TYPE_REACTIONS:
      prv_options(&g_model.reactions, text, index);
      break;
    case TYPE_SENT:
      on_sent(prv_int(iter, MESSAGE_KEY_Op), flags == 1);
      break;
    case TYPE_FOUND:
      prv_found(text, flags == 1);
      break;
    case TYPE_LOOK:
      if (look_set(flags)) {
        on_look();
      }
      break;
    case TYPE_PICTURE: {
      const Tuple *data = dict_find(iter, MESSAGE_KEY_Data);
      const int32_t size = prv_int(iter, MESSAGE_KEY_Op);
      picture_received(id, size >> 16, size & 0xffff, index, count, data ? data->value->data : NULL, data ? data->length : 0);
      break;
    }
    case TYPE_PHOTO: {
      const Tuple *data = dict_find(iter, MESSAGE_KEY_Data);
      photo_received(prv_int(iter, MESSAGE_KEY_Op), index, count, data ? data->value->data : NULL, data ? data->length : 0);
      break;
    }
    case TYPE_HOLD:
      stay();
      break;
    case TYPE_READ:
      s_reading = false;
      on_read();
      break;
  }
}

static void prv_dropped(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_WARNING, "Inbox dropped: %d", (int)reason);
}

void comm_init(void) {
  s_staging.id = -1;
  app_message_register_inbox_received(prv_received);
  app_message_register_inbox_dropped(prv_dropped);
  app_message_register_outbox_sent(prv_sent);
  app_message_register_outbox_failed(prv_outbox_failed);
  app_message_open(1200, 640);
}

void comm_deinit(void) {
  if (s_retry) {
    app_timer_cancel(s_retry);
    s_retry = NULL;
  }
  app_message_deregister_callbacks();
  while (s_len) {
    prv_pop();
  }
}

void comm_command(Command cmd, int32_t chat) {
  prv_enqueue(cmd, chat, 0, 0, NULL);
}

void comm_send(int32_t chat, int32_t op, int32_t answer_to, const char *text) {
  prv_enqueue(CMD_SEND, chat, op, answer_to, text);
}

void comm_find(const char *said) {
  prv_enqueue(CMD_FIND, 0, 0, 0, said);
}

void comm_react(int32_t chat, int32_t op, int32_t message, const char *emoji) {
  prv_enqueue(CMD_REACT, chat, op, message, emoji);
}

void comm_read(int32_t chat, int32_t message) {
  s_reading = true;
  prv_enqueue(CMD_READ, chat, 0, message, NULL);
}

bool comm_reading(void) {
  return s_reading;
}

void comm_photo(int32_t chat, int32_t message, int32_t request, const char *what) {
  prv_enqueue(CMD_PHOTO, chat, request, message, what);
}

void comm_picture(int32_t chat, int32_t message, int w, int h) {
  prv_enqueue(CMD_PICTURE, chat, w << 16 | h, message, NULL);
}
