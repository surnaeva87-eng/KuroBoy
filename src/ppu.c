#include "gb.h"
#include <string.h>

static const uint32_t dmg_palettes[PALETTE_COUNT][4] = {
    /* PALETTE_DMG_CLASSIC (Olive LCD) */
    { 0xFF9BBC0FU, 0xFF8BAC0FU, 0xFF306230U, 0xFF0F380FU },
    /* PALETTE_POCKET_GRAY */
    { 0xFFE8ECE4U, 0xFFA4A89EU, 0xFF5A5E56U, 0xFF181A16U },
    /* PALETTE_LIGHT_CYAN */
    { 0xFFD8F3DCU, 0xFF74C69DU, 0xFF2D6A4FU, 0xFF081C15U },
    /* PALETTE_AMBER_CRT */
    { 0xFFFFD166U, 0xFFF48C06U, 0xFF9D0208U, 0xFF240903U },
    /* PALETTE_SGB_WARM */
    { 0xFFF7E7C6U, 0xFFD68E49U, 0xFFA63725U, 0xFF331410U },
    /* PALETTE_BGB_CRISP */
    { 0xFFE0F8D0U, 0xFF88C070U, 0xFF346856U, 0xFF081820U }
};

static void build_rgb555_lut(uint32_t *lut) {
    for (uint32_t c = 0; c < 32768U; c++) {
        uint32_t r5 = c & 0x1FU;
        uint32_t g5 = (c >> 5) & 0x1FU;
        uint32_t b5 = (c >> 10) & 0x1FU;
        /* Accurate Game Boy Color gamma-friendly 5-bit -> 8-bit expansion */
        uint32_t r8 = (r5 << 3) | (r5 >> 2);
        uint32_t g8 = (g5 << 3) | (g5 >> 2);
        uint32_t b8 = (b5 << 3) | (b5 >> 2);
        lut[c] = 0xFF000000U | (r8 << 16) | (g8 << 8) | b8;
    }
}

static void refresh_cgb_palette(GB_PPU *p, bool is_obj, uint8_t pal_idx) {
    const uint8_t *cram = is_obj ? p->obj_cram : p->bg_cram;
    uint32_t *dst = is_obj ? p->obj_pal_rgb[pal_idx] : p->bg_pal_rgb[pal_idx];
    for (uint8_t col = 0; col < 4U; col++) {
        size_t off = (size_t)pal_idx * 8U + (size_t)col * 2U;
        uint16_t raw = (uint16_t)cram[off] | ((uint16_t)(cram[off + 1U] & 0x7FU) << 8);
        dst[col] = p->rgb555_lut[raw];
    }
}

void ppu_init(GB_Core *gb) {
    GB_PPU *p = &gb->ppu;
    DMG_PalettePreset preset = p->dmg_preset;
    memset(p, 0, sizeof(*p));
    p->dmg_preset = preset;

    build_rgb555_lut(p->rgb555_lut);

    p->lcdc = 0x91U;
    p->stat = 0x85U;
    p->bgp  = 0xFCU;
    p->obp0 = 0xFFU;
    p->obp1 = 0xFFU;
    p->mode = 2U;

    /* Initialize CGB palettes to clean white so uninitialized CGB games stay legible */
    memset(p->bg_cram, 0xFF, sizeof(p->bg_cram));
    memset(p->obj_cram, 0xFF, sizeof(p->obj_cram));
    for (uint8_t i = 0; i < 8U; i++) {
        refresh_cgb_palette(p, false, i);
        refresh_cgb_palette(p, true, i);
    }
}

void ppu_cycle_dmg_palette(GB_Core *gb) {
    gb->ppu.dmg_preset = (DMG_PalettePreset)((gb->ppu.dmg_preset + 1) % PALETTE_COUNT);
}

static void update_stat_irq(GB_Core *gb) {
    GB_PPU *p = &gb->ppu;
    bool lyc_eq = (p->ly == p->lyc);
    if (lyc_eq) p->stat |= 0x04U;
    else        p->stat &= (uint8_t)~0x04U;

    bool cond = ((p->stat & 0x40U) && lyc_eq) ||
                ((p->stat & 0x20U) && p->mode == 2U) ||
                ((p->stat & 0x10U) && p->mode == 1U) ||
                ((p->stat & 0x08U) && p->mode == 0U);

    if (cond && !p->stat_irq_line) {
        gb_request_irq(gb, INT_STAT);
    }
    p->stat_irq_line = cond;
}

