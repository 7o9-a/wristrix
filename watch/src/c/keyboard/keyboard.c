/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#include "pebble-keyboard.h"
#include "kb_layout.h"
#include "kb_platform.h"
#include "kb_text.h"
#include "kb_words.h"

#if KB_SUPPORTED

// Keys commit on lift-off (slide to correct), except delete, which fires on touch-down and
// repeats while held. A drag across 2+ other letters is a swipe word instead; a drag along the
// space bar or the text moves the cursor.

#define KB_WRAP_CAP          24
#define KB_REPEAT_DELAY_MS   450
#define KB_REPEAT_MS         90
#define KB_WORD_DELETE_AFTER 12 // repeats (about 1.5 s with the delay) before delete takes words
#define KB_DOUBLE_TAP_MS     400
#define KB_BUTTON_HOLD_MS    400
#define KB_BUTTON_WORD_MS    180
#define KB_SLIDE_HOLD        3
#define KB_SPACE_DRAG_START  6
#define KB_FIELD_DRAG_START  6
#define KB_SPACE_DRAG_STEP   7
#define KB_SWIPE_OTHER_KEYS  2
#define KB_SWIPE_KEYS_MAX    41 // the word engine reads up to 40
#define KB_SWIPE_SAMPLE_PX   4
#define KB_SWIPE_PTS         64
#define KB_TRAIL_POINTS      10
#define KB_SUGGESTIONS       3

#define KB_MIN(a, b) (((a) < (b)) ? (a) : (b))
#define KB_MAX(a, b) (((a) > (b)) ? (a) : (b))

typedef enum {
  KbStripWords, // completions for the word being typed
  KbStripUndo,  // slot 0 holds the word autocorrect replaced
  KbStripSwipe  // best swiped word plus alternatives
} KbStripMode;

static const char *const KB_ALPHA[3] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
static const char *const KB_SYMBOLS[3] = {"1234567890", "-/:;()$&@", ".,?!'\"+"};
// Wristrix: the umlauts are one byte each here (Latin-1), and UTF-8 in the text and on the keys
static const char *const KB_ALPHA_DE[3] = {"qwertzuiop", "asdfghjkl", "yxcvbnm"};
static const char *const KB_SYMBOLS_DE[3] = {"1234567890", "-/:;()$&@", "\xe4\xf6\xfc\xdf?!\""};
static const char *const KB_SYMBOLS_2[3] = {"[]{}#%^*+=", "_\\|~<>`;:", ".,?!'\"@"};

// The keyboard is a layer of the app's window, the whole of the window's bounds so that the key
// preview and the swipe trail can reach above the keys. A keyboard window is a full one in a
// window of its own, which it closes on a submit; window is NULL otherwise.
struct KeyboardLayer {
  Window *window;
  Layer *layer;
  Layer *moon; // Round: the space bar, a child that clips its circle to the cap
  bool full;   // the whole window, with the title; an overlay otherwise
  int16_t top; // of what the keyboard draws: 0 when full
  KbLayout layout;
  KeyboardConfig config;
  GColor accent;
  char placeholder[24];
  char title[24];
  char send_label[8];

  char *draft;
  size_t capacity; // with the NUL
  uint16_t cursor;
  uint16_t line_start[KB_WRAP_CAP];
  uint8_t line_count;
  uint8_t first_line;
  uint8_t visible_lines;

  bool symbols;
  bool shift;
  bool caps_lock;
  bool shift_recent; // a second tap on shift now is caps lock
  bool subscribed;   // the window is subscribed to touch
  bool finished;     // takes no more input
  bool destroyed;    // by the app, from a callback: freed once busy is back to 0
  uint8_t busy;      // the keyboard's own handlers under way, which may call the app
  AppTimer *shift_timer;
  AppTimer *repeat_timer;
  AppTimer *button_timer; // Up or Down held: steps a word at a time
  int8_t button_dir;

  bool touch_owned; // the touch under way landed on the keyboard
  bool press_active;
  KbHit pressed;
  uint8_t repeats;   // delete repeats so far in this press
  bool dragging;     // a drag along the space bar or in the field
  bool field_scroll; // the drag in the field scrolls it instead of moving the cursor
  int drag_anchor;   // space bar: finger x; text field: finger y
  GPoint last_point;

  bool words_ready;
  KbStripMode strip_mode;
  char sugg[KB_SUGGESTIONS][KB_WORD_MAX];
  // What a tap on the strip replaces in Undo / Swipe mode (Words mode finds the word itself)
  uint16_t rep_start;
  uint16_t rep_len;
  int skip_ac_start;
  int auto_sp; // cursor position right after an automatic space, if untouched since

  bool swiping;
  uint8_t swipe_others;
  char swipe_keys[KB_SWIPE_KEYS_MAX];
  uint8_t swipe_x[KB_SWIPE_PTS];
  uint8_t swipe_y[KB_SWIPE_PTS];
  uint8_t swipe_pts;
  GPoint trail[KB_TRAIL_POINTS];
  uint8_t trail_count;
};

typedef KeyboardLayer Keyboard;

static void prv_free(Keyboard *k);

// The app may destroy the keyboard from any of its callbacks, and those run deep inside the
// keyboard's handling of a touch, a button or a timer: the keyboard is then freed when that
// handling returns.
static void prv_enter(Keyboard *k) {
  k->busy++;
}

static void prv_leave(Keyboard *k) {
  if (--k->busy == 0 && k->destroyed) {
    prv_free(k);
  }
}

static void prv_destroy(Keyboard *k) {
  k->finished = true;
  k->config.on_submit = NULL;
  k->config.on_cancel = NULL;
  k->config.on_change = NULL;
  k->config.on_resize = NULL;
  if (k->busy) {
    k->destroyed = true;
    layer_remove_from_parent(k->layer); // whose window may be destroyed first
  } else {
    prv_free(k);
  }
}

static void prv_dirty(Keyboard *k) {
  if (k->layer) {
    layer_mark_dirty(k->layer);
  }
}

// ---------------------------------------------------------------------------------------------
// Text, in a field of wrapped lines

static GFont prv_text_font(void) {
  return fonts_get_system_font(FONT_KEY_GOTHIC_18);
}

static int prv_text_next_char(const char *text, int pos) {
  return (int)kb_text_next_char(text, (size_t)pos);
}

// Width of text[from, to). The text is cut with a temporary NUL instead of copied.
static int prv_span_width(char *text, int from, int to) {
  if (to <= from) {
    return 0;
  }
  char saved = text[to];
  text[to] = '\0';
  GSize size =
      graphics_text_layout_get_content_size(text + from, prv_text_font(), GRect(0, 0, 2000, 24),
                                            GTextOverflowModeFill, GTextAlignmentLeft);
  text[to] = saved;
  return size.w;
}

// Start of the line after the one starting at start: breaks after the last word that fits, at a
// newline, or inside a word that is wider than the line.
static int prv_line_next(char *text, int start, int width, int len) {
  int pos = start;
  while (pos < len) {
    while (pos < len && text[pos] == ' ') {
      pos++; // spaces may hang past the edge
    }
    if (pos >= len) {
      return len;
    }
    if (text[pos] == '\n') {
      return pos + 1;
    }
    int word_end = pos;
    while (word_end < len && text[word_end] != ' ' && text[word_end] != '\n') {
      word_end++;
    }
    if (prv_span_width(text, start, word_end) > width) {
      if (pos > start) {
        return pos;
      }
      int end = start;
      int next = prv_text_next_char(text, end);
      while (next <= word_end && prv_span_width(text, start, next) <= width) {
        end = next;
        next = prv_text_next_char(text, end);
      }
      return end > start ? end : prv_text_next_char(text, start);
    }
    pos = word_end;
  }
  return len;
}

static int prv_text_width(const Keyboard *k) {
  return KB_MAX(20, k->layout.field_w - 16);
}

