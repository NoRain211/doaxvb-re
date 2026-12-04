/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "keyboard_settings.h"

#include "input_host_win32.h"
#include "settings_file.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

void recomp_keyboard_settings_load_file(const char *path)
{
    std::string content;
    if (path == nullptr || *path == '\0' || !recomp_settings_read(path, &content)) return;
    RecompSettingsEntries entries;
    if (!recomp_settings_parse(content, &entries)) {
        std::fprintf(stderr, "recomp keyboard: %s is not a JSON object; the defaults stay\n", path);
        return;
    }
    int sources[RECOMP_INPUT_BIND_COUNT] = {};
    bool given[RECOMP_INPUT_BIND_COUNT] = {};
    for (const auto &[key, value] : entries) {
        unsigned binding = 0u;
        while (binding < RECOMP_INPUT_BIND_COUNT && key != recomp_input_host_binding_name(binding)) ++binding;
        const bool unbound = value == "\"\"";
        std::string name;
        const int source = !unbound && recomp_settings_string(value, &name)
            ? recomp_input_host_source(false, name.c_str()) : -1;
        if (binding == RECOMP_INPUT_BIND_COUNT || (!unbound && source < 0)) {
            std::fprintf(stderr, "recomp keyboard: %s: cannot bind %s to %s\n", path, key.c_str(), value.c_str());
            continue;
        }
        sources[binding] = source;
        given[binding] = true;
    }
    recomp_input_host_load_bindings(false, sources, given);
}

void recomp_keyboard_settings_load(void)
{
    recomp_keyboard_settings_load_file(std::getenv("RECOMP_KEYBOARD_SETTINGS"));
}

bool recomp_keyboard_settings_save_file(const char *path)
{
    if (path == nullptr || *path == '\0') return false;
    std::string out = "{\n";
    for (unsigned binding = 0u; binding < RECOMP_INPUT_BIND_COUNT; ++binding) {
        const char *name = recomp_input_host_source_name(false, recomp_input_host_bound(binding, false));
        out += std::string("  \"") + recomp_input_host_binding_name(binding) + "\": \"" +
            (name != nullptr ? name : "") + "\"" + (binding + 1u < RECOMP_INPUT_BIND_COUNT ? ",\n" : "\n");
    }
    out += "}\n";
    if (recomp_settings_write(path, out)) return true;
    std::fprintf(stderr, "recomp keyboard: cannot save %s\n", path);
    return false;
}

void recomp_keyboard_settings_apply_port_env(void)
{
    const char *raw = std::getenv("RECOMP_KEYBOARD_PORT");
    if (raw == nullptr || *raw == '\0') return;
    if (std::strlen(raw) == 1u && raw[0] >= '0' && raw[0] < '0' + static_cast<char>(RECOMP_INPUT_PORT_COUNT)) {
        recomp_input_host_set_keyboard_port(static_cast<uint32_t>(raw[0] - '0'));
        return;
    }
    std::fprintf(stderr, "recomp keyboard: ignoring invalid RECOMP_KEYBOARD_PORT '%s' (expected 0..3)\n", raw);
}
