/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

// Editing helpers for the text being typed, with no dependency on the SDK so that they can be
// tested on a host.

#include <stdbool.h>
#include <stddef.h>

bool kb_is_letter(char c);

//! True at the start of the text and after a sentence's end
bool kb_text_sentence_start(const char *text, size_t cursor);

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
