#include "input_host_win32.h"
#include "input_pulse_source.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif
#include <SDL3/SDL.h>

#include <ctype.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef _WIN32
static SRWLOCK bindings_lock = SRWLOCK_INIT;
#define lock_bindings() AcquireSRWLockExclusive(&bindings_lock)
#define unlock_bindings() ReleaseSRWLockExclusive(&bindings_lock)
#else
static pthread_mutex_t bindings_lock = PTHREAD_MUTEX_INITIALIZER;
#define lock_bindings() pthread_mutex_lock(&bindings_lock)
#define unlock_bindings() pthread_mutex_unlock(&bindings_lock)
#endif

enum {
    XBOX_DPAD_UP = 0x0001u,
    XBOX_DPAD_DOWN = 0x0002u,
    XBOX_DPAD_LEFT = 0x0004u,
    XBOX_DPAD_RIGHT = 0x0008u,
    XBOX_START = 0x0010u,
    XBOX_BACK = 0x0020u,
    XBOX_LEFT_THUMB = 0x0040u,
    XBOX_RIGHT_THUMB = 0x0080u,
    ANALOG_DOWN = 30u,
    KEY_CODE_COUNT = 256u,
    /* The game resends motors every frame; a stalled game stops rumbling. */
    RUMBLE_DURATION_MS = 1000u,
};

static SDL_Gamepad *pads[RECOMP_INPUT_PORT_COUNT];
static uint32_t keyboard_port;
static bool last_input_keyboard;
static bool keyboard_sampled_on_port0;
static bool keyboard_last_focused;
static RecompInputGamepad keyboard_buttons; /* what the keymap pressed in the last sample */

#ifdef RECOMP_INPUT_TEST_FOCUSED
static uint8_t test_keys[KEY_CODE_COUNT];
static bool test_focus_override;
static int test_pad_type_override;

void recomp_input_host_test_set_focused(bool value)
{
    test_focus_override = value;
}

void recomp_input_host_test_set_key(int key, bool down)
{
    if (key >= 0 && key < KEY_CODE_COUNT) test_keys[key] = down ? 1u : 0u;
}

void recomp_input_host_test_reset_keys(void)
{
    memset(test_keys, 0, sizeof test_keys);
}

void recomp_input_host_test_set_pad_type(int type)
{
    test_pad_type_override = type;
}
#endif

#ifdef _WIN32
#define KEY(virtual_key, scancode) (virtual_key)

static bool pressed(int key)
{
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

static bool focused(void)
{
    DWORD foreground_process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foreground_process);
    return foreground_process == GetCurrentProcessId();
}

static unsigned long long tick_ms(void)
{
    return GetTickCount64();
}
#else
#define KEY(virtual_key, scancode) (scancode)

/* Virtual-key codes matching Windows so private/keyboard.json is portable. */
enum {
    VK_BACK = 0x08, VK_TAB = 0x09, VK_RETURN = 0x0d, VK_SHIFT = 0x10, VK_CONTROL = 0x11,
    VK_ESCAPE = 0x1b, VK_SPACE = 0x20, VK_LEFT = 0x25, VK_UP = 0x26, VK_RIGHT = 0x27,
    VK_DOWN = 0x28,
};

/* SDL tracks the keyboard from the events the presenter pumps each frame. */
static bool pressed(int key)
{
    const bool *keyboard = SDL_GetKeyboardState(NULL);
    return keyboard != NULL && keyboard[key];
}

static bool focused(void)
{
    return SDL_GetKeyboardFocus() != NULL;
}

static unsigned long long tick_ms(void)
{
    return SDL_GetTicks();
}
#endif

static bool test_focused(void)
{
#ifdef RECOMP_INPUT_TEST_FOCUSED
    if (test_focus_override) return true;
    static int set = -1;
    if (set < 0) set = getenv("RECOMP_TEST_FOCUSED") != NULL;
    return set != 0;
#else
    return false;
#endif
}

/* Host pad buttons a binding can take, named as JSON spells them, in any case.
   SDL names face buttons by position, so Cross/Circle/Square/Triangle map to
   A/B/X/Y. */
