#include "gb.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_str(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

void config_set_defaults(GB_Config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    copy_str(cfg->key_buttons[BTN_RIGHT],  32, "Right");
    copy_str(cfg->key_buttons[BTN_LEFT],   32, "Left");
    copy_str(cfg->key_buttons[BTN_UP],     32, "Up");
    copy_str(cfg->key_buttons[BTN_DOWN],   32, "Down");
    copy_str(cfg->key_buttons[BTN_A],      32, "X");
    copy_str(cfg->key_buttons[BTN_B],      32, "Z");
    copy_str(cfg->key_buttons[BTN_SELECT], 32, "Right Shift");
    copy_str(cfg->key_buttons[BTN_START],  32, "Return");

    copy_str(cfg->key_turbo,      32, "Tab");
    copy_str(cfg->key_pause,      32, "P");
    copy_str(cfg->key_mute,       32, "M");
    copy_str(cfg->key_palette,    32, "F1");
    copy_str(cfg->key_remap,      32, "F2");
    copy_str(cfg->key_rewind,     32, "Backspace");
    copy_str(cfg->key_effect,     32, "F4");
    copy_str(cfg->key_save,       32, "F5");
    copy_str(cfg->key_slot_next,  32, "F6");
    copy_str(cfg->key_load,       32, "F8");
    copy_str(cfg->key_screenshot, 32, "F12");
    copy_str(cfg->key_frame_step, 32, ".");
    copy_str(cfg->key_reset,      32, "R");
    copy_str(cfg->key_quit,       32, "Escape");

    cfg->scale = 4;
    cfg->palette = PALETTE_DMG_CLASSIC;
    cfg->effect = EFFECT_NONE;
    cfg->volume_pct = 80;
    cfg->gamepad_deadzone = 8000;
    cfg->rewind_enabled = true;
    cfg->vsync = true;
    copy_str(cfg->ini_path, sizeof(cfg->ini_path), "gbc_emu.ini");
}

