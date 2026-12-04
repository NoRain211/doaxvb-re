#ifndef DOAXBV_RECOMP_INPUT_HOST_WIN32_H
#define DOAXBV_RECOMP_INPUT_HOST_WIN32_H

#include "input_model.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool recomp_input_host_sample(uint32_t port, RecompInputGamepad *gamepad);
/* A gamepad holds the port, as of the last sample. */
bool recomp_input_host_pad_connected(uint32_t port);
/* The pad buttons the keyboard pressed in the last sample. */
void recomp_input_host_keyboard_buttons(RecompInputGamepad *pressed_buttons);
/* The player port (0..3, default 0) that the keyboard drives. */
void recomp_input_host_set_keyboard_port(uint32_t port);
uint32_t recomp_input_host_keyboard_port(void);

/* The pad buttons the keyboard and host pads press. private/keyboard.json
   replaces the keyboard defaults (keyboard_settings.h loads it). */
typedef enum RecompInputBinding {
    RECOMP_INPUT_BIND_UP, RECOMP_INPUT_BIND_DOWN, RECOMP_INPUT_BIND_LEFT, RECOMP_INPUT_BIND_RIGHT,
    RECOMP_INPUT_BIND_START, RECOMP_INPUT_BIND_BACK, RECOMP_INPUT_BIND_A, RECOMP_INPUT_BIND_B,
    RECOMP_INPUT_BIND_X, RECOMP_INPUT_BIND_Y, RECOMP_INPUT_BIND_WHITE, RECOMP_INPUT_BIND_BLACK,
    RECOMP_INPUT_BIND_LTRIG, RECOMP_INPUT_BIND_RTRIG, RECOMP_INPUT_BIND_COUNT
} RecompInputBinding;
/* Its name in the JSON files: "up", "a", "ltrig"... */
const char *recomp_input_host_binding_name(unsigned binding);
/* What presses a binding: a virtual-key code, or a host pad button (an index
   for recomp_input_host_source_name) when pad; -1 for nothing. */
int recomp_input_host_bound(unsigned binding, bool pad);
/* Gives source (-1: the binding's default) to the binding; one that had
   source takes the binding's old one, so no button loses its key. */
void recomp_input_host_bind(unsigned binding, bool pad, int source);
/* A source's name as the JSON files spell it; NULL when it cannot be bound. */
const char *recomp_input_host_source_name(bool pad, int source);
/* The source a name stands for, in any case; -1 when it names none that can be bound. */
int recomp_input_host_source(bool pad, const char *name);
/* A bindings file's entries: each given binding takes its source (-1 for
   nothing), and a source given to one leaves the binding that had it by
   default. */
void recomp_input_host_load_bindings(bool pad, const int sources[RECOMP_INPUT_BIND_COUNT],
    const bool given[RECOMP_INPUT_BIND_COUNT]);
/* True when the active pad (port 0's, else the first connected) is a
   PlayStation pad: SDL3's PS3, PS4 or PS5 type. */
bool recomp_input_host_playstation_pad(void);
/* Which device's button prompts should be shown: Keyboard when no pad is
   connected or the keyboard was pressed most recently, else PlayStation or
   Xbox for the active pad. */
typedef enum RecompInputPromptMode {
    RECOMP_INPUT_PROMPT_XBOX = 0,
    RECOMP_INPUT_PROMPT_PLAYSTATION = 1,
    RECOMP_INPUT_PROMPT_KEYBOARD = 2,
} RecompInputPromptMode;
RecompInputPromptMode recomp_input_host_prompt_mode(void);

void recomp_input_host_set_vibration(
    uint32_t port,
    uint16_t left_motor,
    uint16_t right_motor);
void recomp_input_host_stop_vibration(void);

/* Keys the runtime reads for itself rather than handing to the game. */
typedef enum RecompInputHostKey {
    RECOMP_INPUT_HOST_KEY_F1,
    RECOMP_INPUT_HOST_KEY_F12,
    RECOMP_INPUT_HOST_KEY_W,
    RECOMP_INPUT_HOST_KEY_A,
    RECOMP_INPUT_HOST_KEY_S,
    RECOMP_INPUT_HOST_KEY_D,
    RECOMP_INPUT_HOST_KEY_Q,
    RECOMP_INPUT_HOST_KEY_E,
    RECOMP_INPUT_HOST_KEY_R,
    RECOMP_INPUT_HOST_KEY_Z,
    RECOMP_INPUT_HOST_KEY_X,
    RECOMP_INPUT_HOST_KEY_C,
    RECOMP_INPUT_HOST_KEY_P,
    RECOMP_INPUT_HOST_KEY_H,
    RECOMP_INPUT_HOST_KEY_PERIOD,
    RECOMP_INPUT_HOST_KEY_LEFT_BRACKET,
    RECOMP_INPUT_HOST_KEY_RIGHT_BRACKET,
    RECOMP_INPUT_HOST_KEY_BACKSLASH,
    RECOMP_INPUT_HOST_KEY_MINUS,
    RECOMP_INPUT_HOST_KEY_EQUALS,
    RECOMP_INPUT_HOST_KEY_UP,
    RECOMP_INPUT_HOST_KEY_DOWN,
    RECOMP_INPUT_HOST_KEY_LEFT,
    RECOMP_INPUT_HOST_KEY_RIGHT,
    RECOMP_INPUT_HOST_KEY_SHIFT,
    RECOMP_INPUT_HOST_KEY_CONTROL,
    RECOMP_INPUT_HOST_KEY_BACKSPACE,
    RECOMP_INPUT_HOST_KEY_COUNT
} RecompInputHostKey;

/* False while the game window does not have the keyboard. */
bool recomp_input_host_key(RecompInputHostKey key);
/* True while the right mouse button is held over the game, with the pointer's
   motion in pixels since the last call; zero on the call that starts a drag. */
bool recomp_input_host_mouse_drag(float *dx, float *dy);

#ifdef __cplusplus
}
#endif

#endif