enum {
    PAD_A, PAD_B, PAD_X, PAD_Y, PAD_BACK, PAD_START, PAD_LB, PAD_RB, PAD_LT, PAD_RT, PAD_LS, PAD_RS,
    PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_MISC, PAD_P1, PAD_P2, PAD_P3, PAD_P4, PAD_TOUCHPAD, PAD_SOURCES
};
static const struct { const char *name; int button, axis; } pad_sources[PAD_SOURCES] = {
    {"A", SDL_GAMEPAD_BUTTON_SOUTH, -1},
    {"B", SDL_GAMEPAD_BUTTON_EAST, -1},
    {"X", SDL_GAMEPAD_BUTTON_WEST, -1},
    {"Y", SDL_GAMEPAD_BUTTON_NORTH, -1},
    {"Back", SDL_GAMEPAD_BUTTON_BACK, -1},
    {"Start", SDL_GAMEPAD_BUTTON_START, -1},
    {"LB", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, -1},
    {"RB", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, -1},
    {"LT", -1, SDL_GAMEPAD_AXIS_LEFT_TRIGGER},
    {"RT", -1, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
    {"LS", SDL_GAMEPAD_BUTTON_LEFT_STICK, -1},
    {"RS", SDL_GAMEPAD_BUTTON_RIGHT_STICK, -1},
    {"Up", SDL_GAMEPAD_BUTTON_DPAD_UP, -1},
    {"Down", SDL_GAMEPAD_BUTTON_DPAD_DOWN, -1},
    {"Left", SDL_GAMEPAD_BUTTON_DPAD_LEFT, -1},
    {"Right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT, -1},
    {"Misc", SDL_GAMEPAD_BUTTON_MISC1, -1},
    {"P1", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, -1},
    {"P2", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, -1},
    {"P3", SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, -1},
    {"P4", SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, -1},
    {"Touchpad", SDL_GAMEPAD_BUTTON_TOUCHPAD, -1},
};

/* Keys a binding can take, named as private/keyboard.json spells them, in
   any case. F10 is a Windows system key and F11 toggles fullscreen, so neither
   is here. */
static const struct { uint8_t key; SDL_Scancode scancode; const char *name; } named_keys[] = {
    {0x08, SDL_SCANCODE_BACKSPACE, "Backspace"},
    {0x09, SDL_SCANCODE_TAB, "Tab"},
    {0x0d, SDL_SCANCODE_RETURN, "Enter"},
    {0x10, SDL_SCANCODE_LSHIFT, "Shift"},
    {0x11, SDL_SCANCODE_LCTRL, "Ctrl"},
    {0x1b, SDL_SCANCODE_ESCAPE, "Esc"},
    {0x20, SDL_SCANCODE_SPACE, "Space"},
    {0x25, SDL_SCANCODE_LEFT, "Left"},
    {0x26, SDL_SCANCODE_UP, "Up"},
    {0x27, SDL_SCANCODE_RIGHT, "Right"},
    {0x28, SDL_SCANCODE_DOWN, "Down"},
    {0x70, SDL_SCANCODE_F1, "F1"},
    {0x71, SDL_SCANCODE_F2, "F2"},
    {0x72, SDL_SCANCODE_F3, "F3"},
    {0x73, SDL_SCANCODE_F4, "F4"},
    {0x74, SDL_SCANCODE_F5, "F5"},
    {0x75, SDL_SCANCODE_F6, "F6"},
    {0x76, SDL_SCANCODE_F7, "F7"},
    {0x77, SDL_SCANCODE_F8, "F8"},
    {0x78, SDL_SCANCODE_F9, "F9"},
    {0x7b, SDL_SCANCODE_F12, "F12"},
};
static const char alnum_names[36][2] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C",
    "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X",
    "Y", "Z"};

/* Each pad button's key and host pad button: source[0] the key (VK code),
   source[1] the pad button, -1 for none. On DOAXBV pads LB maps to Black and
   RB maps to White; on the keyboard Q is White and W is Black. */
static struct {
    const char *name;
    uint16_t button;
    int analog;
    int defaults[2], source[2];
} bindings[RECOMP_INPUT_BIND_COUNT] = {
    {"up", XBOX_DPAD_UP, -1, {VK_UP, PAD_UP}},
    {"down", XBOX_DPAD_DOWN, -1, {VK_DOWN, PAD_DOWN}},
    {"left", XBOX_DPAD_LEFT, -1, {VK_LEFT, PAD_LEFT}},
    {"right", XBOX_DPAD_RIGHT, -1, {VK_RIGHT, PAD_RIGHT}},
    {"start", XBOX_START, -1, {VK_RETURN, PAD_START}},
    {"back", XBOX_BACK, -1, {VK_BACK, PAD_BACK}},
    {"a", 0, RECOMP_INPUT_ANALOG_A, {'Z', PAD_A}},
    {"b", 0, RECOMP_INPUT_ANALOG_B, {'X', PAD_B}},
    {"x", 0, RECOMP_INPUT_ANALOG_X, {'A', PAD_X}},
    {"y", 0, RECOMP_INPUT_ANALOG_Y, {'S', PAD_Y}},
    {"white", 0, RECOMP_INPUT_ANALOG_WHITE, {'Q', PAD_RB}},
    {"black", 0, RECOMP_INPUT_ANALOG_BLACK, {'W', PAD_LB}},
    {"ltrig", 0, RECOMP_INPUT_ANALOG_LTRIG, {'E', PAD_LT}},
    {"rtrig", 0, RECOMP_INPUT_ANALOG_RTRIG, {'R', PAD_RT}},
};

#ifndef _WIN32
static SDL_Scancode vk_to_scancode(int vk)
{
    if (vk >= 'A' && vk <= 'Z') return (SDL_Scancode)(SDL_SCANCODE_A + (vk - 'A'));
    if (vk == '0') return SDL_SCANCODE_0;
    if (vk >= '1' && vk <= '9') return (SDL_Scancode)(SDL_SCANCODE_1 + (vk - '1'));
    for (size_t i = 0; i < sizeof named_keys / sizeof named_keys[0]; ++i) {
        if (named_keys[i].key == vk) return named_keys[i].scancode;
    }
    return SDL_SCANCODE_UNKNOWN;
}
#endif

static bool vk_pressed(int vk)
{
    if (vk < 0 || vk >= KEY_CODE_COUNT) return false;
#ifdef RECOMP_INPUT_TEST_FOCUSED
    if (test_keys[vk] != 0u) return true;
#endif
#ifdef _WIN32
    return pressed(vk);
#else
    if (vk == VK_SHIFT) return pressed(SDL_SCANCODE_LSHIFT) || pressed(SDL_SCANCODE_RSHIFT);
    if (vk == VK_CONTROL) return pressed(SDL_SCANCODE_LCTRL) || pressed(SDL_SCANCODE_RCTRL);
    const SDL_Scancode sc = vk_to_scancode(vk);
    return sc != SDL_SCANCODE_UNKNOWN && pressed(sc);
#endif
}

const char *recomp_input_host_source_name(bool pad, int source)
{
    if (pad) return source >= 0 && source < PAD_SOURCES ? pad_sources[source].name : NULL;
    if (source >= 'A' && source <= 'Z') return alnum_names[source - 'A' + 10];
    if (source >= '0' && source <= '9') return alnum_names[source - '0'];
    for (size_t i = 0; i < sizeof named_keys / sizeof named_keys[0]; ++i)
        if (named_keys[i].key == source) return named_keys[i].name;
    return NULL;
}

int recomp_input_host_source(bool pad, const char *name)
{
    const int count = pad ? PAD_SOURCES : KEY_CODE_COUNT;
    for (int source = 0; name != NULL && source < count; ++source) {
        const char *known = recomp_input_host_source_name(pad, source);
        size_t i = 0;
        while (known != NULL && known[i] != '\0' &&
               tolower((unsigned char)known[i]) == tolower((unsigned char)name[i])) ++i;
        if (known != NULL && known[i] == '\0' && name[i] == '\0') return source;
    }
    return -1;
}

static void load_bindings(void)
{
    lock_bindings();
    static bool loaded;
    if (loaded) {
        unlock_bindings();
        return;
    }
    loaded = true;
    for (size_t i = 0; i < RECOMP_INPUT_BIND_COUNT; ++i)
        memcpy(bindings[i].source, bindings[i].defaults, sizeof bindings[i].source);
    unlock_bindings();
}

static void snapshot_sources(bool pad, int sources[RECOMP_INPUT_BIND_COUNT])
{
    load_bindings();
    lock_bindings();
    for (size_t i = 0; i < RECOMP_INPUT_BIND_COUNT; ++i) sources[i] = bindings[i].source[pad];
    unlock_bindings();
}

const char *recomp_input_host_binding_name(unsigned binding)
{
    return binding < RECOMP_INPUT_BIND_COUNT ? bindings[binding].name : NULL;
}

int recomp_input_host_bound(unsigned binding, bool pad)
{
    load_bindings();
    if (binding >= RECOMP_INPUT_BIND_COUNT) return -1;
    lock_bindings();
    const int source = bindings[binding].source[pad];
    unlock_bindings();
    return source;
}

void recomp_input_host_bind(unsigned binding, bool pad, int source)
{
    load_bindings();
    if (binding >= RECOMP_INPUT_BIND_COUNT) return;
    lock_bindings();
    if (source < 0) source = bindings[binding].defaults[pad];
    if (recomp_input_host_source_name(pad, source) == NULL) {
        unlock_bindings();
        return;
    }
    for (size_t i = 0; i < RECOMP_INPUT_BIND_COUNT; ++i)
        if (bindings[i].source[pad] == source) bindings[i].source[pad] = bindings[binding].source[pad];
    bindings[binding].source[pad] = source;
    unlock_bindings();
}

void recomp_input_host_load_bindings(bool pad, const int sources[RECOMP_INPUT_BIND_COUNT],
    const bool given[RECOMP_INPUT_BIND_COUNT])
{
    load_bindings();
    lock_bindings();
    for (size_t i = 0; i < RECOMP_INPUT_BIND_COUNT; ++i) {
        if (!given[i]) {
            bindings[i].source[pad] = bindings[i].defaults[pad];
        } else if (sources[i] < 0 || recomp_input_host_source_name(pad, sources[i]) != NULL) {
            bindings[i].source[pad] = sources[i];
        }
    }
    /* A source given to one button leaves the button that had it by default. */
    for (size_t i = 0; i < RECOMP_INPUT_BIND_COUNT; ++i)
        for (size_t j = 0; j < RECOMP_INPUT_BIND_COUNT; ++j)
            if (!given[i] && given[j] && bindings[j].source[pad] >= 0 &&
                bindings[i].source[pad] == bindings[j].source[pad])
                bindings[i].source[pad] = -1;
    unlock_bindings();
}

void recomp_input_host_keyboard_buttons(RecompInputGamepad *pressed_buttons)
{
    if (pressed_buttons != NULL) *pressed_buttons = keyboard_buttons;
}

void recomp_input_host_set_keyboard_port(uint32_t port)
{
    if (port >= RECOMP_INPUT_PORT_COUNT) return;
    lock_bindings();
    keyboard_port = port;
    unlock_bindings();
}

uint32_t recomp_input_host_keyboard_port(void)
{
    lock_bindings();
    const uint32_t port = keyboard_port;
    unlock_bindings();
    return port;
}

static SDL_Gamepad *active_pad(void)
{
    for (uint32_t port = 0u; port < RECOMP_INPUT_PORT_COUNT; ++port)
        if (pads[port] != NULL) return pads[port];
    return NULL;
}

static SDL_GamepadType pad_type(SDL_Gamepad *pad)
{
#ifdef RECOMP_INPUT_TEST_FOCUSED
    if (pad != NULL && test_pad_type_override != 0) {
        if (test_pad_type_override == 1) return SDL_GAMEPAD_TYPE_XBOX360;
        if (test_pad_type_override == 2) return SDL_GAMEPAD_TYPE_PS4;
        if (test_pad_type_override == 3) return SDL_GAMEPAD_TYPE_PS5;
    }
#endif
    return pad != NULL ? SDL_GetGamepadType(pad) : SDL_GAMEPAD_TYPE_UNKNOWN;
}

static bool playstation_type(SDL_GamepadType type)
{
    return type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
}

bool recomp_input_host_playstation_pad(void)
{
    return playstation_type(pad_type(active_pad()));
}

RecompInputPromptMode recomp_input_host_prompt_mode(void)
{
    SDL_Gamepad *pad = active_pad();
    if (pad == NULL || last_input_keyboard) return RECOMP_INPUT_PROMPT_KEYBOARD;
    return playstation_type(pad_type(pad)) ? RECOMP_INPUT_PROMPT_PLAYSTATION : RECOMP_INPUT_PROMPT_XBOX;
}

static bool trace_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) enabled = getenv("RECOMP_INPUT_TRACE") != NULL;
    return enabled != 0;
}

