#pragma once
#include <pebble.h>

// Sizes are bytes of UTF-8. The phone truncates at character boundaries, see protocol.js.
#define NAME_LEN 40
#define PREVIEW_LEN 64
#define SENDER_LEN 28
#define TEXT_LEN 600
#define REACTIONS_LEN 20  // to one message, shown next to its name
#define OPTION_LEN 64
#define DETAIL_LEN 64
#define MAX_CHATS 30     // favourites and the 20 most recent
#define MAX_MESSAGES PBL_IF_COLOR_ELSE(20, 12)  // the watches with colour have twice the memory, see index.js
#define TEXTS_LEN PBL_IF_COLOR_ELSE(7000, 4800)  // all texts of a chat, see protocol.js
#define MAX_FOUND 8
#define MAX_OPTIONS 10

#define BIG (PBL_DISPLAY_WIDTH >= 200)

typedef enum {  // phone -> watch
  TYPE_STATUS = 1,     // Flags: Status, Lang, Text
  TYPE_PAIR = 2,       // Text: code FS address
  TYPE_CHATS = 3,      // records: id, flags, time, name, preview
  TYPE_CHAT = 4,       // Id, Flags, Text: name. Messages follow.
  TYPE_MESSAGES = 5,   // records: id, flags, time, sender, text, reactions, picture width, height
  TYPE_QUICK = 6,      // records: text
  TYPE_REACTIONS = 7,  // records: emoji
  TYPE_SENT = 8,       // Op, Flags: 1 = sent
  TYPE_FOUND = 9,      // records: id, name, detail. Flags: 1 = the search failed
  TYPE_LOOK = 10,      // Flags: text size, LOOK_LEFT, LOOK_DARK, the colour and LOOK_LIKE_WATCH
  TYPE_PICTURE = 11,   // Id: message, Op: size, Index and Count in bytes, Data. Count 0: it can't be shown
  TYPE_HOLD = 12,      // the settings are open on the phone, which needs the app running
  TYPE_READ = 13,      // the last CMD_READ has been dealt with
  TYPE_PHOTO = 14,     // Op: the request, Index and Count in bytes, Data. Count 0: it can't be shown
} Type;

typedef enum {  // watch -> phone
  CMD_HELLO = 1,
  CMD_CHAT = 2,   // Id
  CMD_SEND = 3,   // Id, Op, Text
  CMD_REACT = 4,  // Id, Op, Msg, Text: emoji
  CMD_READ = 5,   // Id, Msg: the last one the watch has
  CMD_SHOWN = 6,  // Id
  CMD_FIND = 7,   // Text: what was said
  CMD_PICTURE = 8,  // Id, Msg, Op: size
  CMD_PHOTO = 9,  // Id, Msg, Op: number of the request, Text: size of the whole photo and the part to send. Empty: nothing more
} Command;

typedef enum { STATUS_OK = 0, STATUS_OFFLINE = 1, STATUS_SIGNED_OUT = 2, STATUS_LOADING = 3 } Status;

enum { FLAG_DM = 1, FLAG_OWN = 2, FLAG_INCOMING = 4, FLAG_UNREAD = 8, FLAG_FAVOURITE = 16 };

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
  uint8_t pic_w, pic_h;  // 0 = no picture
  uint32_t at;
  char sender[SENDER_LEN];
  uint16_t text;  // where it begins in texts, see message_text()
} Message;

typedef struct {
  int32_t id;  // -1 = none
  uint8_t flags;
  char name[NAME_LEN];
  int count;
  Message messages[MAX_MESSAGES];
  char texts[TEXTS_LEN];  // one after the other, as most are short, each followed by its reactions
} Conversation;

static inline const char *message_text(const Conversation *c, int i) {
  return c->texts + c->messages[i].text;
}

static inline const char *message_reactions(const Conversation *c, int i) {
  const char *text = message_text(c, i);
  const size_t at = (size_t)(text - c->texts) + strlen(text) + 1;
  return at < TEXTS_LEN ? c->texts + at : "";
}

typedef struct {
  int count;
  char items[MAX_OPTIONS][OPTION_LEN];
} Options;

typedef struct {
  int32_t id;
  char name[NAME_LEN];
  char detail[DETAIL_LEN];
} Found;

typedef struct {
  Chat chats[MAX_CHATS];
  int count;
  Status status;
  Options quick, reactions;
} Model;

extern Model g_model;

// --- util.c ---
void utf8_copy(char *dst, const char *src, size_t size);

// While a window watches: was the latest touch the second tap on the same spot, or just a first one?
void touch_watch(bool on);
bool touch_is_double(void);
bool touch_is_single(void);  // false for buttons
void format_time(char *dst, size_t size, uint32_t at);
void cache_load(void);
void cache_save(void);

typedef enum {
  S_LOADING, S_NO_PHONE, S_OFFLINE, S_SIGNED_OUT, S_PAIR, S_YOU, S_SENDING, S_SENT, S_NOT_SENT, S_NO_CHATS,
  S_EMPTY, S_FAVOURITES, S_RECENT, S_NEW, S_WHO, S_SEARCHING, S_NOBODY, S_CHOOSE, S_SPEAK, S_TYPE, S_SEND, S_QUICK, S_ANSWER, S_START, S_PHOTO, S_VIEW, S_NO_PICTURE, S_SETUP, S_COUNT
} StringId;
const char *str(StringId id);
void set_lang(int lang);  // 0 = English, 1 = German
bool german(void);