static char *trim_ws(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

bool config_load(GB_Config *cfg, const char *path) {
    if (path && path[0]) {
        copy_str(cfg->ini_path, sizeof(cfg->ini_path), path);
    }
    FILE *f = fopen(cfg->ini_path, "r");
    if (!f) return false;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *s = trim_ws(line);
        if (s[0] == '\0' || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;

        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim_ws(s);
        char *val = trim_ws(eq + 1);

        if (strcmp(key, "right") == 0) copy_str(cfg->key_buttons[BTN_RIGHT], 32, val);
        else if (strcmp(key, "left") == 0) copy_str(cfg->key_buttons[BTN_LEFT], 32, val);
        else if (strcmp(key, "up") == 0) copy_str(cfg->key_buttons[BTN_UP], 32, val);
        else if (strcmp(key, "down") == 0) copy_str(cfg->key_buttons[BTN_DOWN], 32, val);
        else if (strcmp(key, "a") == 0) copy_str(cfg->key_buttons[BTN_A], 32, val);
        else if (strcmp(key, "b") == 0) copy_str(cfg->key_buttons[BTN_B], 32, val);
        else if (strcmp(key, "select") == 0) copy_str(cfg->key_buttons[BTN_SELECT], 32, val);
        else if (strcmp(key, "start") == 0) copy_str(cfg->key_buttons[BTN_START], 32, val);
        else if (strcmp(key, "turbo") == 0) copy_str(cfg->key_turbo, 32, val);
        else if (strcmp(key, "pause") == 0) copy_str(cfg->key_pause, 32, val);
        else if (strcmp(key, "mute") == 0) copy_str(cfg->key_mute, 32, val);
        else if (strcmp(key, "palette_key") == 0) copy_str(cfg->key_palette, 32, val);
        else if (strcmp(key, "remap_key") == 0) copy_str(cfg->key_remap, 32, val);
        else if (strcmp(key, "rewind") == 0) copy_str(cfg->key_rewind, 32, val);
        else if (strcmp(key, "effect_key") == 0) copy_str(cfg->key_effect, 32, val);
        else if (strcmp(key, "save_state") == 0) copy_str(cfg->key_save, 32, val);
        else if (strcmp(key, "slot_next") == 0) copy_str(cfg->key_slot_next, 32, val);
        else if (strcmp(key, "load_state") == 0) copy_str(cfg->key_load, 32, val);
        else if (strcmp(key, "screenshot") == 0) copy_str(cfg->key_screenshot, 32, val);
        else if (strcmp(key, "frame_step") == 0) copy_str(cfg->key_frame_step, 32, val);
        else if (strcmp(key, "reset") == 0) copy_str(cfg->key_reset, 32, val);
        else if (strcmp(key, "quit") == 0) copy_str(cfg->key_quit, 32, val);
        else if (strcmp(key, "scale") == 0) {
            int v = atoi(val);
            if (v >= 1 && v <= 8) cfg->scale = v;
        } else if (strcmp(key, "palette") == 0) {
            int v = atoi(val);
            if (v >= 0 && v < PALETTE_COUNT) cfg->palette = (DMG_PalettePreset)v;
        } else if (strcmp(key, "effect") == 0) {
            int v = atoi(val);
            if (v >= 0 && v < EFFECT_COUNT) cfg->effect = (Video_Effect)v;
        } else if (strcmp(key, "volume") == 0) {
            int v = atoi(val);
            if (v >= 0 && v <= 100) cfg->volume_pct = v;
        } else if (strcmp(key, "deadzone") == 0) {
            int v = atoi(val);
            if (v >= 1000 && v <= 28000) cfg->gamepad_deadzone = v;
        } else if (strcmp(key, "rewind_enabled") == 0) {
            cfg->rewind_enabled = (atoi(val) != 0);
        } else if (strcmp(key, "vsync") == 0) {
            cfg->vsync = (atoi(val) != 0);
        }
    }

    fclose(f);
    return true;
}

bool config_save(const GB_Config *cfg, const char *path) {
    const char *target = (path && path[0]) ? path : cfg->ini_path;
    FILE *f = fopen(target, "w");
    if (!f) return false;

    fprintf(f, "# GBC Emulator C11 Configuration (SDL2 Scancode Names)\n\n");
    fprintf(f, "[controls]\n");
    fprintf(f, "right=%s\n", cfg->key_buttons[BTN_RIGHT]);
    fprintf(f, "left=%s\n", cfg->key_buttons[BTN_LEFT]);
    fprintf(f, "up=%s\n", cfg->key_buttons[BTN_UP]);
    fprintf(f, "down=%s\n", cfg->key_buttons[BTN_DOWN]);
    fprintf(f, "a=%s\n", cfg->key_buttons[BTN_A]);
    fprintf(f, "b=%s\n", cfg->key_buttons[BTN_B]);
    fprintf(f, "select=%s\n", cfg->key_buttons[BTN_SELECT]);
    fprintf(f, "start=%s\n\n", cfg->key_buttons[BTN_START]);

    fprintf(f, "[hotkeys]\n");
    fprintf(f, "turbo=%s\n", cfg->key_turbo);
    fprintf(f, "pause=%s\n", cfg->key_pause);
    fprintf(f, "mute=%s\n", cfg->key_mute);
    fprintf(f, "palette_key=%s\n", cfg->key_palette);
    fprintf(f, "remap_key=%s\n", cfg->key_remap);
    fprintf(f, "rewind=%s\n", cfg->key_rewind);
    fprintf(f, "effect_key=%s\n", cfg->key_effect);
    fprintf(f, "save_state=%s\n", cfg->key_save);
    fprintf(f, "slot_next=%s\n", cfg->key_slot_next);
    fprintf(f, "load_state=%s\n", cfg->key_load);
    fprintf(f, "screenshot=%s\n", cfg->key_screenshot);
    fprintf(f, "frame_step=%s\n", cfg->key_frame_step);
    fprintf(f, "reset=%s\n", cfg->key_reset);
    fprintf(f, "quit=%s\n\n", cfg->key_quit);

    fprintf(f, "[video_audio]\n");
    fprintf(f, "scale=%d\n", cfg->scale);
    fprintf(f, "palette=%d\n", (int)cfg->palette);
    fprintf(f, "effect=%d\n", (int)cfg->effect);
    fprintf(f, "volume=%d\n", cfg->volume_pct);
    fprintf(f, "deadzone=%d\n", cfg->gamepad_deadzone);
    fprintf(f, "rewind_enabled=%d\n", cfg->rewind_enabled ? 1 : 0);
    fprintf(f, "vsync=%d\n", cfg->vsync ? 1 : 0);

    fclose(f);
    return true;
}