/* SDL starts lazily on the guest thread that polls it. There is no SDL event
   loop; SDL_UpdateGamepads pumps it. A new gamepad takes the lowest free port
   and keeps it until it disconnects. */
static void update_pads(void)
{
    static bool initialized;

    if (!initialized) {
        initialized = true;
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        if (!SDL_Init(SDL_INIT_GAMEPAD)) {
            fprintf(stderr, "recomp input: SDL gamepad init failed: %s\n", SDL_GetError());
        }
        SDL_SetJoystickEventsEnabled(false);
        SDL_SetGamepadEventsEnabled(false);
    }
    SDL_UpdateGamepads();
    for (uint32_t port = 0u; port < RECOMP_INPUT_PORT_COUNT; ++port) {
        if (pads[port] != NULL && !SDL_GamepadConnected(pads[port])) {
            SDL_CloseGamepad(pads[port]);
            pads[port] = NULL;
        }
    }
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; ids != NULL && i < count; ++i) {
        uint32_t free_port = RECOMP_INPUT_PORT_COUNT;
        bool open = false;
        for (uint32_t port = 0u; port < RECOMP_INPUT_PORT_COUNT; ++port) {
            if (pads[port] == NULL) {
                if (free_port == RECOMP_INPUT_PORT_COUNT) free_port = port;
            } else if (SDL_GetGamepadID(pads[port]) == ids[i]) {
                open = true;
            }
        }
        if (!open && free_port < RECOMP_INPUT_PORT_COUNT) {
            pads[free_port] = SDL_OpenGamepad(ids[i]);
            if (pads[free_port] != NULL) {
                fprintf(stderr, "recomp input: gamepad '%s' on port=%u\n",
                    SDL_GetGamepadName(pads[free_port]), (unsigned)free_port);
            }
        }
    }
    SDL_free(ids);
}

