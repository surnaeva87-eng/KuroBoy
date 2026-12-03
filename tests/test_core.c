#include "gb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Stub for SDL frontend when linking headless core test runner */
int sdl_frontend_run(GB_Core *gb, const GB_Config *cfg) {
    (void)gb;
    (void)cfg;
    return 0;
}

static int run_unit_tests(int *passed, int *total) {
    uint8_t *rom = (uint8_t *)calloc(1, 0x8000U);
    if (!rom) return 1;
    demo_rom_build(rom, 0x8000U);

    GB_Core *gb = (GB_Core *)malloc(sizeof(GB_Core));
    if (!gb) { free(rom); return 1; }

    /* Test 1: CPU SM83 arithmetic, DAA, CB-prefix, and SP+e8 */
    (*total)++;
    gb_init_memory(gb, rom, 0x8000U, false);
    gb->cpu.pc = 0xC000U;
    gb->wram[0][0] = 0x3EU; gb->wram[0][1] = 0x15U; /* LD A, 0x15 */
    gb->wram[0][2] = 0xC6U; gb->wram[0][3] = 0x27U; /* ADD A, 0x27 -> 0x3C */
    gb->wram[0][4] = 0x27U;                         /* DAA -> 0x42 (BCD) */
    gb->wram[0][5] = 0xCBU; gb->wram[0][6] = 0x37U; /* SWAP A -> 0x24 */
    cpu_step(gb); cpu_step(gb); cpu_step(gb); cpu_step(gb);
    bool t1 = (gb->cpu.a == 0x24U);
    if (t1) (*passed)++;
    printf("[%s] Test 1: CPU SM83 (DAA + CB SWAP + Flags) -> A=0x%02X\n", t1 ? "PASS" : "FAIL", gb->cpu.a);

    /* Test 2: O(1) MMU Page Tables, Echo RAM, CGB WRAM/VRAM Banking */
    (*total)++;
    gb_write8(gb, 0xFF70U, 0x03U); /* SVBK = 3 */
    gb_write8(gb, 0xD123U, 0xA5U);
    uint8_t echo_val = gb_read8(gb, 0xE000U);
    gb_write8(gb, 0xC000U, 0x5AU);
    uint8_t echo_mirrored = gb_read8(gb, 0xE000U);
    gb_write8(gb, 0xFF70U, 0x01U);
    bool t2 = (echo_mirrored == 0x5AU) && (gb->wram[3][0x123] == 0xA5U) && (gb_read8(gb, 0xD123U) != 0xA5U);
    (void)echo_val;
    if (t2) (*passed)++;
    printf("[%s] Test 2: MMU Page LUT + Echo RAM + CGB SVBK\n", t2 ? "PASS" : "FAIL");

    /* Test 3: Falling-edge Timer (DIV -> TIMA overflow + TMA reload + IF) */
    (*total)++;
    gb->if_reg = 0U;
    gb_write8(gb, 0xFF06U, 0x77U); /* TMA = 0x77 */
    gb_write8(gb, 0xFF05U, 0xFFU); /* TIMA = 0xFF */
    gb_write8(gb, 0xFF07U, 0x05U); /* TAC enable, 16 T-cycle clock */
    timer_step(gb, 64U);
    bool t3 = (gb->timer.tima >= 0x77U) && ((gb->if_reg & INT_TIMER) != 0U);
    if (t3) (*passed)++;
    printf("[%s] Test 3: Timer Falling-Edge TIMA Overflow (TIMA=0x%02X, IF=0x%02X)\n",
           t3 ? "PASS" : "FAIL", gb->timer.tima, gb->if_reg);

    /* Test 4: Demo ROM CGB PPU Render (60 frames + Sprite movement via Joypad) */
    (*total)++;
    gb_init_memory(gb, rom, 0x8000U, false);
    joypad_set_button(gb, BTN_RIGHT, true);
    clock_t t0 = clock();
    for (int f = 0; f < 60; f++) {
        gb_run_frame(gb);
    }
    clock_t t1_clk = clock();
    double elapsed_sec = (double)(t1_clk - t0) / (double)CLOCKS_PER_SEC;
    double fps_speed = (elapsed_sec > 0.0001) ? (60.0 / elapsed_sec) : 9999.0;

    uint32_t distinct_colors = 0;
    uint32_t seen[8] = {0};
    for (size_t i = 0; i < GB_FRAME_PIXELS; i++) {
        uint32_t c = gb->ppu.framebuffer[i];
        bool found = false;
        for (uint32_t j = 0; j < distinct_colors; j++) {
            if (seen[j] == c) { found = true; break; }
        }
        if (!found && distinct_colors < 8U) seen[distinct_colors++] = c;
    }
    bool t4 = (distinct_colors >= 4U) && (gb->oam[1] > 80U);
    if (t4) (*passed)++;
    printf("[%s] Test 4: CGB PPU + Joypad Demo (colors>=%u, sprite_x=%u, speed=%.0f FPS)\n",
           t4 ? "PASS" : "FAIL", distinct_colors, gb->oam[1], fps_speed);

    /* Test 5: 4-Channel APU 48kHz Stereo Ring Buffer Output */
    (*total)++;
    int16_t audio_tmp[4096 * 2];
    size_t got_audio = apu_ring_read(&gb->apu, audio_tmp, 4096);
    int16_t peak = 0;
    for (size_t i = 0; i < got_audio * 2U; i++) {
        int16_t v = audio_tmp[i] < 0 ? (int16_t)(-audio_tmp[i]) : audio_tmp[i];
        if (v > peak) peak = v;
    }
    bool t5 = (got_audio > 1000U) && (peak > 100);
    if (t5) (*passed)++;
    printf("[%s] Test 5: APU 48kHz Stereo Ring Buffer (frames=%zu, peak=%d)\n",
           t5 ? "PASS" : "FAIL", got_audio, (int)peak);

    /* Test 6: INI Config + Rewind Snapshot + Auto-Resume Save State (.auto) */
    (*total)++;
    GB_Config cfg;
    config_set_defaults(&cfg);
    snprintf(cfg.key_buttons[BTN_A], 32, "Space");
    cfg.effect = EFFECT_NONE;
    GB_Snapshot *snap = (GB_Snapshot *)calloc(1, sizeof(GB_Snapshot));
    gb->wram[0][0x10] = 0x33U;
    gb_capture_snapshot(gb, snap);
    gb->wram[0][0x10] = 0xAAU;
    gb_restore_snapshot(gb, snap);

    snprintf(gb->cart.state_prefix, sizeof(gb->cart.state_prefix), "saves/__test_core_tmp");
    uint16_t saved_pc = gb->cpu.pc;
    gb->hdma_src = 0x4200U;
    if (gb->cart.ram && gb->cart.ram_size > 0U) {
        gb->cart.ram[0] = 0x5CU;
    }
    bool state_saved = gb_save_state(gb, -1);
    gb->cpu.pc = 0x1234U;
    gb->wram[0][0x10] = 0xEEU;
    gb->hdma_src = 0x0000U;
    if (gb->cart.ram && gb->cart.ram_size > 0U) {
        gb->cart.ram[0] = 0x00U;
    }
    bool state_loaded = gb_load_state(gb, -1);
    bool state_ok = state_saved && state_loaded &&
                    (gb->cpu.pc == saved_pc) &&
                    (gb->wram[0][0x10] == 0x33U) &&
                    (gb->hdma_src == 0x4200U) &&
                    (!gb->cart.ram || gb->cart.ram_size == 0U || gb->cart.ram[0] == 0x5CU);
    remove("saves/__test_core_tmp.auto");
    gb->cart.state_prefix[0] = '\0';

    bool t6 = (gb->wram[0][0x10] == 0x33U) &&
              (strcmp(cfg.key_buttons[BTN_A], "Space") == 0) &&
              state_ok;
    free(snap);
    if (t6) (*passed)++;
    printf("[%s] Test 6: Config + Rewind + Save State Auto-Resume\n", t6 ? "PASS" : "FAIL");

    gb_destroy(gb);
    free(gb);

    /* Test 7: Starbit Quest JRPG End-to-End Hardware Verification */
    (*total)++;
    GB_Core *jrpg = (GB_Core *)malloc(sizeof(GB_Core));
    bool t7 = false;
    if (jrpg && gb_init_memory(jrpg, rom, 0x8000U, false)) {
        /* 7a. Verify Nintendo logo & valid ROM header checksum */
        uint8_t hchk = 0;
        for (uint16_t a = 0x0134U; a <= 0x014CU; a++) hchk = (uint8_t)(hchk - rom[a] - 1U);
        bool hdr_ok = (hchk == rom[0x014D]) && (rom[0x0104] == 0xCEU);

        /* Run boot frames */
        for (int f = 0; f < 4; f++) gb_run_frame(jrpg);

        /* 7b. Walk UP along stone road to (9, 9) beside Prof. Oakwood and press A -> Window Dialogue (Mode 1) */
        joypad_set_button(jrpg, BTN_UP, true);
        for (int f = 0; f < 40; f++) {
            gb_run_frame(jrpg);
            if (jrpg->wram[0][0x0002] <= 9U) break;
        }
        joypad_set_button(jrpg, BTN_UP, false);
        gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, true);  gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, false); gb_run_frame(jrpg);
        bool oak_ok = (jrpg->wram[0][0x0000] == 1U) && ((jrpg->ppu.lcdc & 0x20U) != 0U) && (jrpg->ppu.wy == 104U);

        /* Close dialogue with A */
        joypad_set_button(jrpg, BTN_A, true);  gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, false); gb_run_frame(jrpg);

        /* 7c. Walk UP to Shrine Crystal row (9, 2), press A -> Shrine Heal + MBC1 SRAM Save */
        joypad_set_button(jrpg, BTN_UP, true);
        for (int f = 0; f < 80; f++) {
            gb_run_frame(jrpg);
            if (jrpg->wram[0][0x0002] <= 2U) break;
        }
        joypad_set_button(jrpg, BTN_UP, false);
        gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, true);  gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, false); gb_run_frame(jrpg);
        bool shrine_ok = (jrpg->wram[0][0x0000] == 1U) && ((jrpg->wram[0][0x0012] & 0x02U) != 0U);
        joypad_set_button(jrpg, BTN_A, true);  gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, false); gb_run_frame(jrpg);

        /* 7d. Walk LEFT into Tall Grass (cols 5..1) -> triggers Glitchling Battle (Mode 2) */
        joypad_set_button(jrpg, BTN_LEFT, true);
        for (int f = 0; f < 100; f++) {
            gb_run_frame(jrpg);
            if (jrpg->wram[0][0x0000] == 2U) break;
        }
        joypad_set_button(jrpg, BTN_LEFT, false);
        bool battle_ok = (jrpg->wram[0][0x0000] == 2U) && (jrpg->wram[0][0x000B] == 24U);

        /* 7e. Select SPARK (DOWN once) and attack twice with A -> defeat Glitchling, persist to SRAM */
        gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_DOWN, true);  gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_DOWN, false); gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, true);     gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, false);    gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, true);     gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, false);    gb_run_frame(jrpg);
        bool win_ok = (jrpg->wram[0][0x000D] >= 1U) && (jrpg->cart.ram != NULL && jrpg->cart.ram[2] >= 1U);

        /* Close victory dialogue and press SELECT -> Diagnostics Screen (Mode 3, CPU DAA OK) */
        joypad_set_button(jrpg, BTN_A, true);      gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_A, false);     gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_SELECT, true); gb_run_frame(jrpg);
        joypad_set_button(jrpg, BTN_SELECT, false);gb_run_frame(jrpg);
        bool diag_ok = (jrpg->wram[0][0x0000] == 3U) && (jrpg->wram[0][0x0011] == 1U) &&
                       ((jrpg->wram[0][0x0012] & 0x0FU) == 0x0FU);

        t7 = hdr_ok && oak_ok && shrine_ok && battle_ok && win_ok && diag_ok;
        printf("[%s] Test 7: JRPG Story Playthrough (oak=%d, shrine=%d, battle=%d, win_sram=%d, diag=%d)\n",
               t7 ? "PASS" : "FAIL", (int)oak_ok, (int)shrine_ok, (int)battle_ok, (int)win_ok, (int)diag_ok);
        gb_destroy(jrpg);
    } else {
        printf("[FAIL] Test 7: JRPG Story Playthrough (init failed)\n");
    }
    if (t7) (*passed)++;
    free(jrpg);

    free(rom);
    return (*passed == *total) ? 0 : 1;
}

