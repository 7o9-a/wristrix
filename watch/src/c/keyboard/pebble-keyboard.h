/* SPDX-FileCopyrightText: 2026 Tom Bolger */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

//! @file pebble-keyboard.h
//! An on-screen touch keyboard, with a text field above the keys: in a window of its own, or as
//! a layer in the app's own window, which fills it or leaves the app the top of the screen.
//!
//! Qwerty letters, shift and caps lock, number and symbol pages, a suggestion strip, autocorrect
//! and swipe typing, from an English word list of about 22,000 words kept in a resource. Keys
//! commit on lift-off, so sliding the finger corrects a miss. A drag along the space bar, or in
//! the text, moves the cursor.
//!
//! Round watches get a layout that follows the circle: each row is as wide as the screen is at
//! its height, shift sits with 123, comma, period and send, and the space bar is a half moon at
//! the bottom. Rectangular touch watches get the rows of a phone keyboard.
//!
//! It works on gabbro and emery, the platforms with a touch screen. Elsewhere there is nothing to
//! type on, keyboard_is_supported() is false and keyboard_window_push() and
//! keyboard_layer_create() return NULL.
//!
//! While its window is on screen the keyboard window owns the touch service: it subscribes when
//! the window appears and unsubscribes when it goes, so an app that uses
//! touch_service_subscribe() for itself subscribes again from its own window's appear handler.
//! The keyboard layer never subscribes: the app forwards the touches it gets, and turns its
//! window's touch bridge off with window_set_touch_bridge_disabled(), as the keyboard window does,
//! so that a tap on a key is not a button press too.

#ifdef KEYBOARD_FIRMWARE
#include "kb_firmware.h"
#else
#include <pebble.h>
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

//! The longest text, in bytes, when KeyboardConfig.max_length is 0
#define KEYBOARD_MAX_LENGTH_DEFAULT 400
//! The most KeyboardConfig.max_length can ask for
#define KEYBOARD_MAX_LENGTH_LIMIT 1000

//! Called when the send key is tapped with some text typed. The text is only valid during the
//! call. Return true to take it: the keyboard window then closes, after the call, so a window the
//! call pushed stays on top. Return false, for example while the app is busy, to keep the keyboard
//! and the text. A keyboard layer is the app's to close or to clear, from this call too, and the
//! value returned is not used.
typedef bool (*KeyboardSubmitCallback)(const char *text, void *context);

//! Called when the keyboard closes without the text being taken: Back, or the window removed
//! from under it. Not called after a submit that returned true. A keyboard layer never calls it:
//! the app closes that.
typedef void (*KeyboardCancelCallback)(void *context);

//! Called whenever the text changes, for drafts. The text is only valid during the call.
typedef void (*KeyboardChangeCallback)(const char *text, void *context);

//! Called when the top of an overlay moves, because the text field grew or shrank, with the new
//! top as keyboard_layer_get_top() gives it. The app lays out its content above it.
typedef void (*KeyboardResizeCallback)(int16_t top, void *context);

typedef struct KeyboardConfig {
  //! The text to start with, with the cursor after it; NULL for none
  const char *initial_text;
  //! Shown in the field while it is empty; NULL for "Message..."
  const char *placeholder;
  //! A line above the field, such as "Reply"; NULL for none. An overlay has no title.
  const char *title;
  //! The label of the send key, 4 letters at most; NULL for "send"
  const char *send_label;
  //! The most bytes of text, 0 for KEYBOARD_MAX_LENGTH_DEFAULT
  uint16_t max_length;
  //! The colour of the cursor, the field's outline, send and the key under the finger; Clear for
  //! GColorCobaltBlue
  GColor accent;
  //! Do not capitalise the first letter of the text and of each sentence, as when editing
  bool no_auto_shift;
  //! Wristrix: QWERTZ, umlauts on the 123 page, and nothing that needs the English word list
  bool german;
  KeyboardSubmitCallback on_submit;
  KeyboardCancelCallback on_cancel;
  KeyboardChangeCallback on_change;
  KeyboardResizeCallback on_resize;
  void *context;
} KeyboardConfig;

//! True on the platforms with a touch screen the keyboard has a layout for
bool keyboard_is_supported(void);

//! Pushes the keyboard on the window stack. The config and its strings are copied. Returns the
//! window, or NULL where the keyboard is not supported or the memory is not there.
Window *keyboard_window_push(const KeyboardConfig *config);

//! Replaces the text, for example with a draft that arrived from the phone, and puts the cursor
//! at its end. The text is cut to the keyboard's maximum.
void keyboard_window_set_text(Window *window, const char *text);

//! Copies the text into buffer, always with its NUL, and returns its length. Once the keyboard has
//! closed, from on_cancel on, the text is empty.
size_t keyboard_window_get_text(Window *window, char *buffer, size_t size);

//! The keyboard as a layer of the app's own window. Create it for the window's bounds and add its
//! layer to the window's root layer, above the app's own. The window is the app's: its stack, its
//! Back and Select, its touch subscription, and when it closes.
typedef struct KeyboardLayer KeyboardLayer;

typedef enum KeyboardLayerStyle {
  //! The whole window, laid out as the keyboard window is, title included: for an app that shows
  //! the keyboard full screen in a window of its own making
  KeyboardLayerStyleFull,
  //! Over the lower part of the window, with shorter rows and no title: the field, the
  //! suggestions and the keys at the bottom, and above keyboard_layer_get_top() the app's content,
  //! still visible
  KeyboardLayerStyleOverlay,
} KeyboardLayerStyle;

//! Creates the keyboard layer. The config and its strings are copied. Returns NULL where the
//! keyboard is not supported or the memory is not there.
KeyboardLayer *keyboard_layer_create(GRect window_bounds, KeyboardLayerStyle style,
                                     const KeyboardConfig *config);

//! Removes the layer from its parent and destroys it. on_cancel is not called. The app may call
//! it from the keyboard's own callbacks, which are not called again.
void keyboard_layer_destroy(KeyboardLayer *keyboard);

//! The layer to add to the window's root layer. It is as big as the window, so that the key under
//! the finger and a swipe can reach above the keys, but an overlay draws nothing above its top.
Layer *keyboard_layer_get_layer(KeyboardLayer *keyboard);

//! The top of the keyboard in the window: everything above is the app's. An overlay's moves when
//! the text field grows or shrinks, as on_resize says; a full keyboard's is 0.
int16_t keyboard_layer_get_top(KeyboardLayer *keyboard);

//! The app forwards its touch events here, from its own touch service handler. Returns true when
//! the keyboard took the event: every one of a touch that landed on the keyboard, wherever it goes,
//! a swipe up into the content included, and every one of a touch that only woke the screen, which
//! nothing should act on. False means the touch is the app's, to scroll its content, say.
bool keyboard_layer_handle_touch(KeyboardLayer *keyboard, const TouchEvent *event);

//! Ends the touch under way as if it had never landed, a held delete with it. Call it when the
//! window disappears, as the rest of that touch goes elsewhere.
void keyboard_layer_cancel_touch(KeyboardLayer *keyboard);

//! Call from the window's click config provider for Up and Down, which move the cursor a
//! character at a time, and a word at a time when held. Back and Select stay the app's.
void keyboard_layer_click_config(KeyboardLayer *keyboard);

//! As keyboard_window_set_text()
void keyboard_layer_set_text(KeyboardLayer *keyboard, const char *text);

//! As keyboard_window_get_text()
size_t keyboard_layer_get_text(KeyboardLayer *keyboard, char *buffer, size_t size);