void recomp_input_host_set_vibration(
    uint32_t port,
    uint16_t left_motor,
    uint16_t right_motor)
{
    static uint32_t traced[RECOMP_INPUT_PORT_COUNT];
    uint32_t motors = (uint32_t)left_motor << 16 | right_motor;

    if (port >= RECOMP_INPUT_PORT_COUNT || pads[port] == NULL) {
        return;
    }
    /* SDL sends only changed values and keeps a held value alive. */
    bool sent = SDL_RumbleGamepad(pads[port], left_motor, right_motor, RUMBLE_DURATION_MS);
    if (trace_enabled() && traced[port] != motors) {
        traced[port] = motors;
        fprintf(stderr, "recomp input: vibration port=%u left=%u right=%u sent=%u\n",
            (unsigned)port, (unsigned)left_motor, (unsigned)right_motor, (unsigned)sent);
    }
}

void recomp_input_host_stop_vibration(void)
{
    for (uint32_t port = 0u; port < RECOMP_INPUT_PORT_COUNT; ++port) {
        recomp_input_host_set_vibration(port, 0u, 0u);
    }
}

static void trace_sample(
    const RecompInputGamepad *pad, SDL_Gamepad *host, bool is_focused)
{
    static bool seen;
    static unsigned lines;
    static RecompInputGamepad previous;
    static SDL_JoystickID previous_id;
    static bool previous_focused;
    if (!trace_enabled() || lines >= 4096u) return;
    SDL_JoystickID id = host != NULL ? SDL_GetGamepadID(host) : 0;
    if (seen && memcmp(&previous, pad, sizeof previous) == 0 &&
        previous_id == id && previous_focused == is_focused) return;
    const char *host_name = host != NULL ? SDL_GetGamepadName(host) : NULL;
    fprintf(stderr,
        "[DEBUG-r501-input] tick_ms=%llu pad='%s' focused=%u"
        " digital=%04x analog=%02x,%02x,%02x,%02x,%02x,%02x,%02x,%02x"
        " axes=%d,%d,%d,%d\n",
        tick_ms(), host_name != NULL ? host_name : "none",
        is_focused ? 1u : 0u,
        (unsigned)pad->buttons, pad->analog_buttons[0], pad->analog_buttons[1],
        pad->analog_buttons[2], pad->analog_buttons[3], pad->analog_buttons[4],
        pad->analog_buttons[5], pad->analog_buttons[6], pad->analog_buttons[7],
        pad->thumb_lx, pad->thumb_ly, pad->thumb_rx, pad->thumb_ry);
    previous = *pad;
    previous_id = id;
    previous_focused = is_focused;
    seen = true;
    ++lines;
}

