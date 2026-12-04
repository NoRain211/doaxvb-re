#include "input_host_win32.h"
#include "input_pulse_source.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>

extern void recomp_input_host_test_set_focused(bool value);
extern void recomp_input_host_test_set_key(int key, bool down);
extern void recomp_input_host_test_reset_keys(void);
extern void recomp_input_host_test_set_pad_type(int type);

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); return 1; } } while (0)

static uint32_t rumbled[2];

static bool SDLCALL record_rumble(void *userdata, Uint16 low, Uint16 high)
{
    rumbled[(uintptr_t)userdata] = (uint32_t)low << 16 | high;
    return true;
}

static SDL_Joystick *attach(uintptr_t index, SDL_JoystickID *id)
{
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.userdata = (void *)index;
    desc.Rumble = record_rumble;
    *id = SDL_AttachVirtualJoystick(&desc);
    return *id != 0 ? SDL_OpenJoystick(*id) : NULL;
}

int main(void)
{
    /* Only the virtual gamepads below may be visible. */
    const char *drivers[] = {SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_JOYSTICK_RAWINPUT,
        SDL_HINT_XINPUT_ENABLED, SDL_HINT_JOYSTICK_WGI, SDL_HINT_JOYSTICK_DIRECTINPUT,
        SDL_HINT_JOYSTICK_GAMEINPUT};
    for (size_t i = 0; i < sizeof drivers / sizeof drivers[0]; ++i) SDL_SetHint(drivers[i], "0");
    CHECK(SDL_Init(SDL_INIT_GAMEPAD));

    SDL_JoystickID first_id, second_id;
    SDL_Joystick *first = attach(0u, &first_id);
    CHECK(first != NULL);

    RecompInputGamepad pad;
    /* SDL discards the first jump of an axis that starts at an extreme (triggers). */
    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(!recomp_input_host_sample(1u, &pad));
    SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_NORTH, true);
    SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, true);
    SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_START, true);
    SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_DPAD_LEFT, true);
    SDL_SetJoystickVirtualAxis(first, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
    SDL_SetJoystickVirtualAxis(first, SDL_GAMEPAD_AXIS_LEFTY, SDL_JOYSTICK_AXIS_MIN);
    SDL_SetJoystickVirtualAxis(first, SDL_GAMEPAD_AXIS_RIGHTX, 1000);

    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(pad.buttons == 0x0014u); /* START | DPAD_LEFT */
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_Y] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_B] == 0u);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_X] == 0u);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_BLACK] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_WHITE] == 0u);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_RTRIG] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_LTRIG] == 0u);
    CHECK(pad.thumb_ly == 32767); /* stick up is positive, as in XInput */
    CHECK(pad.thumb_rx == 1000);
    CHECK(pad.thumb_ry == 0);

    /* A second pad takes port 1 and gets its own input and rumble. It covers
       the mappings the first pad leaves unpressed. */
    SDL_Joystick *second = attach(1u, &second_id);
    CHECK(second != NULL);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_BACK, true);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_WEST, true);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    SDL_SetJoystickVirtualAxis(second, SDL_GAMEPAD_AXIS_LEFTX, -1000);
    SDL_SetJoystickVirtualAxis(second, SDL_GAMEPAD_AXIS_RIGHTY, 2000);
    CHECK(recomp_input_host_sample(1u, &pad));
    SDL_SetJoystickVirtualAxis(second, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MAX);
    CHECK(recomp_input_host_sample(1u, &pad));
    CHECK(pad.buttons == 0x0060u); /* BACK | LEFT_THUMB */
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_X] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0u);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_WHITE] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_BLACK] == 0u);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_LTRIG] == 0xffu);
    CHECK(pad.thumb_lx == -1000 && pad.thumb_ry == -2000);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_WEST, false);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_EAST, true);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
    SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
    CHECK(recomp_input_host_sample(1u, &pad));
    CHECK(pad.buttons == 0x00a0u); /* BACK | RIGHT_THUMB */
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_B] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_X] == 0u);
    recomp_input_host_set_vibration(1u, 0x1234u, 0x5678u);
    CHECK(rumbled[1] == 0x12345678u && rumbled[0] == 0u);
    recomp_input_host_stop_vibration();
    CHECK(rumbled[1] == 0u);

    /* Removing port 0's pad leaves port 1 in place. */
    SDL_CloseJoystick(first);
    CHECK(SDL_DetachVirtualJoystick(first_id));
    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(pad.buttons == 0u && pad.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0u);
    CHECK(recomp_input_host_sample(1u, &pad) && pad.buttons == 0x00a0u);

    SDL_CloseJoystick(second);
    CHECK(SDL_DetachVirtualJoystick(second_id));
    CHECK(!recomp_input_host_sample(1u, &pad));

    /* Keyboard binding API, keymap sampling, P1-P4 port assignment, and prompt mode. */
    CHECK(recomp_input_host_keyboard_port() == 0u);
    CHECK(strcmp(recomp_input_host_binding_name(RECOMP_INPUT_BIND_A), "a") == 0);
    CHECK(recomp_input_host_binding_name(RECOMP_INPUT_BIND_COUNT) == NULL);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 'Z');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_B, false) == 'X');
    CHECK(recomp_input_host_source(false, "space") == 0x20);
    CHECK(recomp_input_host_source(false, "ENTER") == 0x0d);
    CHECK(recomp_input_host_source(false, "f12") == 0x7b);
    CHECK(recomp_input_host_source(false, "notakey") == -1);
    CHECK(strcmp(recomp_input_host_source_name(false, 0x20), "Space") == 0);

    /* Rebinding A to X swaps A and B so neither loses its key. */
    recomp_input_host_bind(RECOMP_INPUT_BIND_A, false, 'X');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 'X');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_B, false) == 'Z');

    /* Partial load: A takes Space, B takes Z, Y is unbound, defaults stay for others. */
    int loaded_sources[RECOMP_INPUT_BIND_COUNT] = {0};
    bool loaded_given[RECOMP_INPUT_BIND_COUNT] = {false};
    loaded_sources[RECOMP_INPUT_BIND_A] = recomp_input_host_source(false, "Space");
    loaded_given[RECOMP_INPUT_BIND_A] = true;
    loaded_sources[RECOMP_INPUT_BIND_B] = 'Z';
    loaded_given[RECOMP_INPUT_BIND_B] = true;
    loaded_sources[RECOMP_INPUT_BIND_Y] = -1;
    loaded_given[RECOMP_INPUT_BIND_Y] = true;
    recomp_input_host_load_bindings(false, loaded_sources, loaded_given);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 0x20);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_B, false) == 'Z');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_Y, false) == -1);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_X, false) == 'A');

    recomp_input_host_test_set_focused(true);
    recomp_input_host_test_reset_keys();
    recomp_input_host_test_set_key(0x20, true); /* Space -> A */
    recomp_input_host_test_set_key('S', true);  /* Y is unbound, so S must not press Y */
    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0xffu);
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_Y] == 0u);
    RecompInputGamepad kb_buttons;
    recomp_input_host_keyboard_buttons(&kb_buttons);
    CHECK(kb_buttons.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0xffu);
    CHECK(recomp_input_host_prompt_mode() == RECOMP_INPUT_PROMPT_KEYBOARD);

    /* Restore default bindings and test P1-P4 keyboard port assignment. */
    const bool none_given[RECOMP_INPUT_BIND_COUNT] = {false};
    recomp_input_host_load_bindings(false, loaded_sources, none_given);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 'Z');
    recomp_input_host_test_reset_keys();

    recomp_input_host_set_keyboard_port(1u);
    CHECK(recomp_input_host_keyboard_port() == 1u);
    recomp_input_host_set_keyboard_port(99u);
    CHECK(recomp_input_host_keyboard_port() == 1u);
    recomp_input_host_test_set_key('Z', true);
    CHECK(recomp_input_host_sample(0u, &pad) == recomp_input_host_pad_connected(0u));
    CHECK(pad.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0u);
    CHECK(recomp_input_host_sample(1u, &pad) && pad.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0xffu);
    CHECK(recomp_input_host_sample(2u, &pad) == recomp_input_host_pad_connected(2u));
    CHECK(recomp_input_host_prompt_mode() == RECOMP_INPUT_PROMPT_KEYBOARD);

    recomp_input_host_set_keyboard_port(3u);
    CHECK(recomp_input_host_keyboard_port() == 3u);
    CHECK(recomp_input_host_sample(3u, &pad) && pad.analog_buttons[RECOMP_INPUT_ANALOG_A] == 0xffu);
    CHECK(recomp_input_host_sample(1u, &pad) == recomp_input_host_pad_connected(1u));
    recomp_input_host_test_reset_keys();
    recomp_input_host_set_keyboard_port(0u);

    /* Dynamic prompt mode switches between Xbox, PlayStation, and Keyboard. */
    SDL_JoystickID third_id;
    SDL_Joystick *third = attach(0u, &third_id);
    CHECK(third != NULL);
    recomp_input_host_test_set_pad_type(1); /* Xbox */
    SDL_SetJoystickVirtualButton(third, SDL_GAMEPAD_BUTTON_SOUTH, true);
    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(recomp_input_host_prompt_mode() == RECOMP_INPUT_PROMPT_XBOX);
    CHECK(!recomp_input_host_playstation_pad());

    recomp_input_host_test_set_pad_type(2); /* PS4 */
    CHECK(recomp_input_host_prompt_mode() == RECOMP_INPUT_PROMPT_PLAYSTATION);
    CHECK(recomp_input_host_playstation_pad());

    /* Pressing a keyboard key switches prompt mode to Keyboard even with pad connected. */
    SDL_SetJoystickVirtualButton(third, SDL_GAMEPAD_BUTTON_SOUTH, false);
    recomp_input_host_test_set_key('Z', true);
    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(recomp_input_host_prompt_mode() == RECOMP_INPUT_PROMPT_KEYBOARD);

    /* Pressing a pad button switches prompt mode back to PlayStation. */
    recomp_input_host_test_reset_keys();
    SDL_SetJoystickVirtualButton(third, SDL_GAMEPAD_BUTTON_EAST, true);
    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(recomp_input_host_prompt_mode() == RECOMP_INPUT_PROMPT_PLAYSTATION);

    SDL_CloseJoystick(third);
    CHECK(SDL_DetachVirtualJoystick(third_id));
    recomp_input_host_test_set_pad_type(0);
    CHECK(recomp_input_host_sample(0u, &pad));
    CHECK(recomp_input_host_prompt_mode() == RECOMP_INPUT_PROMPT_KEYBOARD);

    puts("input host SDL mapping: ok");
    return 0;
}
