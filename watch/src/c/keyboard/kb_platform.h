/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

// What the keyboard needs from the system it runs in. The same source builds three ways:
//   as a Pebble package, against the SDK;
//   inside PebbleOS, against applib, with KEYBOARD_FIRMWARE set, which makes it take kb_firmware.h
//   from the glue that builds it;
//   on a host, for the tests, with KEYBOARD_HOST set.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(KEYBOARD_HOST)

#define KB_SUPPORTED   0
#define KB_HAS_WORDS   1
#define kb_alloc(size) malloc(size)
#define kb_free(ptr)   free(ptr)
// The test provides the dictionary
size_t kb_data_read(uint32_t offset, void *buffer, size_t size);

#elif defined(KEYBOARD_FIRMWARE)

// Everything the keyboard takes from applib, from PebbleOS's glue, which may set KB_WINDOW to 0
#define KB_IMPLEMENTATION
#include "kb_firmware.h"

#else // the SDK

#include <pebble.h>

#if defined(_PBL_API_EXISTS_touch_service_subscribe) && \
    (defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO))
#define KB_SUPPORTED 1
#define KB_HAS_WORDS 1
#else
#define KB_SUPPORTED 0
#define KB_HAS_WORDS 0
#endif

#define KB_ROUND PBL_IF_ROUND_ELSE(true, false)

#define kb_alloc(size) malloc(size)
#define kb_free(ptr)   free(ptr)

#if KB_HAS_WORDS
static inline size_t kb_data_read(uint32_t offset, void *buffer, size_t size) {
  static ResHandle s_handle;
  if (!s_handle) {
    s_handle = resource_get_handle(RESOURCE_ID_KB_WORDS);
  }
  return s_handle ? resource_load_byte_range(s_handle, offset, buffer, size) : 0;
}
#endif

static inline void kb_window_set_handlers(Window *window, WindowHandlers handlers) {
  window_set_window_handlers(window, handlers);
}

static inline void kb_window_push(Window *window) {
  window_stack_push(window, true);
}

static inline void kb_window_remove(Window *window) {
  // Animated only when it is what the person is looking at
  window_stack_remove(window, window_stack_get_top_window() == window);
}

// Touch arrived in PebbleOS 4.9.164, and the "non-navigational" flag in 4.32
static inline bool kb_touch_is_wake_only(const TouchEvent *event) {
  WatchInfoVersion v = watch_info_get_firmware_version();
  bool has_flag = v.major > 4 || (v.major == 4 && v.minor >= 32);
  return has_flag && event->non_navigational;
}

#endif

// The keyboard window, which needs kb_window_set_handlers(), kb_window_push() and
// kb_window_remove(). A system that hosts the keyboard layer in windows of its own can do without.
#ifndef KB_WINDOW
#define KB_WINDOW 1
#endif
