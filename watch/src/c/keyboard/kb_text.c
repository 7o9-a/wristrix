/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#include "kb_text.h"

#include <string.h>

bool kb_is_letter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool kb_text_sentence_start(const char *text, size_t cursor) {
  size_t len = cursor;
  if (len == 0) {
    return true;
  }
  if (text[len - 1] != ' ') {
    return false;
  }
  while (len > 0 && text[len - 1] == ' ') {
    len--;
  }
  if (len == 0) {
    return true;
  }
  char last = text[len - 1];
  return last == '.' || last == '!' || last == '?';
}

bool kb_text_word_before_cursor(const char *text, size_t cursor, size_t *start) {
  size_t end = cursor;
  char after = text[end];
  if (kb_is_letter(after) || after == '\'' || (unsigned char)after >= 0x80) {
    return false;
  }
  size_t first = end;
  while (first > 0 && (kb_is_letter(text[first - 1]) || text[first - 1] == '\'')) {
    first--;
  }
  while (first < end && text[first] == '\'') {
    first++; // an opening quote is not part of the word
  }
  if (first == end || end - first >= KB_WORD_MAX) {
    return false;
  }
  char before = first > 0 ? text[first - 1] : ' ';
  if ((before >= '0' && before <= '9') || (unsigned char)before >= 0x80) {
    return false;
  }
  *start = first;
  return true;
}

void kb_text_match_case(const char *typed, char *word) {
  int letters = 0;
  int upper = 0;
  for (const char *c = typed; *c; c++) {
    if (kb_is_letter(*c)) {
      letters++;
      upper += *c <= 'Z';
    }
  }
  bool all_caps = letters >= 2 && upper == letters;
  bool first_cap = typed[0] >= 'A' && typed[0] <= 'Z';
  for (char *c = word; *c; c++) {
    if ((all_caps || (first_cap && c == word)) && *c >= 'a' && *c <= 'z') {
      *c = (char)(*c - 'a' + 'A');
    }
  }
}

void kb_text_capitalise_i(char *word) {
  if (word[0] == 'i' && (word[1] == '\0' || word[1] == '\'')) {
    word[0] = 'I';
  }
}

static bool prv_is_continuation(char c) {
  return ((unsigned char)c & 0xc0) == 0x80;
}

size_t kb_text_prev_char(const char *text, size_t pos) {
  if (pos > 0) {
    pos--;
  }
  while (pos > 0 && prv_is_continuation(text[pos])) {
    pos--;
  }
  return pos;
}

size_t kb_text_next_char(const char *text, size_t pos) {
  if (text[pos]) {
    pos++;
  }
  while (text[pos] && prv_is_continuation(text[pos])) {
    pos++;
  }
  return pos;
}

bool kb_text_replace(char *text, size_t capacity, size_t start, size_t old_len,
                     const char *insert) {
  size_t len = strlen(text);
  size_t add = strlen(insert);
  if (start + old_len > len || len - old_len + add + 1 > capacity) {
    return false;
  }
  memmove(text + start + add, text + start + old_len, len - start - old_len + 1);
  memcpy(text + start, insert, add);
  return true;
}

bool kb_text_double_space(char *text, size_t capacity, size_t cursor) {
  if (cursor < 2 || text[cursor - 1] != ' ') {
    return false;
  }
  char before = text[cursor - 2];
  bool after_word =
      kb_is_letter(before) || (before >= '0' && before <= '9') || strchr("\"')]}", before) != NULL;
  return after_word && kb_text_replace(text, capacity, cursor - 1, 1, ". ");
}

bool kb_text_is_terminator(char c) {
  return c == ' ' || (c && strchr(".,!?;:)", c));
}

void kb_text_trim_end(char *text) {
  size_t len = strlen(text);
  while (len > 0 && (text[len - 1] == ' ' || text[len - 1] == '\n')) {
    text[--len] = '\0';
  }
}