static void prv_wrap(Keyboard *k) {
  int len = (int)strlen(k->draft);
  int width = prv_text_width(k);
  int count = 1;
  int start = 0;
  k->line_start[0] = 0;
  while (count < KB_WRAP_CAP) {
    int next = prv_line_next(k->draft, start, width, len);
    // A trailing newline leaves one more (empty) line to type on
    if (next <= start || (next >= len && k->draft[next - 1] != '\n')) {
      break;
    }
    k->line_start[count++] = (uint16_t)next;
    start = next;
  }
  k->line_count = (uint8_t)count;
}

static int prv_line_of(const Keyboard *k, int pos) {
  int line = 0;
  while (line + 1 < k->line_count && k->line_start[line + 1] <= pos) {
    line++;
  }
  return line;
}

// End of the text drawn on a line (its newline is not drawn)
static int prv_line_end(const Keyboard *k, int line) {
  if (line + 1 >= k->line_count) {
    return (int)strlen(k->draft);
  }
  int end = k->line_start[line + 1];
  return k->draft[end - 1] == '\n' ? end - 1 : end;
}

// Keeps the cursor line inside the field and sizes the field to the text
static void prv_update_cursor_view(Keyboard *k) {
  int visible = KB_MAX(1, KB_MIN((int)k->line_count, (int)k->layout.field_max_lines));
  int line = prv_line_of(k, k->cursor);
  int first = KB_MIN((int)k->first_line, k->line_count - visible);
  if (line < first) {
    first = line;
  } else if (line >= first + visible) {
    first = line - visible + 1;
  }
  k->first_line = (uint8_t)first;
  k->visible_lines = (uint8_t)visible;
  int top = k->full ? 0 : kb_layout_top(&k->layout, visible);
  if (top != k->top) {
    k->top = (int16_t)top;
    if (k->layer && k->config.on_resize) { // not while it is being created
      k->config.on_resize(k->top, k->config.context);
    }
  }
}

static void prv_update_auto_shift(Keyboard *k) {
  if (k->symbols || k->caps_lock || k->config.no_auto_shift) {
    return;
  }
  k->shift = kb_text_sentence_start(k->draft, k->cursor);
}

static void prv_changed(Keyboard *k) {
  if (k->config.on_change) {
    k->config.on_change(k->draft, k->config.context);
  }
}

// ---------------------------------------------------------------------------------------------
// Word suggestions and autocorrect

static void prv_clear_strip(Keyboard *k) {
  memset(k->sugg, 0, sizeof(k->sugg));
}

// Copies the word draft[start, cursor) to typed, and its lowercase form to lower
static void prv_copy_word(const Keyboard *k, size_t start, char *typed, char *lower) {
  size_t length = k->cursor - start;
  memcpy(typed, k->draft + start, length);
  typed[length] = '\0';
  for (size_t i = 0; i <= length; i++) {
    lower[i] = (typed[i] >= 'A' && typed[i] <= 'Z') ? (char)(typed[i] - 'A' + 'a') : typed[i];
  }
}

static void prv_copy_cstr(char *dest, size_t size, const char *src) {
  if (size == 0) {
    return;
  }
  strncpy(dest, src ? src : "", size - 1);
  dest[size - 1] = '\0';
}

// Completions for the word being typed
static void prv_refresh_strip(Keyboard *k) {
  prv_clear_strip(k);
  size_t start;
  if (!k->words_ready || !kb_text_word_before_cursor(k->draft, k->cursor, &start)) {
    return;
  }
  char typed[KB_WORD_MAX];
  char prefix[KB_WORD_MAX];
  prv_copy_word(k, start, typed, prefix);
  char found[KB_SUGGESTIONS][KB_WORD_MAX];
  int count = kb_words_complete(prefix, found, KB_SUGGESTIONS);
  for (int i = 0; i < count && i < KB_SUGGESTIONS; i++) {
    prv_copy_cstr(k->sugg[i], KB_WORD_MAX, found[i]);
    kb_text_match_case(typed, k->sugg[i]);
  }
}

// The text changed in a way that is not an autocorrect or a swipe
static void prv_layout_changed(Keyboard *k) {
  prv_wrap(k);
  prv_update_cursor_view(k);
  prv_update_auto_shift(k);
  prv_dirty(k);
}

static void prv_edited(Keyboard *k) {
  k->auto_sp = -1;
  k->strip_mode = KbStripWords;
  prv_layout_changed(k);
  prv_changed(k);
}

static void prv_draft_changed(Keyboard *k) {
  prv_edited(k);
  prv_refresh_strip(k);
}

// The cursor moved without an edit. The strip is refreshed once the finger lifts.
static void prv_cursor_moved(Keyboard *k) {
  k->auto_sp = -1;
  k->skip_ac_start = -1;
  k->strip_mode = KbStripWords;
  prv_clear_strip(k);
  prv_update_cursor_view(k);
  prv_update_auto_shift(k);
  prv_dirty(k);
}

static void prv_set_text(Keyboard *k, const char *text) {
  prv_copy_cstr(k->draft, k->capacity, text);
  // Not through the middle of a UTF-8 character
  size_t len = strlen(k->draft);
  while (len > 0 && ((unsigned char)k->draft[len] & 0xc0) == 0x80) {
    len--;
  }
  k->draft[len] = '\0';
  k->cursor = (uint16_t)len;
}

// Replaces draft[start, start + old_len) with text; false (draft untouched) when it would not fit
static bool prv_replace(Keyboard *k, size_t start, size_t old_len, const char *text) {
  if (!kb_text_replace(k->draft, k->capacity, start, old_len, text)) {
    vibes_short_pulse();
    return false;
  }
  return true;
}

static bool prv_insert(Keyboard *k, const char *text) {
  if (!prv_replace(k, k->cursor, 0, text)) {
    return false;
  }
  k->cursor = (uint16_t)(k->cursor + strlen(text));
  return true;
}

// Punctuation typed right after an automatic space takes the space back
static void prv_take_back_space(Keyboard *k, char ch) {
  int pos = k->cursor;
  if (pos > 0 && pos == k->auto_sp && k->draft[pos - 1] == ' ' && strchr(".,!?;:)'\"", ch) &&
      prv_replace(k, (size_t)(pos - 1), 1, "")) {
    k->cursor = (uint16_t)(pos - 1);
    k->skip_ac_start = k->rep_start; // the word before it was entered on purpose
  }
}

// Wristrix: a character as UTF-8
static void prv_utf8(char ch, char out[3]) {
  const uint8_t c = (uint8_t)ch;
  out[0] = c < 0x80 ? ch : (char)(0xc0 | c >> 6);
  out[1] = c < 0x80 ? '\0' : (char)(0x80 | (c & 0x3f));
  out[2] = '\0';
}

static void prv_type_char(Keyboard *k, char ch) {
  prv_take_back_space(k, ch);
  if (!k->symbols && k->shift && ch >= 'a' && ch <= 'z') {
    ch = (char)(ch - 'a' + 'A');
  }
  char text[3];
  prv_utf8(ch, text);
  prv_insert(k, text);
  if ((uint8_t)ch >= 0x80) {
    k->symbols = false; // Wristrix: back to the letters, as the word goes on
  }
  if (!k->caps_lock && !k->symbols) {
    k->shift = false;
  }
  prv_draft_changed(k);
}

// Corrects the word before the cursor (case kept: Teh -> The, TEH -> THE, i'm -> I'm). Returns
// true when the text changed; the original goes in the first strip slot, where a tap undoes the
// correction.
static bool prv_autocorrect_word(Keyboard *k, size_t start) {
  char typed[KB_WORD_MAX];
  char lower[KB_WORD_MAX];
  char fixed[KB_WORD_MAX];
  prv_copy_word(k, start, typed, lower);
  if (k->words_ready && kb_words_correct(lower, fixed, sizeof(fixed))) {
    kb_text_match_case(typed, fixed);
  } else {
    prv_copy_cstr(fixed, sizeof(fixed), typed);
  }
  kb_text_capitalise_i(fixed);
  size_t length = k->cursor - start;
  if (strcmp(fixed, typed) == 0 || !prv_replace(k, start, length, fixed)) {
    return false;
  }
  prv_clear_strip(k);
  prv_copy_cstr(k->sugg[0], KB_WORD_MAX, typed);
  k->rep_start = (uint16_t)start;
  k->rep_len = (uint16_t)strlen(fixed);
  k->cursor = (uint16_t)(start + k->rep_len);
  return true;
}

