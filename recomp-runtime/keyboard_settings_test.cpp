/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "input_host_win32.h"
#include "keyboard_settings.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); return 1; } } while (0)

namespace {

void setEnv(const char *name, const char *value)
{
#ifdef _WIN32
    _putenv_s(name, value != nullptr ? value : "");
#else
    if (value != nullptr && *value != '\0') setenv(name, value, 1);
    else unsetenv(name);
#endif
}

struct TempDir {
    std::filesystem::path path;
    TempDir()
    {
        path = std::filesystem::temp_directory_path() / "doaxbv-keyboard-settings-test";
        std::error_code error;
        std::filesystem::remove_all(path, error);
        std::filesystem::create_directories(path, error);
    }
    ~TempDir()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

} // namespace

int main()
{
    TempDir temp;
    const auto file = temp.path / "keyboard.json";

    /* Missing file keeps default bindings. */
    recomp_keyboard_settings_load_file(file.string().c_str());
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 'Z');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_B, false) == 'X');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_WHITE, false) == 'Q');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_BLACK, false) == 'W');

    /* Partial file with key swap, unbound entry, and invalid entries. */
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << "{\n"
               "  \"a\": \"Space\",\n"
               "  \"b\": \"z\",\n"
               "  \"y\": \"\",\n"
               "  \"unknown\": \"K\",\n"
               "  \"x\": \"InvalidKey\"\n"
               "}\n";
    }
    recomp_keyboard_settings_load_file(file.string().c_str());
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 0x20);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_B, false) == 'Z');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_Y, false) == -1);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_X, false) == 'A');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_START, false) == 0x0d);

    /* Save round-trip writes all 14 entries and reloads identically. */
    const auto saved = temp.path / "saved.json";
    CHECK(recomp_keyboard_settings_save_file(saved.string().c_str()));
    recomp_input_host_bind(RECOMP_INPUT_BIND_A, false, 'J');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 'J');
    setEnv("RECOMP_KEYBOARD_SETTINGS", saved.string().c_str());
    recomp_keyboard_settings_load();
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 0x20);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_B, false) == 'Z');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_Y, false) == -1);

    /* UTF-8 BOM (as Windows PowerShell 5 writes) parses cleanly. */
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        const char bom[3] = {static_cast<char>(0xef), static_cast<char>(0xbb), static_cast<char>(0xbf)};
        out.write(bom, 3);
        out << "{\"a\": \"J\", \"ltrig\": \"Shift\"}\n";
    }
    recomp_keyboard_settings_load_file(file.string().c_str());
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 'J');
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_LTRIG, false) == 0x10);
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_B, false) == 'X'); /* unspecified restored to default */

    /* Malformed JSON leaves previous bindings untouched. */
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << "[not an object]\n";
    }
    recomp_keyboard_settings_load_file(file.string().c_str());
    CHECK(recomp_input_host_bound(RECOMP_INPUT_BIND_A, false) == 'J');

    /* RECOMP_KEYBOARD_PORT environment variable parsing. */
    recomp_input_host_set_keyboard_port(0u);
    setEnv("RECOMP_KEYBOARD_PORT", "2");
    recomp_keyboard_settings_apply_port_env();
    CHECK(recomp_input_host_keyboard_port() == 2u);

    setEnv("RECOMP_KEYBOARD_PORT", "3");
    recomp_keyboard_settings_apply_port_env();
    CHECK(recomp_input_host_keyboard_port() == 3u);

    setEnv("RECOMP_KEYBOARD_PORT", "4");
    recomp_keyboard_settings_apply_port_env();
    CHECK(recomp_input_host_keyboard_port() == 3u);

    setEnv("RECOMP_KEYBOARD_PORT", "abc");
    recomp_keyboard_settings_apply_port_env();
    CHECK(recomp_input_host_keyboard_port() == 3u);

    setEnv("RECOMP_KEYBOARD_PORT", "0");
    recomp_keyboard_settings_apply_port_env();
    CHECK(recomp_input_host_keyboard_port() == 0u);

    setEnv("RECOMP_KEYBOARD_SETTINGS", "");
    setEnv("RECOMP_KEYBOARD_PORT", "");
    std::puts("keyboard settings: ok");
    return 0;
}