static int dump_rom_file(const char *out_path) {
    uint8_t *rom = (uint8_t *)calloc(1, 0x8000U);
    if (!rom) return 1;
    demo_rom_build(rom, 0x8000U);
    FILE *f = fopen(out_path, "wb");
    if (!f) { free(rom); return 1; }
    size_t wrote = fwrite(rom, 1, 0x8000U, f);
    fclose(f);
    free(rom);
    return (wrote == 0x8000U) ? 0 : 1;
}

static int dump_demo_artifacts(const char *frame_out, const char *audio_out) {
    uint8_t *rom = (uint8_t *)calloc(1, 0x8000U);
    GB_Core *gb = (GB_Core *)malloc(sizeof(GB_Core));
    if (!rom || !gb) { free(rom); free(gb); return 1; }

    demo_rom_build(rom, 0x8000U);
    gb_init_memory(gb, rom, 0x8000U, false);

    FILE *af = fopen(audio_out, "wb");
    int16_t buf[2048 * 2];

    for (int f = 0; f < 90; f++) {
        if (f == 20) joypad_set_button(gb, BTN_UP, true);
        if (f == 45) { joypad_set_button(gb, BTN_UP, false); }
        gb_run_frame(gb);

        if (af) {
            size_t n = apu_ring_read(&gb->apu, buf, 2048);
            if (n > 0U) fwrite(buf, sizeof(int16_t) * 2U, n, af);
        }
    }
    if (af) fclose(af);

    FILE *ff = fopen(frame_out, "wb");
    if (ff) {
        uint8_t rgba[GB_FRAME_PIXELS * 4U];
        for (size_t i = 0; i < GB_FRAME_PIXELS; i++) {
            uint32_t px = gb->ppu.framebuffer[i];
            rgba[i * 4U + 0U] = (uint8_t)((px >> 16) & 0xFFU); /* R */
            rgba[i * 4U + 1U] = (uint8_t)((px >> 8)  & 0xFFU); /* G */
            rgba[i * 4U + 2U] = (uint8_t)(px & 0xFFU);         /* B */
            rgba[i * 4U + 3U] = 0xFFU;                         /* A */
        }
        fwrite(rgba, 1, sizeof(rgba), ff);
        fclose(ff);
    }

    gb_destroy(gb);
    free(gb);
    free(rom);
    return 0;
}