typedef struct {
    uint8_t oam_idx;
    int16_t x;
    int16_t y;
    uint8_t tile;
    uint8_t attr;
} OAM_Sprite;

static void render_scanline(GB_Core *gb) {
    GB_PPU *p = &gb->ppu;
    uint8_t ly = p->ly;
    if (ly >= GB_SCREEN_H) return;

    uint32_t *line_fb = &p->framebuffer[(size_t)ly * GB_SCREEN_W];
    const uint32_t *dmg_pal = dmg_palettes[p->dmg_preset];

    if ((p->lcdc & 0x80U) == 0U) {
        uint32_t off_col = gb->cgb_mode ? 0xFFFFFFFFU : dmg_pal[0];
        for (int x = 0; x < GB_SCREEN_W; x++) line_fb[x] = off_col;
        return;
    }

    uint8_t bg_cidx[GB_SCREEN_W];
    uint8_t bg_prio[GB_SCREEN_W];

    bool bg_enable_dmg = (p->lcdc & 0x01U) != 0U;
    bool win_enable = (p->lcdc & 0x20U) != 0U && p->wx <= 166U && p->wy <= ly && p->window_triggered_frame;
    bool win_drawn_this_line = false;

    uint16_t bg_map_base  = (p->lcdc & 0x08U) ? 0x1C00U : 0x1800U;
    uint16_t win_map_base = (p->lcdc & 0x40U) ? 0x1C00U : 0x1800U;
    bool unsigned_tiles   = (p->lcdc & 0x10U) != 0U;

    /* 1. Render Background & Window */
    for (int x = 0; x < GB_SCREEN_W; x++) {
        bool in_win = win_enable && (x + 7 >= (int)p->wx);
        if (in_win) win_drawn_this_line = true;

        if (!gb->cgb_mode && !bg_enable_dmg) {
            bg_cidx[x] = 0U;
            bg_prio[x] = 0U;
            line_fb[x] = dmg_pal[0];
            continue;
        }

        uint8_t px, py;
        uint16_t map_base;
        if (in_win) {
            px = (uint8_t)(x + 7 - (int)p->wx);
            py = p->window_line;
            map_base = win_map_base;
        } else {
            px = (uint8_t)(x + p->scx);
            py = (uint8_t)(ly + p->scy);
            map_base = bg_map_base;
        }

        uint16_t tile_off = (uint16_t)(map_base + ((uint16_t)(py >> 3) << 5) + (px >> 3));
        uint8_t tile_id = gb->vram[0][tile_off];
        uint8_t attr = gb->cgb_mode ? gb->vram[1][tile_off] : 0U;

        uint8_t vbank = (attr & 0x08U) ? 1U : 0U;
        uint8_t tile_x = (attr & 0x20U) ? (uint8_t)(7U - (px & 7U)) : (px & 7U);
        uint8_t tile_y = (attr & 0x40U) ? (uint8_t)(7U - (py & 7U)) : (py & 7U);

        uint16_t tile_addr = unsigned_tiles
            ? (uint16_t)((uint16_t)tile_id * 16U + (uint16_t)tile_y * 2U)
            : (uint16_t)(0x1000 + (int16_t)(int8_t)tile_id * 16 + (int16_t)tile_y * 2);

        uint8_t lo = gb->vram[vbank][tile_addr];
        uint8_t hi = gb->vram[vbank][tile_addr + 1U];
        uint8_t bit = (uint8_t)(7U - tile_x);
        uint8_t cidx = (uint8_t)(((lo >> bit) & 1U) | (((hi >> bit) & 1U) << 1));

        bg_cidx[x] = cidx;
        bg_prio[x] = (attr & 0x80U) ? 1U : 0U;

        if (gb->cgb_mode) {
            line_fb[x] = p->bg_pal_rgb[attr & 0x07U][cidx];
        } else {
            uint8_t shade = (p->bgp >> (cidx * 2U)) & 0x03U;
            line_fb[x] = dmg_pal[shade];
        }
    }

    if (win_drawn_this_line) {
        p->window_line++;
    }

    /* 2. Render Sprites (max 10 per scanline) */
    if ((p->lcdc & 0x02U) == 0U) return;

    OAM_Sprite sprites[10];
    int spr_count = 0;
    int spr_h = (p->lcdc & 0x04U) ? 16 : 8;

    for (uint8_t i = 0; i < 40U && spr_count < 10; i++) {
        const uint8_t *o = &gb->oam[i * 4U];
        int16_t sy = (int16_t)o[0] - 16;
        int16_t sx = (int16_t)o[1] - 8;
        if ((int16_t)ly >= sy && (int16_t)ly < sy + spr_h) {
            sprites[spr_count++] = (OAM_Sprite){ i, sx, sy, o[2], o[3] };
        }
    }

    if (spr_count == 0) return;

    /* DMG sorts sprites by X (lower X wins; ties broken by OAM index) */
    if (!gb->cgb_mode) {
        for (int i = 1; i < spr_count; i++) {
            OAM_Sprite key = sprites[i];
            int j = i - 1;
            while (j >= 0 && sprites[j].x > key.x) {
                sprites[j + 1] = sprites[j];
                j--;
            }
            sprites[j + 1] = key;
        }
    }

    /* Draw reverse priority order so highest priority overwrites last */
    for (int s = spr_count - 1; s >= 0; s--) {
        OAM_Sprite sp = sprites[s];
        if (sp.x <= -8 || sp.x >= GB_SCREEN_W) continue;

        uint8_t tile = sp.tile;
        if (spr_h == 16) tile &= 0xFEU;

        int row = (int)ly - sp.y;
        if (sp.attr & 0x40U) row = (spr_h - 1) - row;

        uint8_t vbank = (gb->cgb_mode && (sp.attr & 0x08U)) ? 1U : 0U;
        uint16_t addr = (uint16_t)((uint16_t)tile * 16U + (uint16_t)row * 2U);
        uint8_t lo = gb->vram[vbank][addr];
        uint8_t hi = gb->vram[vbank][addr + 1U];

        bool bg_over_obj = (sp.attr & 0x80U) != 0U;

        for (int px = 0; px < 8; px++) {
            int sx = sp.x + px;
            if (sx < 0 || sx >= GB_SCREEN_W) continue;

            uint8_t bit = (sp.attr & 0x20U) ? (uint8_t)px : (uint8_t)(7 - px);
            uint8_t cidx = (uint8_t)(((lo >> bit) & 1U) | (((hi >> bit) & 1U) << 1));
            if (cidx == 0U) continue; /* Transparent */

            if (gb->cgb_mode) {
                bool master_prio = (p->lcdc & 0x01U) != 0U;
                if (master_prio && bg_cidx[sx] != 0U && (bg_over_obj || bg_prio[sx])) {
                    continue;
                }
                line_fb[sx] = p->obj_pal_rgb[sp.attr & 0x07U][cidx];
            } else {
                if (bg_over_obj && bg_cidx[sx] != 0U) {
                    continue;
                }
                uint8_t pal_reg = (sp.attr & 0x10U) ? p->obp1 : p->obp0;
                uint8_t shade = (pal_reg >> (cidx * 2U)) & 0x03U;
                line_fb[sx] = dmg_pal[shade];
            }
        }
    }
}