// Types a character that ends a word, autocorrecting that word first
static void prv_type_terminator(Keyboard *k, char ch) {
  if (ch == ' ' && kb_text_double_space(k->draft, k->capacity, k->cursor)) {
    k->cursor++;
    prv_draft_changed(k);
    return;
  }
  prv_take_back_space(k, ch);
  size_t start;
  bool corrected = k->words_ready && kb_text_word_before_cursor(k->draft, k->cursor, &start) &&
                   (int)start != k->skip_ac_start && prv_autocorrect_word(k, start);
  k->skip_ac_start = -1;
  char text[2] = {ch, '\0'};
  prv_insert(k, text);
  prv_edited(k);
  if (corrected) {
    k->strip_mode = KbStripUndo; // backspace undoes it as well
  } else {
    prv_refresh_strip(k);
  }
}

// Puts a space after the word just entered (or steps over the one already there)
static void prv_auto_space(Keyboard *k) {
  if (k->draft[k->cursor] == ' ') {
    k->cursor++;
  } else {
    prv_insert(k, " ");
  }
}

// Tap on a strip slot: replace the word (or the swiped word) and add a space. In Undo mode slot 0
// puts the original word back and leaves the text after it.
static void prv_apply_suggestion(Keyboard *k, int slot) {
  if (!k->sugg[slot][0] || (k->strip_mode == KbStripUndo && slot > 0)) {
    return;
  }
  size_t start;
  size_t old_len;
  if (k->strip_mode != KbStripWords) {
    start = k->rep_start;
    old_len = k->rep_len;
  } else if (kb_text_word_before_cursor(k->draft, k->cursor, &start)) {
    old_len = k->cursor - start;
  } else {
    return;
  }
  if (!prv_replace(k, start, old_len, k->sugg[slot])) {
    return;
  }
  size_t end = start + strlen(k->sugg[slot]);
  bool undo = k->strip_mode == KbStripUndo;
  if (undo) {
    k->cursor = (uint16_t)(k->cursor + end - (start + old_len));
    k->skip_ac_start = (int)start; // do not correct this word again
  } else {
    k->cursor = (uint16_t)end;
    prv_auto_space(k);
    k->rep_start = (uint16_t)start;
  }
  prv_draft_changed(k);
  if (!undo) {
    k->auto_sp = k->cursor;
  }
}

// Deletes one whole character, including multi-byte UTF-8. Right after an autocorrect it first
// puts the original word back.
static void prv_delete(Keyboard *k) {
  if (k->strip_mode == KbStripUndo) {
    prv_apply_suggestion(k, 0);
  }
  if (k->cursor == 0) {
    return;
  }
  // Right after a swipe: the whole word and its space
  size_t start =
      k->strip_mode == KbStripSwipe ? k->rep_start : kb_text_prev_char(k->draft, k->cursor);
  prv_replace(k, start, k->cursor - start, "");
  k->cursor = (uint16_t)start;
  prv_draft_changed(k);
}

// Held long enough, delete takes whole words (back to the start of the previous one)
static void prv_delete_word(Keyboard *k) {
  size_t start = k->cursor;
  while (start > 0 && k->draft[start - 1] == ' ') {
    start--;
  }
  while (start > 0 && k->draft[start - 1] != ' ') {
    start--;
  }
  prv_replace(k, start, k->cursor - start, "");
  k->cursor = (uint16_t)start;
  prv_draft_changed(k);
}

// Inserts the best swiped word (a space first when the text before it needs one, and one after
// it) and offers the alternatives in the strip.
static void prv_commit_swipe(Keyboard *k) {
  char found[KB_SUGGESTIONS][KB_WORD_MAX];
  int count = k->words_ready ? kb_words_swipe(k->swipe_keys, k->swipe_x, k->swipe_y, k->swipe_pts,
                                              found, KB_SUGGESTIONS)
                             : 0;
  if (count <= 0) {
    vibes_short_pulse();
    return;
  }
  const char *style = k->caps_lock ? "AA" : (k->shift && !k->symbols) ? "A" : "a";
  for (int i = 0; i < count && i < KB_SUGGESTIONS; i++) {
    kb_text_match_case(style, found[i]);
    kb_text_capitalise_i(found[i]);
  }
  char previous = k->cursor > 0 ? k->draft[k->cursor - 1] : ' ';
  if (previous != ' ' && previous != '\n' && previous != '(' && !prv_insert(k, " ")) {
    return;
  }
  k->rep_start = k->cursor;
  k->rep_len = (uint16_t)strlen(found[0]);
  if (!prv_insert(k, found[0])) {
    return;
  }
  prv_auto_space(k);
  if (!k->caps_lock) {
    k->shift = false;
  }
  prv_edited(k);
  k->auto_sp = k->cursor;
  k->strip_mode = KbStripSwipe;
  prv_clear_strip(k);
  for (int i = 0; i < count && i < KB_SUGGESTIONS; i++) {
    prv_copy_cstr(k->sugg[i], KB_WORD_MAX, found[i]);
  }
}

// ---------------------------------------------------------------------------------------------
// Keys

static const char *const *prv_rows(const Keyboard *k) {
  if (!k->symbols) {
    return k->config.german ? KB_ALPHA_DE : KB_ALPHA;
  }
  return k->shift ? KB_SYMBOLS_2 : k->config.german ? KB_SYMBOLS_DE : KB_SYMBOLS;
}

// The character a key types, or 0 for a key that is not one
static char prv_key_char(const Keyboard *k, const KbKey *key, int row) {
  if (key->kind != KbKindChar) {
    return '\0';
  }
  return key->index >= 0 ? prv_rows(k)[row][key->index] : key->fixed;
}

static const KbKey *prv_hit_key(const Keyboard *k, KbHit hit) {
  return hit.target == KbTargetKey ? kb_layout_key(&k->layout, hit.row, hit.index) : NULL;
}

static bool prv_hit_equal(KbHit a, KbHit b) {
  return a.target == b.target && a.row == b.row && a.index == b.index;
}

static bool prv_hit_is(const Keyboard *k, KbHit hit, KbKind kind) {
  const KbKey *key = prv_hit_key(k, hit);
  return key && key->kind == kind;
}

static bool prv_is_swipe_letter(const Keyboard *k, KbHit hit) {
  const KbKey *key = prv_hit_key(k, hit);
  if (!key || k->symbols) {
    return false;
  }
  char ch = prv_key_char(k, key, hit.row);
  return ch >= 'a' && ch <= 'z';
}

static void prv_cancel_timer(AppTimer **timer) {
  if (*timer) {
    app_timer_cancel(*timer);
    *timer = NULL;
  }
}

static void prv_reset_press(Keyboard *k) {
  prv_cancel_timer(&k->repeat_timer);
  k->repeats = 0;
  k->press_active = false;
  k->pressed = (KbHit){KbTargetNone, -1, -1};
  k->swiping = false;
  k->swipe_others = 0;
  k->swipe_keys[0] = '\0';
  k->swipe_pts = 0;
  k->trail_count = 0;
  k->dragging = false;
  k->field_scroll = false;
}

static void prv_repeat_callback(void *context) {
  Keyboard *k = context;
  k->repeat_timer = NULL;
  if (!k->press_active || !prv_hit_is(k, k->pressed, KbKindDelete) || k->cursor == 0) {
    return;
  }
  prv_enter(k);
  if (++k->repeats > KB_WORD_DELETE_AFTER) {
    prv_delete_word(k);
  } else {
    prv_delete(k);
  }
  k->repeat_timer = app_timer_register(KB_REPEAT_MS, prv_repeat_callback, k);
  prv_leave(k);
}

static void prv_shift_expired(void *context) {
  Keyboard *k = context;
  k->shift_timer = NULL;
  k->shift_recent = false;
}

// The text was taken: a keyboard window closes, and a layer is the app's to close or clear
static void prv_finish(Keyboard *k) {
#if KB_WINDOW
  if (k->window && !k->destroyed) {
    k->finished = true;
    kb_window_remove(k->window);
  }
#else
  (void)k;
#endif
}

