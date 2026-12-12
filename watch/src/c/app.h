#pragma once
#include <pebble.h>

// Sizes are bytes of UTF-8. The phone truncates at character boundaries, see protocol.js.
#define NAME_LEN 40
#define PREVIEW_LEN 64
#define SENDER_LEN 28
#define TEXT_LEN 600
#define OPTION_LEN 64
#define MAX_CHATS 20
#define MAX_MESSAGES 12
#define MAX_OPTIONS 10

#define ACCENT PBL_IF_COLOR_ELSE(GColorJaegerGreen, GColorBlack)
#define BIG (PBL_DISPLAY_WIDTH >= 200)

typedef enum {  // phone -> watch
  TYPE_STATUS = 1,     // Flags: Status, Lang, Text
  TYPE_PAIR = 2,       // Text: code FS address
  TYPE_CHATS = 3,      // records: id, flags, time, name, preview
  TYPE_CHAT = 4,       // Id, Flags, Text: name. Messages follow.
  TYPE_MESSAGES = 5,   // records: id, flags, time, sender, text
  TYPE_QUICK = 6,      // records: text
  TYPE_REACTIONS = 7,  // records: emoji
  TYPE_SENT = 8,       // Op, Flags: 1 = sent
} Type;

typedef enum {  // watch -> phone
  CMD_HELLO = 1,
  CMD_CHAT = 2,   // Id
  CMD_SEND = 3,   // Id, Op, Text
  CMD_REACT = 4,  // Id, Op, Msg, Text: emoji
  CMD_READ = 5,   // Id
  CMD_SHOWN = 6,  // Id
} Command;

typedef enum { STATUS_OK = 0, STATUS_OFFLINE = 1, STATUS_SIGNED_OUT = 2, STATUS_LOADING = 3 } Status;

enum { FLAG_DM = 1, FLAG_OWN = 2, FLAG_INCOMING = 4, FLAG_UNREAD = 8 };

typedef struct {
  int32_t id;
  uint8_t flags;
  uint32_t at;
  char name[NAME_LEN];
  char preview[PREVIEW_LEN];
} Chat;

typedef struct {
  int32_t id;
  uint8_t flags;
  uint32_t at;
  char sender[SENDER_LEN];
  char text[TEXT_LEN];
} Message;

typedef struct {
  int32_t id;  // -1 = none
  uint8_t flags;
  char name[NAME_LEN];
  int count;
  Message messages[MAX_MESSAGES];
} Conversation;

typedef struct {
  int count;
  char items[MAX_OPTIONS][OPTION_LEN];
} Options;

typedef struct {
  Chat chats[MAX_CHATS];
  int count;
  Status status;
  Options quick, reactions;
} Model;

extern Model g_model;

// --- util.c ---
void utf8_copy(char *dst, const char *src, size_t size);
void format_time(char *dst, size_t size, uint32_t at);
void cache_load(void);
void cache_save(void);

typedef enum {
  S_LOADING, S_NO_PHONE, S_OFFLINE, S_SIGNED_OUT, S_PAIR, S_YOU, S_SENDING, S_SENT, S_NOT_SENT, S_NO_CHATS,
  S_REPLY, S_REACT, S_EMPTY, S_COUNT
} StringId;
const char *str(StringId id);
void set_lang(int lang);  // 0 = English, 1 = German

// --- comm.c ---
void comm_init(void);
void comm_deinit(void);
void comm_command(Command cmd, int32_t chat);
void comm_send(int32_t chat, int32_t op, const char *text);
void comm_react(int32_t chat, int32_t op, int32_t message, const char *emoji);

// --- main.c: what happens when something arrives ---
void on_status(Status status, const char *text);
void on_pair(const char *code, const char *address);
void on_chats(void);
void on_conversation(const Conversation *c);
void on_sent(int32_t op, bool ok);
void on_send_failed(Command cmd);
bool opened_by_message(void);  // the phone opened the app for a new message
void leave(void);              // back to where the wearer was
void activity(void);           // a button was pressed
void stay(void);               // the wearer uses the app now, so it does not close by itself
void on_chat_visible(void);
bool message_waiting(void);    // another message came in meanwhile

// --- windows ---
void list_window_push(void);
void list_window_reload(void);

void chat_window_open(int32_t id, const char *name);  // shows a loading line until messages arrive
void chat_window_show(const Conversation *c);
void chat_window_note(const char *text);
void chat_window_close(void);
bool chat_window_on_top(void);
int32_t chat_window_chat(void);

void options_window_push(const Options *options, bool emoji, void (*picked)(const char *text));
void notice_show(const char *title, const char *text, bool big_title);
void notice_hide(void);
bool notice_on_top(void);

void reply_dictate(int32_t chat);
void reply_text(int32_t chat, const char *text);
void reply_react(int32_t chat, int32_t message, const char *emoji);
void reply_done(int32_t op, bool ok);
void reply_unreachable(void);
bool reply_dictating(void);
void reply_deinit(void);
