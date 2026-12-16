/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

// Editing helpers for the text being typed, with no dependency on the SDK so that they can be
// tested on a host.

#include <stdbool.h>
#include <stddef.h>

#ifndef KB_WORD_MAX
#define KB_WORD_MAX 24
#endif

bool kb_is_letter(char c);

//! True at the start of the text and after a sentence's end
bool kb_text_sentence_start(const char *text, size_t cursor);

//! The word that ends at the cursor, as plain letters and apostrophes. False when the cursor is
//! mid-word or next to digits or non-ASCII text.
bool kb_text_word_before_cursor(const char *text, size_t cursor, size_t *start);

//! Gives the lowercase word the letter case of typed: Teh becomes The, TEH becomes THE
void kb_text_match_case(const char *typed, char *word);

//! A lone i, or i'm, i'll and so on, is an I
void kb_text_capitalise_i(char *word);

//! Byte offsets of the UTF-8 characters around pos
size_t kb_text_prev_char(const char *text, size_t pos);
size_t kb_text_next_char(const char *text, size_t pos);

//! Replaces text[start, start + old_len) with insert; false, with the text untouched, when the
//! result would not fit in capacity bytes with its NUL.
bool kb_text_replace(char *text, size_t capacity, size_t start, size_t old_len, const char *insert);

//! A space after a space that followed a word becomes ". ". Returns true and edits the text
//! when it applies; the cursor is then one further on.
bool kb_text_double_space(char *text, size_t capacity, size_t cursor);

bool kb_text_is_terminator(char c);

//! Drops trailing spaces and newlines
void kb_text_trim_end(char *text);