static void prv_send(Keyboard *k) {
  char *text = kb_alloc(k->capacity);
  if (!text) {
    return;
  }
  prv_copy_cstr(text, k->capacity, k->draft);
  kb_text_trim_end(text);
  if (!text[0]) {
    vibes_short_pulse();
  } else if (!k->config.on_submit || k->config.on_submit(text, k->config.context)) {
    prv_finish(k);
  }
  kb_free(text);
}

static void prv_activate(Keyboard *k, KbHit hit) {
  if (hit.target == KbTargetSuggestion) {
    prv_apply_suggestion(k, hit.index);
    return;
  }
  const KbKey *key = prv_hit_key(k, hit);
  if (!key) {
    return;
  }
  switch ((KbKind)key->kind) {
    case KbKindChar: {
      char ch = prv_key_char(k, key, hit.row);
      if (kb_text_is_terminator(ch)) {
        prv_type_terminator(k, ch);
      } else {
        prv_type_char(k, ch);
      }
      return;
    }
    case KbKindSpace:
      prv_type_terminator(k, ' ');
      return;
    case KbKindShift:
      if (k->symbols) {
        k->shift = !k->shift; // the second symbols page
      } else if (k->caps_lock) {
        k->caps_lock = false;
        k->shift = false;
      } else if (k->shift && k->shift_recent) {
        k->caps_lock = true; // double-tap shift = caps lock
      } else {
        k->shift = !k->shift;
      }
      prv_cancel_timer(&k->shift_timer);
      k->shift_recent = true;
      k->shift_timer = app_timer_register(KB_DOUBLE_TAP_MS, prv_shift_expired, k);
      prv_dirty(k);
      return;
    case KbKindSymbols:
      k->symbols = !k->symbols;
      k->shift = false;
      k->caps_lock = false;
      prv_update_auto_shift(k);
      prv_dirty(k);
      return;
    case KbKindSend:
      prv_send(k);
      return;
    case KbKindDelete:
      return;
  }
}

// ---------------------------------------------------------------------------------------------
// Drawing

static GRect prv_grect(KbRect r) {
  return GRect(r.x, r.y, r.w, r.h);
}

