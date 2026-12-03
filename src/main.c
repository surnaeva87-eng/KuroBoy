#include "gb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(const char *prog) {
    printf("Usage: %s [rom.gb|rom.gbc] [options]\n", prog);
    printf("Options:\n");
    printf("  --config <file.ini>   Load custom controls & settings (default: gbc_emu.ini)\n");
    printf("  --scale <1..8>        Window integer scale factor\n");
    printf("  --palette <0..5>      DMG palette preset (0=Olive,1=Pocket,2=Cyan,3=Amber,4=SGB,5=BGB)\n");
    printf("  --effect <0..3>       Video effect (0=Clean, 1=LCD Grid, 2=Scanlines, 3=Frame Blend)\n");
    printf("  --volume <0..100>     Master audio volume percent\n");
    printf("  --no-rewind           Disable in-memory rewind ring buffer\n");
    printf("  --dmg                 Force classic DMG mode even for CGB cartridges\n");
    printf("\nHotkeys (configurable in gbc_emu.ini):\n");
    printf("  F1 : Palette   | F2 : Remap Controls | Backspace : Rewind | F4 : Video Effect\n");
    printf("  F5/F8 : Save/Load | F6 : Next Slot | F9 : ROM Picker | F12 : BMP Screenshot\n");
}

int main(int argc, char **argv) {
    GB_Config cfg;
    config_set_defaults(&cfg);

    const char *rom_path = NULL;
    const char *cfg_path = NULL;
    bool force_dmg = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            cfg_path = argv[++i];
        }
    }
    config_load(&cfg, cfg_path ? cfg_path : "gbc_emu.ini");

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            i++;
        } else if (strcmp(argv[i], "--dmg") == 0) {
            force_dmg = true;
        } else if (strcmp(argv[i], "--no-rewind") == 0) {
            cfg.rewind_enabled = false;
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            int s = atoi(argv[++i]);
            if (s >= 1 && s <= 8) cfg.scale = s;
        } else if (strcmp(argv[i], "--palette") == 0 && i + 1 < argc) {
            int p = atoi(argv[++i]);
            if (p >= 0 && p < PALETTE_COUNT) cfg.palette = (DMG_PalettePreset)p;
        } else if (strcmp(argv[i], "--effect") == 0 && i + 1 < argc) {
            int ef = atoi(argv[++i]);
            if (ef >= 0 && ef < EFFECT_COUNT) cfg.effect = (Video_Effect)ef;
        } else if (strcmp(argv[i], "--volume") == 0 && i + 1 < argc) {
            int v = atoi(argv[++i]);
            if (v >= 0 && v <= 100) cfg.volume_pct = v;
        } else if (argv[i][0] != '-') {
            rom_path = argv[i];
        }
    }
    cfg.force_dmg = force_dmg;

    GB_Core *gb = (GB_Core *)calloc(1, sizeof(GB_Core));
    if (!gb) {
        fprintf(stderr, "Failed to allocate emulator core (%zu bytes)\n", sizeof(GB_Core));
        return 1;
    }

    if (rom_path) {
        if (!gb_init(gb, rom_path, force_dmg)) {
            fprintf(stderr, "Failed to load ROM: %s\n", rom_path);
            free(gb);
            return 1;
        }
        printf("Loaded: %s | Mode: %s | MBC: %d | ROM: %u KB | RAM: %zu KB\n",
               gb->cart.title[0] ? gb->cart.title : "UNKNOWN",
               gb->cgb_mode ? "Game Boy Color" : "Game Boy (DMG)",
               gb->cart.mbc_type,
               (unsigned)(gb->cart.rom_size / 1024U),
               gb->cart.ram_size / 1024U);
    }

    int rc = sdl_frontend_run(gb, &cfg);
    gb_destroy(gb);
    free(gb);
    return rc;
}