void ppu_step(GB_Core *gb, uint32_t t_cycles) {
    GB_PPU *p = &gb->ppu;

    if ((p->lcdc & 0x80U) == 0U) {
        p->dot_clock += t_cycles;
        if (p->dot_clock >= GB_CYCLES_FRAME) {
            p->dot_clock -= GB_CYCLES_FRAME;
            p->frame_ready = true;
        }
        return;
    }

    p->dot_clock += t_cycles;

    while (p->dot_clock >= GB_SCANLINE_DOTS) {
        p->dot_clock -= GB_SCANLINE_DOTS;
        p->ly++;

        if (p->ly == 144U) {
            p->mode = 1U;
            p->stat = (uint8_t)((p->stat & 0xFCU) | 1U);
            p->frame_ready = true;
            gb_request_irq(gb, INT_VBLANK);
            update_stat_irq(gb);
        } else if (p->ly > 153U) {
            p->ly = 0U;
            p->window_line = 0U;
            p->window_triggered_frame = (p->wy == 0U);
            p->mode = 2U;
            p->stat = (uint8_t)((p->stat & 0xFCU) | 2U);
            update_stat_irq(gb);
        } else if (p->ly < 144U) {
            if (p->ly == p->wy) {
                p->window_triggered_frame = true;
            }
            p->mode = 2U;
            p->stat = (uint8_t)((p->stat & 0xFCU) | 2U);
            update_stat_irq(gb);
        } else {
            update_stat_irq(gb);
        }
    }

    if (p->ly < 144U) {
        uint8_t next_mode;
        if (p->dot_clock < 80U) {
            next_mode = 2U;
        } else if (p->dot_clock < 252U) {
            next_mode = 3U;
        } else {
            next_mode = 0U;
        }

        if (next_mode != p->mode) {
            p->mode = next_mode;
            p->stat = (uint8_t)((p->stat & 0xFCU) | next_mode);
            if (next_mode == 0U) {
                render_scanline(gb);
                mmu_step_hdma_hblank(gb);
            }
            update_stat_irq(gb);
        }
    }
}