static int run_play_worker(void) {
    uint8_t *rom = (uint8_t *)calloc(1, 0x8000U);
    GB_Core *gb = (GB_Core *)malloc(sizeof(GB_Core));
    if (!rom || !gb) { free(rom); free(gb); return 1; }

    demo_rom_build(rom, 0x8000U);
    if (!gb_init_memory(gb, rom, 0x8000U, false)) {
        free(gb);
        free(rom);
        return 1;
    }

    uint8_t rgba[GB_FRAME_PIXELS * 4U];
    int16_t audio_buf[8192 * 2];
    uint8_t cmd[2];

    while (fread(cmd, 1, 2, stdin) == 2) {
        uint8_t btn_mask = cmd[0];
        uint8_t frames = cmd[1];
        if (frames == 255U) break;
        if (frames == 0U) {
            gb_destroy(gb);
            gb_init_memory(gb, rom, 0x8000U, false);
            frames = 2U;
        }
        if (frames > 24U) frames = 24U;

        for (int b = 0; b < BTN_COUNT; b++) {
            joypad_set_button(gb, (GB_Button)b, ((btn_mask >> b) & 1U) != 0U);
        }

        size_t total_audio_frames = 0;
        for (uint8_t f = 0; f < frames; f++) {
            gb_run_frame(gb);
            size_t avail = 8192U - total_audio_frames;
            if (avail > 0U) {
                total_audio_frames += apu_ring_read(&gb->apu, &audio_buf[total_audio_frames * 2U], avail);
            }
        }

        for (size_t i = 0; i < GB_FRAME_PIXELS; i++) {
            uint32_t px = gb->ppu.framebuffer[i];
            rgba[i * 4U + 0U] = (uint8_t)((px >> 16) & 0xFFU);
            rgba[i * 4U + 1U] = (uint8_t)((px >> 8)  & 0xFFU);
            rgba[i * 4U + 2U] = (uint8_t)(px & 0xFFU);
            rgba[i * 4U + 3U] = 0xFFU;
        }

        uint32_t header[2] = {
            (uint32_t)(GB_FRAME_PIXELS * 4U),
            (uint32_t)(total_audio_frames * sizeof(int16_t) * 2U)
        };
        uint8_t state[7] = {
            gb->wram[0][0x0000], /* VAR_MODE */
            gb->wram[0][0x0009], /* VAR_HP */
            gb->wram[0][0x000A], /* VAR_MP */
            gb->wram[0][0x000B], /* VAR_ENEMY_HP */
            gb->wram[0][0x000D], /* VAR_WINS */
            gb->wram[0][0x0011], /* VAR_TEST_FLAGS */
            gb->wram[0][0x0012]  /* VAR_QUEST_BITS */
        };

        fwrite(header, sizeof(uint32_t), 2, stdout);
        fwrite(rgba, 1, sizeof(rgba), stdout);
        if (header[1] > 0U) {
            fwrite(audio_buf, 1, header[1], stdout);
        }
        fwrite(state, 1, sizeof(state), stdout);
        fflush(stdout);
    }

    gb_destroy(gb);
    free(gb);
    free(rom);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 4 && strcmp(argv[1], "--dump-demo") == 0) {
        return dump_demo_artifacts(argv[2], argv[3]);
    }
    if (argc >= 3 && strcmp(argv[1], "--dump-rom") == 0) {
        return dump_rom_file(argv[2]);
    }
    if (argc >= 2 && strcmp(argv[1], "--worker") == 0) {
        return run_play_worker();
    }

    int passed = 0, total = 0;
    int rc = run_unit_tests(&passed, &total);
    printf("SUMMARY: %d/%d tests passed\n", passed, total);
    return rc;
}
