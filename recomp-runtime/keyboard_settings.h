/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOAXBV_RECOMP_KEYBOARD_SETTINGS_H
#define DOAXBV_RECOMP_KEYBOARD_SETTINGS_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Loads keyboard bindings from the file named by RECOMP_KEYBOARD_SETTINGS
   (private/keyboard.json), such as {"a": "Space", "y": ""} ("" for unbound).
   Any button omitted from the file keeps its default unless another button
   took that key. Missing or unreadable files leave defaults in place. */
void recomp_keyboard_settings_load(void);
void recomp_keyboard_settings_load_file(const char *path);
/* Writes the current keyboard bindings to path as a JSON object. */
bool recomp_keyboard_settings_save_file(const char *path);
/* Applies RECOMP_KEYBOARD_PORT ("0".."3") if set to a valid player port. */
void recomp_keyboard_settings_apply_port_env(void);

#ifdef __cplusplus
}
#endif

#endif