/* How far a host pad button is pressed: 0 or 0xff, or 0..0xff for a trigger. */
static uint8_t source_value(SDL_Gamepad *gamepad, int source)
{
    if (source < 0 || source >= PAD_SOURCES) return 0u;
    /* SDL triggers are 0..32767; the guest expects 0..255. */
    if (pad_sources[source].axis >= 0)
        return (uint8_t)(SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)pad_sources[source].axis) >> 7);
    return SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)pad_sources[source].button) ? 0xffu : 0u;
}

/* SDL Y axes point down; XInput Y axes point up. */
static int16_t up_axis(SDL_Gamepad *gamepad, SDL_GamepadAxis axis)
{
    int16_t down = SDL_GetGamepadAxis(gamepad, axis);
    return down == INT16_MIN ? INT16_MAX : (int16_t)-down;
}

static void read_pad(SDL_Gamepad *host, RecompInputGamepad *gamepad)
{
    int sources[RECOMP_INPUT_BIND_COUNT];
    snapshot_sources(true, sources);
    if (SDL_GetGamepadButton(host, SDL_GAMEPAD_BUTTON_LEFT_STICK)) gamepad->buttons |= XBOX_LEFT_THUMB;
    if (SDL_GetGamepadButton(host, SDL_GAMEPAD_BUTTON_RIGHT_STICK)) gamepad->buttons |= XBOX_RIGHT_THUMB;
    for (size_t i = 0; i < RECOMP_INPUT_BIND_COUNT; ++i) {
        const uint8_t value = source_value(host, sources[i]);
        if (bindings[i].button != 0u) {
            if (value > ANALOG_DOWN) gamepad->buttons |= bindings[i].button;
        } else if (value > gamepad->analog_buttons[bindings[i].analog]) {
            gamepad->analog_buttons[bindings[i].analog] = value;
        }
    }
    gamepad->thumb_lx = SDL_GetGamepadAxis(host, SDL_GAMEPAD_AXIS_LEFTX);
    gamepad->thumb_ly = up_axis(host, SDL_GAMEPAD_AXIS_LEFTY);
    gamepad->thumb_rx = SDL_GetGamepadAxis(host, SDL_GAMEPAD_AXIS_RIGHTX);
    gamepad->thumb_ry = up_axis(host, SDL_GAMEPAD_AXIS_RIGHTY);
}