static void prv_draw_key(Keyboard *k, GContext *ctx, GRect rect, const char *label, bool pressed,
                         bool special, bool accent) {
  GColor fill = (pressed || accent) ? k->accent : special ? GColorLightGray : GColorWhite;
  GColor text = (pressed || accent) ? GColorWhite : GColorBlack;
  if (pressed && accent) {
    fill = GColorPictonBlue;
  }
  graphics_context_set_fill_color(ctx, fill);
  graphics_fill_rect(ctx, rect, 3, GCornersAll);
  graphics_context_set_text_color(ctx, text);
  bool word = strlen(label) > 1 && (uint8_t)label[0] < 0x80;
  GFont font = fonts_get_system_font(word ? FONT_KEY_GOTHIC_14_BOLD : FONT_KEY_GOTHIC_18_BOLD);
  int text_y = rect.origin.y + (word ? 2 : -2);
  graphics_draw_text(ctx, label, font, GRect(rect.origin.x, text_y, rect.size.w, rect.size.h),
                     GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

// The space bar: the screen's circle, antialiased, in a layer that clips it to its flat top
static void prv_draw_moon(Layer *layer, GContext *ctx) {
  Keyboard *k = *(Keyboard **)layer_get_data(layer);
  const KbLayout *l = &k->layout;
  KbHit space = {KbTargetKey, 4, 0};
  bool pressed = k->press_active && prv_hit_equal(space, k->pressed);
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_fill_color(ctx, pressed ? k->accent : GColorWhite);
  graphics_fill_circle(ctx, GPoint(l->moon_cx, l->moon_cy), l->moon_r);
  // Centred in the depth of the cap
  graphics_context_set_text_color(ctx, pressed ? GColorWhite : GColorDarkGray);
  graphics_draw_text(
      ctx, k->config.german ? "Leer" : "space", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
      GRect(l->moon_cx - l->moon_rx, l->moon_top + l->moon_ry / 2 - 11, l->moon_rx * 2, 16),
      GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

// Shift is a drawn up arrow: outline when off, filled when on, with a bar underneath for caps
// lock. Fonts can't be relied on for an arrow glyph.
static void prv_draw_shift_arrow(GContext *ctx, GRect rect, GColor color, bool filled, bool caps) {
  int cx = rect.origin.x + rect.size.w / 2;
  int size = KB_MIN(rect.size.w - 4, rect.size.h - 6);
  int half = KB_MAX(3, size / 2);
  int top = rect.origin.y + (rect.size.h - size) / 2 - (caps ? 1 : 0);
  int mid = top + half;
  int stem_w = KB_MAX(2, half / 2);
  int bottom = top + size - (caps ? 2 : 0);
  GPoint points[7] = {
    {cx, top},
    {cx + half, mid},
    {cx + stem_w, mid},
    {cx + stem_w, bottom},
    {cx - stem_w, bottom},
    {cx - stem_w, mid},
    {cx - half, mid}
  };
  GPathInfo info = {7, points};
  GPath *path = gpath_create(&info);
  if (!path) {
    return;
  }
  graphics_context_set_fill_color(ctx, color);
  graphics_context_set_stroke_color(ctx, color);
  if (filled) {
    gpath_draw_filled(ctx, path);
  }
  gpath_draw_outline(ctx, path);
  gpath_destroy(path);
  if (caps) {
    graphics_fill_rect(ctx, GRect(cx - half + 1, bottom + 2, (half * 2) - 1, 2), 0, GCornerNone);
  }
}

static void prv_key_label(const Keyboard *k, const KbKey *key, int row, char *buffer, size_t size) {
  switch ((KbKind)key->kind) {
    case KbKindChar:
      buffer[0] = prv_key_char(k, key, row);
      if (!k->symbols && k->shift && buffer[0] >= 'a' && buffer[0] <= 'z') {
        buffer[0] = (char)(buffer[0] - 'a' + 'A');
      }
      prv_utf8(buffer[0], buffer);
      return;
    case KbKindShift:
      prv_copy_cstr(buffer, size, k->symbols ? (k->shift ? "123" : "#+=") : "");
      return;
    case KbKindDelete:
      prv_copy_cstr(buffer, size, "del");
      return;
    case KbKindSymbols:
      prv_copy_cstr(buffer, size, k->symbols ? "ABC" : "123");
      return;
    case KbKindSend:
      prv_copy_cstr(buffer, size, k->send_label);
      return;
    case KbKindSpace:
      break;
  }
  buffer[0] = '\0';
}

// Big preview of the key under your finger, drawn well above it so the finger doesn't hide it: a
// rounded square with a tapered tail pointing down toward the key. It follows the finger while
// sliding.
#define KB_PREVIEW_W    36
#define KB_PREVIEW_H    40
#define KB_PREVIEW_GAP  48
#define KB_PREVIEW_TAIL 12

static void prv_draw_key_preview(Keyboard *k, GContext *ctx, GRect key_rect, char ch) {
  char label[3];
  prv_utf8(!k->symbols && k->shift && ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch, label);
  int key_cx = key_rect.origin.x + key_rect.size.w / 2;
  int head_bottom = key_rect.origin.y - KB_PREVIEW_GAP;
  int head_top = KB_MAX(2, head_bottom - KB_PREVIEW_H);
  head_bottom = head_top + KB_PREVIEW_H;

  // Keep the bubble on screen, and inside the circle on a round one
  int span_x = 2;
  int span_w = k->layout.width - 4;
  if (k->layout.round) {
    kb_layout_chord(k->layout.width, k->layout.height, head_top, head_bottom, 2, &span_x, &span_w);
  }
  int head_x = key_cx - KB_PREVIEW_W / 2;
  head_x = KB_MAX(span_x, KB_MIN(head_x, span_x + span_w - KB_PREVIEW_W));
  GRect head = GRect(head_x, head_top, KB_PREVIEW_W, KB_PREVIEW_H);

  // Tail: tapers from the bottom of the square toward the pressed key
  int tail_cx = KB_MAX(head.origin.x + 8, KB_MIN(key_cx, head.origin.x + KB_PREVIEW_W - 8));
  GPoint tail_points[3] = {
    {tail_cx - 9, head_bottom - 2},
    {tail_cx + 9, head_bottom - 2},
    {tail_cx, head_bottom + KB_PREVIEW_TAIL}
  };
  GPathInfo tail_info = {3, tail_points};
  GPath *tail = gpath_create(&tail_info);

  // Outline in the keyboard's dark grey, then the white key face
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, grect_inset(head, GEdgeInsets(-2)), 8, GCornersAll);
  if (tail) {
    graphics_context_set_stroke_color(ctx, GColorBlack);
    graphics_context_set_stroke_width(ctx, 3);
    gpath_draw_outline(ctx, tail);
    graphics_context_set_stroke_width(ctx, 1);
  }
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, head, 6, GCornersAll);
  if (tail) {
    gpath_draw_filled(ctx, tail);
    gpath_destroy(tail);
  }
  // Accent bar ties it to the pressed-key colour
  graphics_context_set_fill_color(ctx, k->accent);
  graphics_fill_rect(ctx,
                     GRect(head.origin.x + 6, head.origin.y + head.size.h - 5, head.size.w - 12, 2),
                     0, GCornerNone);

  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, label, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
                     GRect(head.origin.x, head.origin.y + 1, head.size.w, head.size.h - 6),
                     GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

static int prv_measure(Keyboard *k, int from, int to) {
  return prv_span_width(k->draft, from, to);
}

// Small arrows in the field's corner where there is more text than shows
static void prv_draw_more(GContext *ctx, GRect field, bool up, bool down, GColor color) {
  int x = field.origin.x + field.size.w - 12;
  graphics_context_set_fill_color(ctx, color);
  if (up) {
    int y = field.origin.y + 5;
    GPoint points[3] = {{x, y + 4}, {x + 8, y + 4}, {x + 4, y}};
    GPathInfo info = {3, points};
    GPath *path = gpath_create(&info);
    if (path) {
      gpath_draw_filled(ctx, path);
      gpath_destroy(path);
    }
  }
  if (down) {
    int y = field.origin.y + field.size.h - 9;
    GPoint points[3] = {{x, y}, {x + 8, y}, {x + 4, y + 4}};
    GPathInfo info = {3, points};
    GPath *path = gpath_create(&info);
    if (path) {
      gpath_draw_filled(ctx, path);
      gpath_destroy(path);
    }
  }
}

// Text field: the visible lines of the text and the cursor
static void prv_draw_field(Keyboard *k, GContext *ctx) {
  GRect field = prv_grect(kb_layout_field(&k->layout, k->visible_lines));
  int radius = (KB_LINE_H / 2) + KB_FIELD_PAD;
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, field, radius, GCornersAll);
  graphics_context_set_stroke_color(ctx, k->accent);
  graphics_draw_round_rect(ctx, field, radius);
  GFont font = prv_text_font();
  int text_x = field.origin.x + 8;
  int text_w = field.size.w - 16;
  if (!k->draft[0]) {
    graphics_context_set_text_color(ctx, GColorDarkGray);
    graphics_draw_text(ctx, k->placeholder, font,
                       GRect(text_x, field.origin.y + KB_FIELD_PAD - 3, text_w, KB_LINE_H + 4),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  } else {
    graphics_context_set_text_color(ctx, GColorBlack);
    for (int row = 0; row < k->visible_lines && k->first_line + row < k->line_count; row++) {
      int line = k->first_line + row;
      int start = k->line_start[line];
      int end = prv_line_end(k, line);
      if (end <= start) {
        continue;
      }
      char saved = k->draft[end];
      k->draft[end] = '\0'; // draw just this line
      graphics_draw_text(ctx, k->draft + start, font,
                         GRect(text_x, field.origin.y + KB_FIELD_PAD - 3 + (row * KB_LINE_H),
                               text_w + 8, KB_LINE_H + 4),
                         GTextOverflowModeFill, GTextAlignmentLeft, NULL);
      k->draft[end] = saved;
    }
  }
  int cursor_line = prv_line_of(k, k->cursor);
  int cursor_row = cursor_line - k->first_line;
  if (cursor_row >= 0 && cursor_row < k->visible_lines) {
    int cursor_x =
        text_x + KB_MIN(text_w, prv_measure(k, k->line_start[cursor_line], k->cursor) + 1);
    graphics_context_set_fill_color(ctx, k->accent);
    graphics_fill_rect(ctx,
                       GRect(cursor_x, field.origin.y + KB_FIELD_PAD + (cursor_row * KB_LINE_H) + 2,
                             2, KB_LINE_H - 4),
                       0, GCornerNone);
  }
  prv_draw_more(ctx, field, k->first_line > 0, k->first_line + k->visible_lines < k->line_count,
                k->accent);
}

// Three suggestion slots between the field and the keys. An accent first slot marks the
// autocorrect undo (original word) or the swiped word.
static void prv_draw_strip(Keyboard *k, GContext *ctx) {
  for (int slot = 0; slot < KB_SUGGESTIONS; slot++) {
    if (k->sugg[slot][0]) {
      bool pressed =
          k->press_active && k->pressed.target == KbTargetSuggestion && k->pressed.index == slot;
      prv_draw_key(k, ctx, prv_grect(kb_layout_strip_slot(&k->layout, slot)), k->sugg[slot],
                   pressed, false, slot == 0 && k->strip_mode != KbStripWords);
    }
  }
}

// Fading trail of a swipe: thin and pale where it started, thick near the finger
static void prv_draw_trail(Keyboard *k, GContext *ctx) {
  for (int i = 1; i < k->trail_count; i++) {
    graphics_context_set_stroke_color(ctx,
                                      i * 2 > k->trail_count ? k->accent : GColorVividCerulean);
    graphics_context_set_stroke_width(ctx, 2 + (i * 3) / k->trail_count);
    graphics_draw_line(ctx, k->trail[i - 1], k->trail[i]);
  }
  graphics_context_set_stroke_width(ctx, 1);
}

static void prv_draw(Layer *layer, GContext *ctx) {
  Keyboard *k = *(Keyboard **)layer_get_data(layer);
  GRect bounds = layer_get_bounds(layer);
  // From the top of the keyboard down: above an overlay is the app's
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_rect(ctx, GRect(0, k->top, bounds.size.w, bounds.size.h - k->top), 0, GCornerNone);

  if (k->title[0]) {
    int title_x = 0;
    int title_w = bounds.size.w;
    if (k->layout.round) {
      kb_layout_chord(bounds.size.w, bounds.size.h, k->layout.title_y, k->layout.title_y + 22, 4,
                      &title_x, &title_w);
    }
    graphics_context_set_text_color(ctx, GColorLightGray);
    graphics_draw_text(ctx, k->title, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(title_x, k->layout.title_y, title_w, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  }
  prv_draw_field(k, ctx);
  prv_draw_strip(k, ctx);

  char label[8];
  for (int r = 0; r < k->layout.row_count; r++) {
    const KbRow *row = &k->layout.rows[r];
    for (int i = 0; i < row->count; i++) {
      const KbKey *key = &row->keys[i];
      KbHit here = {KbTargetKey, (int8_t)r, (int8_t)i};
      bool pressed = k->press_active && prv_hit_equal(here, k->pressed);
      if (key->kind == KbKindSpace && k->layout.round) {
        continue; // its own layer
      }
      bool special = key->kind != KbKindChar && key->kind != KbKindSpace;
      bool accent = key->kind == KbKindSend ||
                    (key->kind == KbKindShift && !k->symbols && (k->shift || k->caps_lock));
      GRect rect = prv_grect(key->rect);
      if (key->kind == KbKindShift && !k->symbols) {
        prv_draw_key(k, ctx, rect, "", pressed, special, accent);
        prv_draw_shift_arrow(ctx, rect, (pressed || accent) ? GColorWhite : GColorBlack,
                             k->shift || k->caps_lock, k->caps_lock);
        continue;
      }
      prv_key_label(k, key, r, label, sizeof(label));
      prv_draw_key(k, ctx, rect, key->kind == KbKindSpace ? (k->config.german ? "Leer" : "space") : label, pressed, special,
                   accent);
    }
  }

  const KbKey *pressed = k->press_active ? prv_hit_key(k, k->pressed) : NULL;
  if (pressed && pressed->kind == KbKindChar) {
    prv_draw_key_preview(k, ctx, prv_grect(pressed->rect),
                         prv_key_char(k, pressed, k->pressed.row));
  }
  if (k->swiping) {
    prv_draw_trail(k, ctx);
  }
}

// ---------------------------------------------------------------------------------------------
// Touch

// Moves the cursor to the character nearest a touch in the field
static void prv_set_cursor_from_point(Keyboard *k, GPoint point) {
  KbRect field = kb_layout_field(&k->layout, k->visible_lines);
  int rows = point.y - (field.y + KB_FIELD_PAD);
  int line = k->first_line + (rows < 0 ? -1 : rows / KB_LINE_H);
  line = KB_MAX(0, KB_MIN(line, k->line_count - 1));
  int start = k->line_start[line];
  int end = prv_line_end(k, line);
  if (line + 1 < k->line_count && end == k->line_start[line + 1]) {
    end = (int)kb_text_prev_char(k->draft,
                                 (size_t)end); // end of a wrapped line is the start of the next
  }
  int target = point.x - (field.x + 8);
  int best = start;
  int best_w = 0;
  while (best < end) {
    int next = prv_text_next_char(k->draft, best);
    int w = prv_measure(k, start, next);
    if (target < (best_w + w) / 2) {
      break;
    }
    best = next;
    best_w = w;
  }
  if (best != k->cursor) {
    k->cursor = (uint16_t)best;
    prv_cursor_moved(k);
  }
}

// Vertical drag in the field: one line per line height of finger travel. The view stays where it
// is put until the cursor moves or the text changes.
static void prv_scroll_field(Keyboard *k, int y) {
  int lines = (y - k->drag_anchor) / KB_LINE_H;
  if (lines == 0) {
    return;
  }
  k->drag_anchor += lines * KB_LINE_H;
  int first = KB_MAX(0, KB_MIN((int)k->first_line - lines, k->line_count - k->visible_lines));
  if (first != k->first_line) {
    k->first_line = (uint8_t)first;
    prv_dirty(k);
  }
}

// Drag along the space bar: one character per KB_SPACE_DRAG_STEP pixels
static void prv_space_drag(Keyboard *k, int x) {
  int steps = (x - k->drag_anchor) / KB_SPACE_DRAG_STEP;
  if (steps == 0) {
    return;
  }
  k->drag_anchor += steps * KB_SPACE_DRAG_STEP;
  for (; steps > 0 && k->cursor < (int)strlen(k->draft); steps--) {
    k->cursor = (uint16_t)kb_text_next_char(k->draft, k->cursor);
  }
  for (; steps < 0 && k->cursor > 0; steps++) {
    k->cursor = (uint16_t)kb_text_prev_char(k->draft, k->cursor);
  }
  prv_cursor_moved(k);
}

// Records a finger position for the word engine, in its units
static void prv_swipe_add_point(Keyboard *k, GPoint point) {
  int x;
  int y;
  kb_layout_word_point(&k->layout, point.x, point.y, &x, &y);
  int n = k->swipe_pts;
  if (n > 0) {
    int dx = x - k->swipe_x[n - 1];
    int dy = y - k->swipe_y[n - 1];
    if (dx * dx + dy * dy < 16) {
      return; // under a quarter key from the last point
    }
    if (n == KB_SWIPE_PTS) {
      n--; // full: keep the latest point, so the end of the swipe is never lost
    }
  }
  k->swipe_x[n] = (uint8_t)x;
  k->swipe_y[n] = (uint8_t)y;
  k->swipe_pts = (uint8_t)(n + 1);
}

// Follows a drag that started on a letter: every letter key it crosses joins the swipe path, and
// crossing KB_SWIPE_OTHER_KEYS other letters makes it a swipe rather than a slide to a
// neighbouring key. Samples between two touch events so a fast drag does not skip keys.
static void prv_swipe_track(Keyboard *k, GPoint point) {
  GPoint from = k->last_point;
  int steps = (KB_MAX(abs(point.x - from.x), abs(point.y - from.y)) / KB_SWIPE_SAMPLE_PX) + 1;
  for (int i = 1; i <= steps; i++) {
    GPoint sample = GPoint(from.x + ((point.x - from.x) * i) / steps,
                           from.y + ((point.y - from.y) * i) / steps);
    KbHit hit = kb_layout_hit(&k->layout, sample.x, sample.y);
    prv_swipe_add_point(k, sample);
    size_t used = strlen(k->swipe_keys);
    if (!prv_is_swipe_letter(k, hit)) {
      continue;
    }
    char ch = prv_key_char(k, prv_hit_key(k, hit), hit.row);
    if (ch == k->swipe_keys[used - 1]) {
      continue;
    }
    if (used + 1 >= sizeof(k->swipe_keys)) {
      used--; // full: keep the latest key, so the end of the swipe is never lost
    }
    k->swipe_others += strchr(k->swipe_keys, ch) == NULL; // a key not crossed before
    k->swipe_keys[used] = ch;
    k->swipe_keys[used + 1] = '\0';
  }
  if (k->words_ready && !k->swiping && k->swipe_others >= KB_SWIPE_OTHER_KEYS) {
    k->swiping = true;
    k->pressed = (KbHit){KbTargetNone, -1, -1}; // no key preview while swiping
  }
  k->last_point = point;
  GPoint last = k->trail[k->trail_count - 1];
  if (abs(point.x - last.x) + abs(point.y - last.y) < 3) {
    return;
  }
  if (k->trail_count == KB_TRAIL_POINTS) {
    memmove(k->trail, k->trail + 1, (KB_TRAIL_POINTS - 1) * sizeof(GPoint));
    k->trail_count--;
  }
  k->trail[k->trail_count++] = point;
  if (k->swiping) {
    prv_dirty(k);
  }
}

// Slide to correct: the highlight follows the finger onto a neighbouring key, but only once it
// is clearly inside it, so a rolling fingertip does not flip keys.
static void prv_slide(Keyboard *k, GPoint point, KbHit hit) {
  const KbKey *key = prv_hit_key(k, hit);
  const KbKey *held = prv_hit_key(k, k->pressed);
  if (!key || key->kind != KbKindChar || !held || prv_hit_equal(hit, k->pressed)) {
    return;
  }
  GRect pressed_rect = grect_inset(prv_grect(held->rect), GEdgeInsets(-KB_SLIDE_HOLD));
  if (!grect_contains_point(&pressed_rect, &point)) {
    k->pressed = hit;
    prv_dirty(k);
  }
}

static void prv_touch_down(Keyboard *k, GPoint point, KbHit hit) {
  prv_reset_press(k);
  k->press_active = hit.target != KbTargetNone;
  k->pressed = hit;
  k->last_point = point;
  if (prv_hit_is(k, hit, KbKindDelete)) {
    prv_delete(k);
    k->repeat_timer = app_timer_register(KB_REPEAT_DELAY_MS, prv_repeat_callback, k);
  } else if (hit.target == KbTargetField) {
    k->drag_anchor = point.y; // a tap places the cursor on lift, a drag moves or scrolls
  } else if (prv_hit_is(k, hit, KbKindSpace)) {
    k->drag_anchor = point.x;
  } else if (prv_is_swipe_letter(k, hit)) {
    k->swipe_keys[0] = prv_key_char(k, prv_hit_key(k, hit), hit.row);
    k->swipe_keys[1] = '\0';
    k->swipe_pts = 0;
    prv_swipe_add_point(k, point);
    k->trail[0] = point;
    k->trail_count = 1;
  }
  prv_dirty(k);
}

static void prv_touch_move(Keyboard *k, GPoint point, KbHit hit) {
  if (!k->press_active) {
    return;
  }
  if (k->pressed.target == KbTargetField) {
    if (!k->dragging) {
      int dx = point.x - k->last_point.x;
      int dy = point.y - k->last_point.y;
      if (abs(dx) < KB_FIELD_DRAG_START && abs(dy) < KB_FIELD_DRAG_START) {
        return;
      }
      k->dragging = true;
      k->field_scroll = abs(dy) > abs(dx);
    }
    if (k->field_scroll) {
      prv_scroll_field(k, point.y);
    } else {
      prv_set_cursor_from_point(k, point);
    }
  } else if (prv_hit_is(k, k->pressed, KbKindSpace)) {
    if (!k->dragging && abs(point.x - k->drag_anchor) >= KB_SPACE_DRAG_START) {
      k->dragging = true;
    }
    if (k->dragging) {
      prv_space_drag(k, point.x);
    }
  } else if (k->swipe_keys[0]) {
    prv_swipe_track(k, point);
    if (!k->swiping) {
      prv_slide(k, point, hit);
    }
  }
}

static void prv_touch_up(Keyboard *k, GPoint point, KbHit hit) {
  bool was_active = k->press_active;
  KbHit pressed = k->pressed;
  bool swiped = k->swiping;
  bool dragged = k->dragging;
  if (swiped) {
    prv_commit_swipe(k); // before the reset, which forgets the path
  }
  prv_reset_press(k);
  if (was_active && !swiped) {
    bool on_field = pressed.target == KbTargetField;
    bool on_space = prv_hit_is(k, pressed, KbKindSpace);
    if (on_field && !dragged) {
      prv_set_cursor_from_point(k, point);
    }
    if (on_field || (on_space && dragged)) {
      prv_refresh_strip(k);
    } else if (prv_hit_is(k, pressed, KbKindChar)
                   ? prv_hit_is(k, hit, KbKindChar)
                   : (!prv_hit_is(k, pressed, KbKindDelete) && prv_hit_equal(hit, pressed))) {
      prv_activate(k, pressed); // a key commits where the highlight is, not where the finger lifted
    }
  }
  prv_dirty(k);
}

void keyboard_layer_cancel_touch(KeyboardLayer *k) {
  if (k && k->touch_owned) {
    prv_reset_press(k);
    k->touch_owned = false;
    prv_dirty(k);
  }
}

static bool prv_handle_touch(Keyboard *k, const TouchEvent *event) {
  // A touch that only woke the screen does nothing, from its touchdown to its liftoff, and is
  // no one else's either
  if (kb_touch_is_wake_only(event)) {
    if (event->type == TouchEvent_Touchdown) {
      keyboard_layer_cancel_touch(k); // nor does a press whose liftoff never came
    }
    return true;
  }
  GPoint origin = layer_convert_point_to_screen(k->layer, GPointZero);
  GPoint point = GPoint(event->x - origin.x, event->y - origin.y);
  // A touch is the keyboard's from where it lands to where it lifts, wherever it goes, and a new
  // one ends a press whose liftoff never came, wherever it lands
  if (event->type == TouchEvent_Touchdown) {
    keyboard_layer_cancel_touch(k);
    k->touch_owned = point.y >= k->top;
  }
  if (!k->touch_owned) {
    return false;
  }
  if (event->type == TouchEvent_Liftoff) {
    k->touch_owned = false;
  }
  KbHit hit = kb_layout_hit(&k->layout, point.x, point.y);
  switch (event->type) {
    case TouchEvent_Touchdown:
      prv_touch_down(k, point, hit);
      break;
    case TouchEvent_PositionUpdate:
      prv_touch_move(k, point, hit);
      break;
    case TouchEvent_Liftoff:
      prv_touch_up(k, point, hit);
      break;
  }
  return true;
}

bool keyboard_layer_handle_touch(KeyboardLayer *k, const TouchEvent *event) {
  if (!k || !event || k->finished) {
    return false;
  }
  prv_enter(k);
  bool taken = prv_handle_touch(k, event);
  prv_leave(k);
  return taken;
}

// ---------------------------------------------------------------------------------------------
// Buttons: Up and Down move the cursor a character at a time, and a word at a time when held

static bool prv_is_space(char c) {
  return c == ' ' || c == '\n';
}

static void prv_step_char(Keyboard *k, int dir) {
  if (dir > 0 && k->draft[k->cursor]) {
    k->cursor = (uint16_t)kb_text_next_char(k->draft, k->cursor);
  } else if (dir < 0 && k->cursor > 0) {
    k->cursor = (uint16_t)kb_text_prev_char(k->draft, k->cursor);
  }
}

// Forward to the end of the next word, back to the start of the previous one
static void prv_step_word(Keyboard *k, int dir) {
  if (dir > 0) {
    while (k->draft[k->cursor] && prv_is_space(k->draft[k->cursor])) {
      prv_step_char(k, 1);
    }
    while (k->draft[k->cursor] && !prv_is_space(k->draft[k->cursor])) {
      prv_step_char(k, 1);
    }
  } else {
    while (k->cursor > 0 && prv_is_space(k->draft[k->cursor - 1])) {
      prv_step_char(k, -1);
    }
    while (k->cursor > 0 && !prv_is_space(k->draft[k->cursor - 1])) {
      prv_step_char(k, -1);
    }
  }
}

static void prv_button_moved(Keyboard *k, uint16_t before) {
  if (k->cursor != before) {
    prv_cursor_moved(k);
    prv_refresh_strip(k);
  }
}

static int prv_button_dir(ClickRecognizerRef recognizer) {
  return click_recognizer_get_button_id(recognizer) == BUTTON_ID_UP ? -1 : 1;
}

static void prv_button_click(ClickRecognizerRef recognizer, void *context) {
  Keyboard *k = context;
  prv_enter(k);
  uint16_t before = k->cursor;
  prv_step_char(k, prv_button_dir(recognizer));
  prv_button_moved(k, before);
  prv_leave(k);
}

static void prv_button_word(void *context) {
  Keyboard *k = context;
  prv_enter(k);
  uint16_t before = k->cursor;
  prv_step_word(k, k->button_dir);
  prv_button_moved(k, before);
  k->button_timer = app_timer_register(KB_BUTTON_WORD_MS, prv_button_word, k);
  prv_leave(k);
}

static void prv_button_hold(ClickRecognizerRef recognizer, void *context) {
  Keyboard *k = context;
  prv_cancel_timer(&k->button_timer);
  k->button_dir = (int8_t)prv_button_dir(recognizer);
  prv_button_word(k);
}

static void prv_button_release(ClickRecognizerRef recognizer, void *context) {
  (void)recognizer;
  Keyboard *k = context;
  prv_cancel_timer(&k->button_timer);
}

// The context of Up and Down is the keyboard, which the app's own provider has not set
static void prv_click_config(void *context) {
  window_set_click_context(BUTTON_ID_UP, context);
  window_set_click_context(BUTTON_ID_DOWN, context);
  window_single_click_subscribe(BUTTON_ID_UP, prv_button_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_button_click);
  window_long_click_subscribe(BUTTON_ID_UP, KB_BUTTON_HOLD_MS, prv_button_hold, prv_button_release);
  window_long_click_subscribe(BUTTON_ID_DOWN, KB_BUTTON_HOLD_MS, prv_button_hold,
                              prv_button_release);
}

// ---------------------------------------------------------------------------------------------
// The layer

static void prv_free(Keyboard *k) {
  prv_reset_press(k);
  prv_cancel_timer(&k->shift_timer);
  prv_cancel_timer(&k->button_timer);
  if (k->words_ready) {
    kb_words_deinit();
  }
  layer_destroy(k->moon);
  layer_destroy(k->layer);
  kb_free(k->draft);
  kb_free(k);
}

bool keyboard_is_supported(void) {
  return touch_service_is_enabled();
}

static Layer *prv_create_layer(GRect frame, Keyboard *k, LayerUpdateProc update) {
  Layer *layer = layer_create_with_data(frame, sizeof(Keyboard *));
  if (layer) {
    *(Keyboard **)layer_get_data(layer) = k;
    layer_set_update_proc(layer, update);
  }
  return layer;
}

KeyboardLayer *keyboard_layer_create(GRect bounds, KeyboardLayerStyle style,
                                     const KeyboardConfig *config) {
  if (!config || !keyboard_is_supported()) {
    return NULL;
  }
  Keyboard *k = kb_alloc(sizeof(Keyboard));
  if (!k) {
    return NULL;
  }
  memset(k, 0, sizeof(*k));
  size_t max = config->max_length ? config->max_length : KEYBOARD_MAX_LENGTH_DEFAULT;
  k->capacity = KB_MIN(max, (size_t)KEYBOARD_MAX_LENGTH_LIMIT) + 1;
  k->draft = kb_alloc(k->capacity);
  k->full = style == KeyboardLayerStyleFull;
  k->config = *config;
  k->accent = gcolor_equal(config->accent, GColorClear) ? GColorCobaltBlue : config->accent;
  prv_copy_cstr(k->placeholder, sizeof(k->placeholder),
                config->placeholder ? config->placeholder : "Message...");
  if (k->full) {
    prv_copy_cstr(k->title, sizeof(k->title), config->title);
  }
  prv_copy_cstr(k->send_label, sizeof(k->send_label),
                config->send_label ? config->send_label : "send");
  k->line_count = 1;
  k->visible_lines = 1;
  k->skip_ac_start = -1;
  k->auto_sp = -1;
  k->pressed = (KbHit){KbTargetNone, -1, -1};
  if (k->draft) {
    prv_set_text(k, config->initial_text);
    kb_layout_compute(&k->layout, bounds.size.w, bounds.size.h, KB_ROUND, !k->full);
    prv_wrap(k);
    prv_update_cursor_view(k);
    if (!config->german) {
      kb_words_init();
      k->words_ready = true;
    }
    prv_update_auto_shift(k);
    prv_refresh_strip(k);
    k->layer = prv_create_layer(bounds, k, prv_draw);
  }
  if (k->layer && k->layout.round) {
    GRect cap = GRect(0, k->layout.moon_top, bounds.size.w, bounds.size.h - k->layout.moon_top);
    k->moon = prv_create_layer(cap, k, prv_draw_moon);
    if (k->moon) {
      // Its origin is the keyboard's, so that it draws with the keyboard's coordinates
      layer_set_bounds(k->moon, GRect(0, -cap.origin.y, cap.size.w, cap.size.h));
      layer_add_child(k->layer, k->moon);
    }
  }
  if (!k->layer || (k->layout.round && !k->moon)) {
    prv_free(k);
    return NULL;
  }
  return k;
}

void keyboard_layer_destroy(KeyboardLayer *k) {
  if (k) {
    prv_destroy(k);
  }
}

Layer *keyboard_layer_get_layer(KeyboardLayer *k) {
  return k ? k->layer : NULL;
}

int16_t keyboard_layer_get_top(KeyboardLayer *k) {
  return k ? k->top : 0;
}

void keyboard_layer_set_text(KeyboardLayer *k, const char *text) {
  if (!k || k->finished) {
    return;
  }
  prv_enter(k);
  prv_set_text(k, text);
  prv_draft_changed(k);
  prv_leave(k);
}

size_t keyboard_layer_get_text(KeyboardLayer *k, char *buffer, size_t size) {
  if (!buffer || size == 0) {
    return 0;
  }
  prv_copy_cstr(buffer, size, k ? k->draft : "");
  return strlen(buffer);
}

void keyboard_layer_click_config(KeyboardLayer *k) {
  if (k) {
    prv_click_config(k);
  }
}

#if KB_WINDOW

// ---------------------------------------------------------------------------------------------
// The window: a full keyboard layer in a window of the keyboard's own, hosted as an app would host
// it, which also closes the window when the text is taken

static void prv_window_touch(const TouchEvent *event, void *context) {
  keyboard_layer_handle_touch(context, event);
}

static void prv_window_appear(Window *window) {
  Keyboard *k = window_get_user_data(window);
  if (!k->subscribed) {
    touch_service_subscribe(prv_window_touch, k);
    k->subscribed = true;
  }
}

static void prv_window_disappear(Window *window) {
  Keyboard *k = window_get_user_data(window);
  keyboard_layer_cancel_touch(k);
  if (k->subscribed) {
    touch_service_unsubscribe();
    k->subscribed = false;
  }
}

static void prv_window_click_config(void *context) {
  keyboard_layer_click_config(context);
}

static void prv_destroy_window(void *window) {
  window_destroy(window);
}

static void prv_window_unload(Window *window) {
  Keyboard *k = window_get_user_data(window);
  bool cancelled = !k->finished;
  if (k->subscribed) {
    touch_service_unsubscribe();
  }
  KeyboardCancelCallback on_cancel = k->config.on_cancel;
  void *context = k->config.context;
  // The text calls find no keyboard from now on, on_cancel included
  window_set_user_data(window, NULL);
  keyboard_layer_destroy(k);
  // The window stack is still working with the window
  app_timer_register(0, prv_destroy_window, window);
  if (cancelled && on_cancel) {
    on_cancel(context);
  }
}

Window *keyboard_window_push(const KeyboardConfig *config) {
  Window *window = window_create();
  Keyboard *k = window ? keyboard_layer_create(layer_get_bounds(window_get_root_layer(window)),
                                               KeyboardLayerStyleFull, config)
                       : NULL;
  if (!k) {
    window_destroy(window);
    return NULL;
  }
  k->window = window;
  layer_add_child(window_get_root_layer(window), k->layer);
  window_set_user_data(window, k);
  // The window's own touch handling would act on what the keys cover
  window_set_touch_bridge_disabled(window, true);
  window_set_click_config_provider_with_context(window, prv_window_click_config, k);
  kb_window_set_handlers(window, (WindowHandlers){
                                   .appear = prv_window_appear,
                                   .disappear = prv_window_disappear,
                                   .unload = prv_window_unload,
                                 });
  kb_window_push(window);
  return window;
}

void keyboard_window_set_text(Window *window, const char *text) {
  keyboard_layer_set_text(window ? window_get_user_data(window) : NULL, text);
}

size_t keyboard_window_get_text(Window *window, char *buffer, size_t size) {
  return keyboard_layer_get_text(window ? window_get_user_data(window) : NULL, buffer, size);
}

#endif // KB_WINDOW

#else // no touch screen

bool keyboard_is_supported(void) {
  return false;
}

Window *keyboard_window_push(const KeyboardConfig *config) {
  (void)config;
  return NULL;
}

KeyboardLayer *keyboard_layer_create(GRect window_bounds, KeyboardLayerStyle style,
                                     const KeyboardConfig *config) {
  (void)window_bounds;
  (void)style;
  (void)config;
  return NULL;
}

void keyboard_layer_destroy(KeyboardLayer *keyboard) {
  (void)keyboard;
}

Layer *keyboard_layer_get_layer(KeyboardLayer *keyboard) {
  (void)keyboard;
  return NULL;
}

int16_t keyboard_layer_get_top(KeyboardLayer *keyboard) {
  (void)keyboard;
  return 0;
}

bool keyboard_layer_handle_touch(KeyboardLayer *keyboard, const TouchEvent *event) {
  (void)keyboard;
  (void)event;
  return false;
}

void keyboard_layer_cancel_touch(KeyboardLayer *keyboard) {
  (void)keyboard;
}

void keyboard_layer_click_config(KeyboardLayer *keyboard) {
  (void)keyboard;
}

void keyboard_layer_set_text(KeyboardLayer *keyboard, const char *text) {
  (void)keyboard;
  (void)text;
}

size_t keyboard_layer_get_text(KeyboardLayer *keyboard, char *buffer, size_t size) {
  (void)keyboard;
  if (buffer && size) {
    buffer[0] = '\0';
  }
  return 0;
}

void keyboard_window_set_text(Window *window, const char *text) {
  (void)window;
  (void)text;
}

size_t keyboard_window_get_text(Window *window, char *buffer, size_t size) {
  (void)window;
  if (buffer && size) {
    buffer[0] = '\0';
  }
  return 0;
}

#endif