uint8_t ppu_read_reg(GB_Core *gb, uint16_t addr) {
    const GB_PPU *p = &gb->ppu;
    switch (addr) {
        case 0xFF40U: return p->lcdc;
        case 0xFF41U: return (uint8_t)(p->stat | 0x80U);
        case 0xFF42U: return p->scy;
        case 0xFF43U: return p->scx;
        case 0xFF44U: return p->ly;
        case 0xFF45U: return p->lyc;
        case 0xFF47U: return p->bgp;
        case 0xFF48U: return p->obp0;
        case 0xFF49U: return p->obp1;
        case 0xFF4AU: return p->wy;
        case 0xFF4BU: return p->wx;
        case 0xFF68U: return gb->cgb_mode ? (uint8_t)(p->bcps | 0x40U) : 0xFFU;
        case 0xFF69U: return gb->cgb_mode ? p->bg_cram[p->bcps & 0x3FU] : 0xFFU;
        case 0xFF6AU: return gb->cgb_mode ? (uint8_t)(p->ocps | 0x40U) : 0xFFU;
        case 0xFF6BU: return gb->cgb_mode ? p->obj_cram[p->ocps & 0x3FU] : 0xFFU;
        default:      return 0xFFU;
    }
}

void ppu_write_reg(GB_Core *gb, uint16_t addr, uint8_t val) {
    GB_PPU *p = &gb->ppu;
    switch (addr) {
        case 0xFF40U: {
            bool was_on = (p->lcdc & 0x80U) != 0U;
            bool now_on = (val & 0x80U) != 0U;
            p->lcdc = val;
            if (was_on && !now_on) {
                p->ly = 0U;
                p->dot_clock = 0U;
                p->mode = 0U;
                p->stat &= 0xFCU;
                p->window_line = 0U;
            } else if (!was_on && now_on) {
                p->ly = 0U;
                p->dot_clock = 0U;
                p->mode = 2U;
                p->stat = (uint8_t)((p->stat & 0xFCU) | 2U);
                p->window_triggered_frame = (p->wy == 0U);
                update_stat_irq(gb);
            }
            break;
        }
        case 0xFF41U:
            p->stat = (uint8_t)((p->stat & 0x07U) | (val & 0x78U));
            update_stat_irq(gb);
            break;
        case 0xFF42U: p->scy = val; break;
        case 0xFF43U: p->scx = val; break;
        case 0xFF45U: p->lyc = val; update_stat_irq(gb); break;
        case 0xFF47U: p->bgp = val; break;
        case 0xFF48U: p->obp0 = val; break;
        case 0xFF49U: p->obp1 = val; break;
        case 0xFF4AU: p->wy = val; break;
        case 0xFF4BU: p->wx = val; break;
        case 0xFF68U:
            if (gb->cgb_mode) p->bcps = val & 0xBFU;
            break;
        case 0xFF69U:
            if (gb->cgb_mode) {
                uint8_t idx = p->bcps & 0x3FU;
                p->bg_cram[idx] = val;
                refresh_cgb_palette(p, false, idx >> 3);
                if (p->bcps & 0x80U) {
                    p->bcps = (uint8_t)((p->bcps & 0x80U) | ((idx + 1U) & 0x3FU));
                }
            }
            break;
        case 0xFF6AU:
            if (gb->cgb_mode) p->ocps = val & 0xBFU;
            break;
        case 0xFF6BU:
            if (gb->cgb_mode) {
                uint8_t idx = p->ocps & 0x3FU;
                p->obj_cram[idx] = val;
                refresh_cgb_palette(p, true, idx >> 3);
                if (p->ocps & 0x80U) {
                    p->ocps = (uint8_t)((p->ocps & 0x80U) | ((idx + 1U) & 0x3FU));
                }
            }
            break;
        default:
            break;
    }
}