static bool pad_has_input(const RecompInputGamepad *gamepad)
{
    if (gamepad->buttons != 0u) return true;
    for (unsigned i = 0u; i < RECOMP_INPUT_ANALOG_BUTTON_COUNT; ++i)
        if (gamepad->analog_buttons[i] > ANALOG_DOWN) return true;
    return gamepad->thumb_lx > 16000 || gamepad->thumb_lx < -16000 ||
        gamepad->thumb_ly > 16000 || gamepad->thumb_ly < -16000 ||
        gamepad->thumb_rx > 16000 || gamepad->thumb_rx < -16000 ||
        gamepad->thumb_ry > 16000 || gamepad->thumb_ry < -16000;
}

static bool sample_keyboard(void)
{
    memset(&keyboard_buttons, 0, sizeof keyboard_buttons);
    if (!focused() && !test_focused()) {
        keyboard_last_focused = false;
        return false;
    }
    keyboard_last_focused = true;
    int sources[RECOMP_INPUT_BIND_COUNT];
    snapshot_sources(false, sources);
    for (size_t i = 0; i < RECOMP_INPUT_BIND_COUNT; ++i) {
        if (sources[i] < 0 || !vk_pressed(sources[i])) continue;
        if (bindings[i].button != 0u) keyboard_buttons.buttons |= bindings[i].button;
        else keyboard_buttons.analog_buttons[bindings[i].analog] = 0xffu;
    }
    if (pad_has_input(&keyboard_buttons)) last_input_keyboard = true;
    return true;
}