// --- look.c: text sizes, colours, and fitting things to a round screen ---
typedef enum { SIZE_SMALL, SIZE_MEDIUM, SIZE_LARGE, SIZE_COUNT } TextSize;
typedef struct {
  const char *text, *title, *small;  // messages, names of chats, names and times, with their line heights
  uint8_t text_h, title_h, small_h;
  const char *sub;                   // second line in lists
  uint8_t sub_h;
} Look;
const Look *look(void);
void look_load(void);
#define LOOK_LEFT 4         // added to the size: the watch is worn with the buttons on the left
#define LOOK_DARK 8
#define LOOK_COLOUR 16      // times the number of the colour
#define LOOK_LIKE_WATCH 256  // dark when the watch is: LOOK_DARK is ignored
#define LOOK_VIBE_OFF 512   // no vibration when a message comes in
typedef struct {
  GColor accent, on_accent;   // bars, buttons and the selected row
  GColor back, text;          // messages
  GColor soft, on_soft;       // headers in lists, and the name on the selected message
  GColor mark;                // thin lines in the accent colour, on back
  GColor own_soft, own_mark, own_name;  // the same for the wearer's own messages, in a very different colour
  GColor name, grey, line;    // also on back
} Colours;
const Colours *colours(void);
bool look_set(int flags);  // returns true if it changed
bool look_left(void);
bool look_vibe(void);  // vibrate when a message comes in
// One or two lines in a menu row. On a round screen each begins where the edge is at that height.
void look_draw_row(GContext *ctx, const Layer *cell, const char *title, const char *sub, GColor dot);
GRect look_draw_dot(GContext *ctx, GRect line, int16_t line_h, GColor dot);
int16_t look_row_height(bool sub, bool selected);
void look_draw_header(GContext *ctx, const Layer *cell, const char *text);
int16_t look_header_height(void);
GColor look_dark_accent(void);  // white can be read on it
void look_setup_menu(MenuLayer *menu, Window *window);
void look_colour_menu(MenuLayer *menu, Window *window);
int16_t round_inset(int16_t top, int16_t bottom);  // how far the edge of the screen reaches in, in screen coordinates
int16_t round_inset_in(int16_t margin, int16_t top, int16_t bottom);  // the same for a circle smaller by margin

// --- rich.c: messages with formatting ---
// Where a line of text goes that should be at y: lower if there is no room for it, and as wide as the screen is there
typedef GRect Box;  // GRect( is a macro
typedef Box (*RichLine)(int16_t y, int16_t h);
bool rich_is(const char *text);  // false: plain text, which the system draws better
int16_t rich_height(const char *text, const char *font, int16_t line_h, int16_t y, RichLine line);
// Only what is on the screen between top and bottom
void rich_draw(GContext *ctx, const Layer *layer, const char *text, const char *font, int16_t line_h, int16_t y, RichLine line, bool own, int16_t top, int16_t bottom);
void rich_forget(void);  // the texts have changed

// --- comm.c ---
void comm_init(void);
void comm_deinit(void);
void comm_command(Command cmd, int32_t chat);
void comm_send(int32_t chat, int32_t op, int32_t answer_to, const char *text);
void comm_find(const char *said);
void comm_read(int32_t chat, int32_t message);
bool comm_reading(void);  // the phone has not confirmed the last comm_read yet
void comm_picture(int32_t chat, int32_t message, int w, int h);
void comm_photo(int32_t chat, int32_t message, int32_t request, const char *what);
void comm_react(int32_t chat, int32_t op, int32_t message, const char *emoji);

// --- main.c: what happens when something arrives ---
void on_status(Status status, const char *text);
void on_pair(const char *code, const char *address);
void on_chats(void);
void on_look(void);  // another text size
void on_conversation(const Conversation *c);
void on_sent(int32_t op, bool ok);
void on_read(void);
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
void list_window_look(void);

void chat_window_open(int32_t id, const char *name);  // shows a loading line until messages arrive
void chat_window_show(const Conversation *c);
void chat_window_note(const char *text);
void chat_window_close(void);
bool chat_window_on_top(void);
int32_t chat_window_chat(void);
void chat_window_look(void);
void chat_window_picture(void);          // one has arrived, or will not
bool chat_window_sees(int32_t message);  // its picture is in view

GBitmap *picture_get(int32_t message);  // NULL if it is not here
void picture_want(int32_t chat, int32_t message, int w, int h);
void picture_received(int32_t message, int w, int h, int index, int count, const uint8_t *data, int length);
void picture_unreachable(void);
void picture_clear(void);
void picture_keep(int32_t message);  // and forget the others

void photo_window_push(int32_t chat, int32_t message, int w, int h);  // the size is only for the shape
void photo_received(int32_t request, int index, int count, const uint8_t *data, int length);
bool photo_window_open(void);

void options_window_push(const Options *options, void (*picked)(const char *text));
// What can be done with one message: look at its photo, speak an answer, pick a quick reply, or react
void actions_window_push(int32_t chat, const Message *message, bool newest);

void find_start(void);  // ask for a name
void find_results(const Found *found, int count, bool failed);
void find_unreachable(void);
bool find_busy(void);
void find_deinit(void);

void notice_show(const char *title, const char *text, bool big_title);
void notice_hide(void);
void notice_look(void);
bool notice_on_top(void);

// answer_to is the message this is an answer to, 0 for none
void reply_dictate(int32_t chat, int32_t answer_to);
void reply_text(int32_t chat, int32_t answer_to, const char *text);
void reply_react(int32_t chat, int32_t message, const char *emoji);
void reply_done(int32_t op, bool ok);
void reply_unreachable(void);
bool reply_dictating(void);
// With the keyboard on the screen, on watches with a touchscreen
bool reply_can_type(void);
void reply_type(int32_t chat, int32_t answer_to);
bool reply_typing_forgotten(void);  // it is open, but nobody has typed for minutes
void reply_deinit(void);