bool recomp_input_host_pad_connected(uint32_t port)
{
    return port < RECOMP_INPUT_PORT_COUNT && pads[port] != NULL;
}

bool recomp_input_host_sample(uint32_t port, RecompInputGamepad *gamepad)
{
    if (gamepad == NULL || port >= RECOMP_INPUT_PORT_COUNT) {
        return false;
    }
    memset(gamepad, 0, sizeof *gamepad);
    update_pads();
    SDL_Gamepad *host = pads[port];
    if (host != NULL) {
        read_pad(host, gamepad);
        if (pad_has_input(gamepad)) last_input_keyboard = false;
    }
    const uint32_t kb_port = recomp_input_host_keyboard_port();
    if (port == 0u) {
        sample_keyboard();
        keyboard_sampled_on_port0 = kb_port != 0u;
    } else if (port == kb_port) {
        if (!keyboard_sampled_on_port0) sample_keyboard();
        keyboard_sampled_on_port0 = false;
    }
    if (port != kb_port) {
        if (port == 0u) trace_sample(gamepad, host, keyboard_last_focused);
        return host != NULL;
    }
    if (keyboard_last_focused) {
        gamepad->buttons |= keyboard_buttons.buttons;
        for (unsigned i = 0u; i < RECOMP_INPUT_ANALOG_BUTTON_COUNT; ++i)
            gamepad->analog_buttons[i] |= keyboard_buttons.analog_buttons[i];
    }
    if (port == 0u) trace_sample(gamepad, host, keyboard_last_focused);
    return true;
}

bool recomp_input_host_key(RecompInputHostKey key)
{
    switch (key) {
    case RECOMP_INPUT_HOST_KEY_F1: return focused() && pressed(KEY(VK_F1, SDL_SCANCODE_F1));
    case RECOMP_INPUT_HOST_KEY_F12: return focused() && pressed(KEY(VK_F12, SDL_SCANCODE_F12));
    case RECOMP_INPUT_HOST_KEY_W: return focused() && pressed(KEY('W', SDL_SCANCODE_W));
    case RECOMP_INPUT_HOST_KEY_A: return focused() && pressed(KEY('A', SDL_SCANCODE_A));
    case RECOMP_INPUT_HOST_KEY_S: return focused() && pressed(KEY('S', SDL_SCANCODE_S));
    case RECOMP_INPUT_HOST_KEY_D: return focused() && pressed(KEY('D', SDL_SCANCODE_D));
    case RECOMP_INPUT_HOST_KEY_Q: return focused() && pressed(KEY('Q', SDL_SCANCODE_Q));
    case RECOMP_INPUT_HOST_KEY_E: return focused() && pressed(KEY('E', SDL_SCANCODE_E));
    case RECOMP_INPUT_HOST_KEY_R: return focused() && pressed(KEY('R', SDL_SCANCODE_R));
    case RECOMP_INPUT_HOST_KEY_Z: return focused() && pressed(KEY('Z', SDL_SCANCODE_Z));
    case RECOMP_INPUT_HOST_KEY_X: return focused() && pressed(KEY('X', SDL_SCANCODE_X));
    case RECOMP_INPUT_HOST_KEY_C: return focused() && pressed(KEY('C', SDL_SCANCODE_C));
    case RECOMP_INPUT_HOST_KEY_P: return focused() && pressed(KEY('P', SDL_SCANCODE_P));
    case RECOMP_INPUT_HOST_KEY_H: return focused() && pressed(KEY('H', SDL_SCANCODE_H));
    case RECOMP_INPUT_HOST_KEY_PERIOD: return focused() && pressed(KEY(VK_OEM_PERIOD, SDL_SCANCODE_PERIOD));
    case RECOMP_INPUT_HOST_KEY_LEFT_BRACKET: return focused() && pressed(KEY(VK_OEM_4, SDL_SCANCODE_LEFTBRACKET));
    case RECOMP_INPUT_HOST_KEY_RIGHT_BRACKET: return focused() && pressed(KEY(VK_OEM_6, SDL_SCANCODE_RIGHTBRACKET));
    case RECOMP_INPUT_HOST_KEY_BACKSLASH: return focused() && pressed(KEY(VK_OEM_5, SDL_SCANCODE_BACKSLASH));
    case RECOMP_INPUT_HOST_KEY_MINUS: return focused() && pressed(KEY(VK_OEM_MINUS, SDL_SCANCODE_MINUS));
    case RECOMP_INPUT_HOST_KEY_EQUALS: return focused() && pressed(KEY(VK_OEM_PLUS, SDL_SCANCODE_EQUALS));
    case RECOMP_INPUT_HOST_KEY_UP: return focused() && pressed(KEY(VK_UP, SDL_SCANCODE_UP));
    case RECOMP_INPUT_HOST_KEY_DOWN: return focused() && pressed(KEY(VK_DOWN, SDL_SCANCODE_DOWN));
    case RECOMP_INPUT_HOST_KEY_LEFT: return focused() && pressed(KEY(VK_LEFT, SDL_SCANCODE_LEFT));
    case RECOMP_INPUT_HOST_KEY_RIGHT: return focused() && pressed(KEY(VK_RIGHT, SDL_SCANCODE_RIGHT));
    case RECOMP_INPUT_HOST_KEY_SHIFT:
        return focused() && (pressed(KEY(VK_LSHIFT, SDL_SCANCODE_LSHIFT)) ||
            pressed(KEY(VK_RSHIFT, SDL_SCANCODE_RSHIFT)));
    case RECOMP_INPUT_HOST_KEY_CONTROL:
        return focused() && (pressed(KEY(VK_LCONTROL, SDL_SCANCODE_LCTRL)) ||
            pressed(KEY(VK_RCONTROL, SDL_SCANCODE_RCTRL)));
    case RECOMP_INPUT_HOST_KEY_BACKSPACE: return focused() && pressed(KEY(VK_BACK, SDL_SCANCODE_BACKSPACE));
    case RECOMP_INPUT_HOST_KEY_COUNT: break;
    }
    return false;
}

bool recomp_input_host_mouse_drag(float *dx, float *dy)
{
    static bool dragging;
    static float last_x, last_y;
    float x = 0.0f, y = 0.0f;
    bool held = false;

    *dx = *dy = 0.0f;
    if (focused()) {
#ifdef _WIN32
        /* GetAsyncKeyState reads physical buttons; swapped buttons put the
           logical right one on the left. */
        const int right = GetSystemMetrics(SM_SWAPBUTTON) ? VK_LBUTTON : VK_RBUTTON;
        POINT point = {0, 0};
        held = pressed(right) && GetCursorPos(&point);
        if (held && !dragging) {
            /* A drag starts only over the game's client area. */
            HWND window = GetForegroundWindow();
            POINT client = point;
            RECT area;
            held = ScreenToClient(window, &client) && GetClientRect(window, &area) &&
                PtInRect(&area, client);
        }
        x = (float)point.x;
        y = (float)point.y;
#else
        held = (SDL_GetMouseState(&x, &y) & SDL_BUTTON_RMASK) != 0u;
#endif
    }
    if (held && dragging) {
        *dx = x - last_x;
        *dy = y - last_y;
    }
    dragging = held;
    last_x = x;
    last_y = y;
    return held;
}
