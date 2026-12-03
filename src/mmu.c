#include "gb.h"
#include <stdio.h>
#include <string.h>

void mmu_update_rom_bank(GB_Core *gb) {
    GB_Cart *cart = &gb->cart;
    if (!cart->rom || cart->rom_banks == 0) return;

    uint16_t bank0 = 0;
    if (cart->mbc_type == MBC_1 && cart->mbc1_mode == 1U) {
        bank0 = (uint16_t)(((cart->rom_bank & 0x60U)) % cart->rom_banks);
    }
    uint16_t bankN = (uint16_t)(cart->rom_bank % cart->rom_banks);

    const uint8_t *base0 = cart->rom + ((size_t)bank0 * 0x4000U);
    const uint8_t *baseN = cart->rom + ((size_t)bankN * 0x4000U);

    for (uint32_t p = 0x00U; p < 0x40U; p++) {
        gb->read_page[p]  = base0 + (p << 8);
        gb->write_page[p] = NULL;
    }
    for (uint32_t p = 0x40U; p < 0x80U; p++) {
        gb->read_page[p]  = baseN + ((p - 0x40U) << 8);
        gb->write_page[p] = NULL;
    }
}

void mmu_update_ram_bank(GB_Core *gb) {
    GB_Cart *cart = &gb->cart;
    bool direct_ram = cart->ram_enabled &&
                      cart->ram != NULL &&
                      cart->ram_size >= 0x2000U &&
                      cart->mbc_type != MBC_2 &&
                      !(cart->mbc_type == MBC_3 && cart->rtc_reg >= 0x08U);

    if (direct_ram) {
        uint8_t bank = (cart->mbc_type == MBC_1 && cart->mbc1_mode == 0U)
                       ? 0U
                       : (uint8_t)(cart->ram_bank % cart->ram_banks);
        const uint8_t *base = cart->ram + ((size_t)bank * 0x2000U);
        for (uint32_t p = 0xA0U; p < 0xC0U; p++) {
            gb->read_page[p]  = base + ((p - 0xA0U) << 8);
            gb->write_page[p] = NULL; /* Intercept writes to mark ram_dirty */
        }
    } else {
        for (uint32_t p = 0xA0U; p < 0xC0U; p++) {
            gb->read_page[p]  = NULL;
            gb->write_page[p] = NULL;
        }
    }
}

void mmu_update_vram_bank(GB_Core *gb) {
    uint8_t *base = gb->vram[gb->vram_bank & 1U];
    for (uint32_t p = 0x80U; p < 0xA0U; p++) {
        uint8_t *ptr = base + ((p - 0x80U) << 8);
        gb->read_page[p]  = ptr;
        gb->write_page[p] = ptr;
    }
}

void mmu_update_wram_bank(GB_Core *gb) {
    uint8_t bank = gb->wram_bank & 0x07U;
    if (bank == 0U) bank = 1U;
    uint8_t *w0 = gb->wram[0];
    uint8_t *wn = gb->wram[bank];

    for (uint32_t p = 0xC0U; p < 0xD0U; p++) {
        uint8_t *ptr = w0 + ((p - 0xC0U) << 8);
        gb->read_page[p]  = ptr;
        gb->write_page[p] = ptr;
    }
    for (uint32_t p = 0xD0U; p < 0xE0U; p++) {
        uint8_t *ptr = wn + ((p - 0xD0U) << 8);
        gb->read_page[p]  = ptr;
        gb->write_page[p] = ptr;
    }
    /* Echo RAM 0xE000..0xFDFF mirrors 0xC000..0xDDFF */
    for (uint32_t p = 0xE0U; p < 0xF0U; p++) {
        uint8_t *ptr = w0 + ((p - 0xE0U) << 8);
        gb->read_page[p]  = ptr;
        gb->write_page[p] = ptr;
    }
    for (uint32_t p = 0xF0U; p < 0xFEU; p++) {
        uint8_t *ptr = wn + ((p - 0xF0U) << 8);
        gb->read_page[p]  = ptr;
        gb->write_page[p] = ptr;
    }
}

void mmu_init_tables(GB_Core *gb) {
    memset(gb->read_page, 0, sizeof(gb->read_page));
    memset(gb->write_page, 0, sizeof(gb->write_page));
    mmu_update_rom_bank(gb);
    mmu_update_vram_bank(gb);
    mmu_update_ram_bank(gb);
    mmu_update_wram_bank(gb);
}

static void run_oam_dma(GB_Core *gb, uint8_t high_byte) {
    uint16_t src = (uint16_t)high_byte << 8;
    for (uint16_t i = 0; i < 0xA0U; i++) {
        gb->oam[i] = gb_read8(gb, (uint16_t)(src + i));
    }
}

static void hdma_transfer_block(GB_Core *gb) {
    uint16_t src = gb->hdma_src & 0xFFF0U;
    uint16_t dst = (uint16_t)(0x8000U | (gb->hdma_dst & 0x1FF0U));
    for (uint16_t i = 0; i < 16U; i++) {
        gb->vram[gb->vram_bank & 1U][(dst & 0x1FFFU) + i] = gb_read8(gb, (uint16_t)(src + i));
    }
    gb->hdma_src = (uint16_t)(src + 16U);
    gb->hdma_dst = (uint16_t)((dst + 16U) & 0x1FFFU);
    if (gb->hdma_len == 0U) {
        gb->hdma_active = false;
        gb->hdma_len = 0xFFU;
    } else {
        gb->hdma_len--;
    }
}

void mmu_step_hdma_hblank(GB_Core *gb) {
    if (gb->cgb_mode && gb->hdma_active && gb->hdma_hblank) {
        hdma_transfer_block(gb);
    }
}

uint8_t mmu_read_slow(GB_Core *gb, uint16_t addr) {
    if (addr >= 0xA000U && addr < 0xC000U) {
        return mbc_read_ram(gb, addr);
    }
    if (addr >= 0xFE00U && addr < 0xFEA0U) {
        return gb->oam[addr - 0xFE00U];
    }
    if (addr >= 0xFEA0U && addr < 0xFF00U) {
        return 0xFFU;
    }
    if (addr >= 0xFF80U && addr < 0xFFFFU) {
        return gb->hram[addr - 0xFF80U];
    }
    if (addr == 0xFFFFU) {
        return gb->ie;
    }

    /* Hardware I/O Registers 0xFF00..0xFF7F */
    switch (addr) {
        case 0xFF00U: return joypad_read(gb);
        case 0xFF01U:
        case 0xFF02U: return gb->io_unmapped[addr & 0x7FU];
        case 0xFF04U:
        case 0xFF05U:
        case 0xFF06U:
        case 0xFF07U: return timer_read_reg(gb, addr);
        case 0xFF0FU: return (uint8_t)(gb->if_reg | 0xE0U);

        case 0xFF4DU: /* CGB KEY1 Speed Switch */
            if (!gb->cgb_mode) return 0xFFU;
            return (uint8_t)((gb->double_speed ? 0x80U : 0x00U) |
                             (gb->speed_switch_armed ? 0x01U : 0x00U) | 0x7EU);
        case 0xFF4FU: /* CGB VBK */
            return gb->cgb_mode ? (uint8_t)(gb->vram_bank | 0xFEU) : 0xFFU;
        case 0xFF55U: /* CGB HDMA5 */
            if (!gb->cgb_mode) return 0xFFU;
            return gb->hdma_active ? (uint8_t)(gb->hdma_len & 0x7FU) : 0xFFU;
        case 0xFF70U: /* CGB SVBK */
            return gb->cgb_mode ? (uint8_t)(gb->wram_bank | 0xF8U) : 0xFFU;

        default:
            if (addr >= 0xFF10U && addr <= 0xFF3FU) {
                return apu_read_reg(gb, addr);
            }
            if ((addr >= 0xFF40U && addr <= 0xFF4BU) ||
                (addr >= 0xFF68U && addr <= 0xFF6BU)) {
                return ppu_read_reg(gb, addr);
            }
            return 0xFFU;
    }
}

void mmu_write_slow(GB_Core *gb, uint16_t addr, uint8_t val) {
    if (addr < 0x8000U) {
        mbc_write_reg(gb, addr, val);
        return;
    }
    if (addr >= 0xA000U && addr < 0xC000U) {
        mbc_write_ram(gb, addr, val);
        return;
    }
    if (addr >= 0xFE00U && addr < 0xFEA0U) {
        gb->oam[addr - 0xFE00U] = val;
        return;
    }
    if (addr >= 0xFEA0U && addr < 0xFF00U) {
        return;
    }
    if (addr >= 0xFF80U && addr < 0xFFFFU) {
        gb->hram[addr - 0xFF80U] = val;
        return;
    }
    if (addr == 0xFFFFU) {
        gb->ie = val;
        return;
    }

    switch (addr) {
        case 0xFF00U: joypad_write(gb, val); break;
        case 0xFF01U: gb->io_unmapped[0x01U] = val; break;
        case 0xFF02U:
            gb->io_unmapped[0x02U] = val;
            if (val == 0x81U) {
                /* Serial transfer complete immediately (no link cable) */
                gb->io_unmapped[0x01U] = 0xFFU;
                gb->io_unmapped[0x02U] &= 0x7FU;
                gb_request_irq(gb, INT_SERIAL);
            }
            break;
        case 0xFF04U:
        case 0xFF05U:
        case 0xFF06U:
        case 0xFF07U: timer_write_reg(gb, addr, val); break;
        case 0xFF0FU: gb->if_reg = val & 0x1FU; break;
        case 0xFF46U: run_oam_dma(gb, val); break;

        case 0xFF4DU: /* CGB KEY1 */
            if (gb->cgb_mode) {
                gb->speed_switch_armed = (val & 0x01U) != 0;
            }
            break;
        case 0xFF4FU: /* CGB VBK */
            if (gb->cgb_mode) {
                gb->vram_bank = val & 0x01U;
                mmu_update_vram_bank(gb);
            }
            break;
        case 0xFF51U: if (gb->cgb_mode) gb->hdma_src = (uint16_t)((gb->hdma_src & 0x00FFU) | ((uint16_t)val << 8)); break;
        case 0xFF52U: if (gb->cgb_mode) gb->hdma_src = (uint16_t)((gb->hdma_src & 0xFF00U) | (val & 0xF0U)); break;
        case 0xFF53U: if (gb->cgb_mode) gb->hdma_dst = (uint16_t)((gb->hdma_dst & 0x00FFU) | ((uint16_t)(val & 0x1FU) << 8)); break;
        case 0xFF54U: if (gb->cgb_mode) gb->hdma_dst = (uint16_t)((gb->hdma_dst & 0xFF00U) | (val & 0xF0U)); break;
        case 0xFF55U: /* CGB HDMA5 */
            if (gb->cgb_mode) {
                if (gb->hdma_active && (val & 0x80U) == 0U) {
                    gb->hdma_active = false;
                } else {
                    gb->hdma_len = val & 0x7FU;
                    gb->hdma_hblank = (val & 0x80U) != 0;
                    gb->hdma_active = true;
                    if (!gb->hdma_hblank) {
                        /* General-purpose DMA: transfer all blocks immediately */
                        while (gb->hdma_active) {
                            hdma_transfer_block(gb);
                        }
                    }
                }
            }
            break;
        case 0xFF70U: /* CGB SVBK */
            if (gb->cgb_mode) {
                uint8_t b = val & 0x07U;
                gb->wram_bank = (b == 0U) ? 1U : b;
                mmu_update_wram_bank(gb);
            }
            break;
        default:
            if (addr >= 0xFF10U && addr <= 0xFF3FU) {
                apu_write_reg(gb, addr, val);
            } else if ((addr >= 0xFF40U && addr <= 0xFF4BU) ||
                       (addr >= 0xFF68U && addr <= 0xFF6BU)) {
                ppu_write_reg(gb, addr, val);
            }
            break;
    }
}

void gb_reset(GB_Core *gb) {
    memset(gb->vram, 0, sizeof(gb->vram));
    memset(gb->wram, 0, sizeof(gb->wram));
    memset(gb->oam, 0, sizeof(gb->oam));
    memset(gb->hram, 0, sizeof(gb->hram));
    memset(gb->io_unmapped, 0xFF, sizeof(gb->io_unmapped));

    gb->double_speed = false;
    gb->speed_switch_armed = false;
    gb->vram_bank = 0U;
    gb->wram_bank = 1U;
    gb->hdma_active = false;
    gb->hdma_hblank = false;
    gb->hdma_len = 0xFFU;
    gb->ie = 0U;
    gb->if_reg = 0x01U;
    gb->total_t_cycles = 0;
    gb->frame_cycles = 0;

    gb->cart.rom_bank = 1U;
    gb->cart.ram_bank = 0U;
    gb->cart.mbc1_mode = 0U;
    gb->cart.ram_enabled = false;
    gb->cart.rtc_reg = 0U;

    cpu_init(gb);
    ppu_init(gb);
    apu_init(gb);
    timer_init(gb);
    joypad_init(gb);
    mmu_init_tables(gb);
}

bool gb_init(GB_Core *gb, const char *rom_path, bool force_dmg) {
    memset(gb, 0, sizeof(*gb));
    if (!mbc_load_rom(gb, rom_path)) {
        return false;
    }
    gb->cgb_mode = !force_dmg && gb->cart.is_cgb_cart;
    gb_reset(gb);
    return true;
}

bool gb_init_memory(GB_Core *gb, const uint8_t *rom_data, size_t rom_size, bool force_dmg) {
    memset(gb, 0, sizeof(*gb));
    if (!mbc_load_memory(gb, rom_data, rom_size, NULL)) {
        return false;
    }
    gb->cgb_mode = !force_dmg && gb->cart.is_cgb_cart;
    gb_reset(gb);
    return true;
}

void gb_destroy(GB_Core *gb) {
    mbc_unload(gb);
}

void gb_run_frame(GB_Core *gb) {
    gb->ppu.frame_ready = false;
    uint32_t guard_cycles = 0U;
    const uint32_t max_frame_cycles = GB_CYCLES_FRAME * 2U;

    while (!gb->ppu.frame_ready && guard_cycles < max_frame_cycles) {
        uint8_t cpu_t = cpu_step(gb);
        uint32_t base_t = gb->double_speed ? (uint32_t)(cpu_t >> 1) : (uint32_t)cpu_t;

        timer_step(gb, cpu_t);
        ppu_step(gb, base_t);
        apu_step(gb, base_t);

        gb->total_t_cycles += base_t;
        guard_cycles += base_t;
    }
    gb->frame_cycles = guard_cycles;
}

/* ============================================================================
 * Complete Binary Save State (v2) in saves/ folder
 * ========================================================================== */
#define STATE_MAGIC 0x32434247U /* "GBC2" */

static void build_state_path(const GB_Core *gb, int slot, char *out, size_t out_cap) {
    const char *prefix = gb->cart.state_prefix[0] ? gb->cart.state_prefix : "saves/memory_rom";
    if (slot < 0) {
        snprintf(out, out_cap, "%s.auto", prefix);
    } else {
        snprintf(out, out_cap, "%s.st%d", prefix, slot);
    }
}

static bool write_exact(FILE *f, const void *buf, size_t size) {
    if (size == 0U) return true;
    return fwrite(buf, 1, size, f) == size;
}

static bool read_exact(FILE *f, void *buf, size_t size) {
    if (size == 0U) return true;
    return fread(buf, 1, size, f) == size;
}

bool gb_save_state(const GB_Core *gb, int slot) {
    mbc_ensure_saves_dir();

    char path[1040];
    build_state_path(gb, slot, path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (!f) return false;

    uint32_t magic = STATE_MAGIC;
    uint32_t rom_size = (uint32_t)gb->cart.rom_size;
    uint32_t ram_size = (uint32_t)gb->cart.ram_size;
    uint8_t rom_sig[3] = {0, 0, 0};
    if (gb->cart.rom && gb->cart.rom_size >= 0x150U) {
        rom_sig[0] = gb->cart.rom[0x14D];
        rom_sig[1] = gb->cart.rom[0x14E];
        rom_sig[2] = gb->cart.rom[0x14F];
    }

    size_t ppu_bytes = offsetof(GB_PPU, rgb555_lut) - offsetof(GB_PPU, lcdc);
    size_t apu_bytes = offsetof(GB_APU, ring);

    bool ok = true;
    ok &= write_exact(f, &magic, sizeof(magic));
    ok &= write_exact(f, &rom_size, sizeof(rom_size));
    ok &= write_exact(f, &ram_size, sizeof(ram_size));
    ok &= write_exact(f, rom_sig, sizeof(rom_sig));

    ok &= write_exact(f, &gb->cpu, sizeof(gb->cpu));
    ok &= write_exact(f, &gb->timer, sizeof(gb->timer));
    ok &= write_exact(f, &gb->joypad, sizeof(gb->joypad));

    ok &= write_exact(f, gb->vram, sizeof(gb->vram));
    ok &= write_exact(f, gb->wram, sizeof(gb->wram));
    ok &= write_exact(f, gb->oam, sizeof(gb->oam));
    ok &= write_exact(f, gb->hram, sizeof(gb->hram));
    ok &= write_exact(f, gb->io_unmapped, sizeof(gb->io_unmapped));

    ok &= write_exact(f, &gb->cgb_mode, sizeof(gb->cgb_mode));
    ok &= write_exact(f, &gb->double_speed, sizeof(gb->double_speed));
    ok &= write_exact(f, &gb->speed_switch_armed, sizeof(gb->speed_switch_armed));
    ok &= write_exact(f, &gb->vram_bank, sizeof(gb->vram_bank));
    ok &= write_exact(f, &gb->wram_bank, sizeof(gb->wram_bank));
    ok &= write_exact(f, &gb->hdma_src, sizeof(gb->hdma_src));
    ok &= write_exact(f, &gb->hdma_dst, sizeof(gb->hdma_dst));
    ok &= write_exact(f, &gb->hdma_len, sizeof(gb->hdma_len));
    ok &= write_exact(f, &gb->hdma_active, sizeof(gb->hdma_active));
    ok &= write_exact(f, &gb->hdma_hblank, sizeof(gb->hdma_hblank));
    ok &= write_exact(f, &gb->ie, sizeof(gb->ie));
    ok &= write_exact(f, &gb->if_reg, sizeof(gb->if_reg));
    ok &= write_exact(f, &gb->total_t_cycles, sizeof(gb->total_t_cycles));
    ok &= write_exact(f, &gb->frame_cycles, sizeof(gb->frame_cycles));

    ok &= write_exact(f, &gb->cart.rom_bank, sizeof(gb->cart.rom_bank));
    ok &= write_exact(f, &gb->cart.ram_bank, sizeof(gb->cart.ram_bank));
    ok &= write_exact(f, &gb->cart.mbc1_mode, sizeof(gb->cart.mbc1_mode));
    ok &= write_exact(f, &gb->cart.ram_enabled, sizeof(gb->cart.ram_enabled));
    ok &= write_exact(f, &gb->cart.rtc_reg, sizeof(gb->cart.rtc_reg));
    ok &= write_exact(f, &gb->cart.rtc_latch_prev, sizeof(gb->cart.rtc_latch_prev));
    ok &= write_exact(f, &gb->cart.rtc, sizeof(gb->cart.rtc));
    ok &= write_exact(f, &gb->cart.rtc_latched, sizeof(gb->cart.rtc_latched));

    ok &= write_exact(f, &gb->ppu.lcdc, ppu_bytes);
    ok &= write_exact(f, gb->ppu.framebuffer, sizeof(gb->ppu.framebuffer));
    ok &= write_exact(f, &gb->apu, apu_bytes);

    if (gb->cart.ram && gb->cart.ram_size > 0U) {
        ok &= write_exact(f, gb->cart.ram, gb->cart.ram_size);
    }

    fclose(f);
    return ok;
}

bool gb_load_state(GB_Core *gb, int slot) {
    char path[1040];
    build_state_path(gb, slot, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return false;

    uint32_t magic = 0, rom_size = 0, ram_size = 0;
    uint8_t rom_sig[3] = {0, 0, 0};
    if (!read_exact(f, &magic, sizeof(magic)) ||
        !read_exact(f, &rom_size, sizeof(rom_size)) ||
        !read_exact(f, &ram_size, sizeof(ram_size)) ||
        !read_exact(f, rom_sig, sizeof(rom_sig)) ||
        magic != STATE_MAGIC ||
        rom_size != (uint32_t)gb->cart.rom_size ||
        ram_size != (uint32_t)gb->cart.ram_size) {
        fclose(f);
        return false;
    }

    if (gb->cart.rom && gb->cart.rom_size >= 0x150U) {
        if (rom_sig[0] != gb->cart.rom[0x14D] ||
            rom_sig[1] != gb->cart.rom[0x14E] ||
            rom_sig[2] != gb->cart.rom[0x14F]) {
            fclose(f);
            return false;
        }
    }

    bool prev_muted = gb->apu.muted;
    float prev_gain = gb->apu.master_gain;
    size_t ppu_bytes = offsetof(GB_PPU, rgb555_lut) - offsetof(GB_PPU, lcdc);
    size_t apu_bytes = offsetof(GB_APU, ring);

    bool ok = true;
    ok &= read_exact(f, &gb->cpu, sizeof(gb->cpu));
    ok &= read_exact(f, &gb->timer, sizeof(gb->timer));
    ok &= read_exact(f, &gb->joypad, sizeof(gb->joypad));

    ok &= read_exact(f, gb->vram, sizeof(gb->vram));
    ok &= read_exact(f, gb->wram, sizeof(gb->wram));
    ok &= read_exact(f, gb->oam, sizeof(gb->oam));
    ok &= read_exact(f, gb->hram, sizeof(gb->hram));
    ok &= read_exact(f, gb->io_unmapped, sizeof(gb->io_unmapped));

    ok &= read_exact(f, &gb->cgb_mode, sizeof(gb->cgb_mode));
    ok &= read_exact(f, &gb->double_speed, sizeof(gb->double_speed));
    ok &= read_exact(f, &gb->speed_switch_armed, sizeof(gb->speed_switch_armed));
    ok &= read_exact(f, &gb->vram_bank, sizeof(gb->vram_bank));
    ok &= read_exact(f, &gb->wram_bank, sizeof(gb->wram_bank));
    ok &= read_exact(f, &gb->hdma_src, sizeof(gb->hdma_src));
    ok &= read_exact(f, &gb->hdma_dst, sizeof(gb->hdma_dst));
    ok &= read_exact(f, &gb->hdma_len, sizeof(gb->hdma_len));
    ok &= read_exact(f, &gb->hdma_active, sizeof(gb->hdma_active));
    ok &= read_exact(f, &gb->hdma_hblank, sizeof(gb->hdma_hblank));
    ok &= read_exact(f, &gb->ie, sizeof(gb->ie));
    ok &= read_exact(f, &gb->if_reg, sizeof(gb->if_reg));
    ok &= read_exact(f, &gb->total_t_cycles, sizeof(gb->total_t_cycles));
    ok &= read_exact(f, &gb->frame_cycles, sizeof(gb->frame_cycles));

    ok &= read_exact(f, &gb->cart.rom_bank, sizeof(gb->cart.rom_bank));
    ok &= read_exact(f, &gb->cart.ram_bank, sizeof(gb->cart.ram_bank));
    ok &= read_exact(f, &gb->cart.mbc1_mode, sizeof(gb->cart.mbc1_mode));
    ok &= read_exact(f, &gb->cart.ram_enabled, sizeof(gb->cart.ram_enabled));
    ok &= read_exact(f, &gb->cart.rtc_reg, sizeof(gb->cart.rtc_reg));
    ok &= read_exact(f, &gb->cart.rtc_latch_prev, sizeof(gb->cart.rtc_latch_prev));
    ok &= read_exact(f, &gb->cart.rtc, sizeof(gb->cart.rtc));
    ok &= read_exact(f, &gb->cart.rtc_latched, sizeof(gb->cart.rtc_latched));

    ok &= read_exact(f, &gb->ppu.lcdc, ppu_bytes);
    ok &= read_exact(f, gb->ppu.framebuffer, sizeof(gb->ppu.framebuffer));
    ok &= read_exact(f, &gb->apu, apu_bytes);

    if (gb->cart.ram && gb->cart.ram_size > 0U) {
        ok &= read_exact(f, gb->cart.ram, gb->cart.ram_size);
        if (ok && gb->cart.has_battery) {
            gb->cart.ram_dirty = true;
        }
    }

    fclose(f);
    if (!ok) {
        gb_reset(gb);
        return false;
    }

    /* Clear held button bits and audio ring buffer so resume starts cleanly */
    gb->joypad.state = 0U;
    gb->apu.muted = prev_muted;
    gb->apu.master_gain = prev_gain;
    gb->apu.ring.read_idx = 0U;
    gb->apu.ring.write_idx = 0U;
    mmu_init_tables(gb);
    return true;
}

void gb_capture_snapshot(const GB_Core *gb, GB_Snapshot *snap) {
    snap->cpu = gb->cpu;
    snap->timer = gb->timer;
    memcpy(snap->vram, gb->vram, sizeof(gb->vram));
    memcpy(snap->wram, gb->wram, sizeof(gb->wram));
    memcpy(snap->oam, gb->oam, sizeof(gb->oam));
    memcpy(snap->hram, gb->hram, sizeof(gb->hram));
    snap->double_speed = gb->double_speed;
    snap->speed_switch_armed = gb->speed_switch_armed;
    snap->vram_bank = gb->vram_bank;
    snap->wram_bank = gb->wram_bank;
    snap->ie = gb->ie;
    snap->if_reg = gb->if_reg;
    snap->rom_bank = gb->cart.rom_bank;
    snap->ram_bank = gb->cart.ram_bank;
    snap->mbc1_mode = gb->cart.mbc1_mode;
    snap->ram_enabled = gb->cart.ram_enabled;

    size_t ppu_len = offsetof(GB_PPU, rgb555_lut) - offsetof(GB_PPU, lcdc);
    if (ppu_len > sizeof(snap->ppu_state)) ppu_len = sizeof(snap->ppu_state);
    memcpy(snap->ppu_state, &gb->ppu.lcdc, ppu_len);

    if (snap->cart_ram && gb->cart.ram && gb->cart.ram_size > 0) {
        memcpy(snap->cart_ram, gb->cart.ram, gb->cart.ram_size);
    }
}

void gb_restore_snapshot(GB_Core *gb, const GB_Snapshot *snap) {
    gb->cpu = snap->cpu;
    gb->timer = snap->timer;
    memcpy(gb->vram, snap->vram, sizeof(gb->vram));
    memcpy(gb->wram, snap->wram, sizeof(gb->wram));
    memcpy(gb->oam, snap->oam, sizeof(gb->oam));
    memcpy(gb->hram, snap->hram, sizeof(gb->hram));
    gb->double_speed = snap->double_speed;
    gb->speed_switch_armed = snap->speed_switch_armed;
    gb->vram_bank = snap->vram_bank;
    gb->wram_bank = snap->wram_bank;
    gb->ie = snap->ie;
    gb->if_reg = snap->if_reg;
    gb->cart.rom_bank = snap->rom_bank;
    gb->cart.ram_bank = snap->ram_bank;
    gb->cart.mbc1_mode = snap->mbc1_mode;
    gb->cart.ram_enabled = snap->ram_enabled;

    size_t ppu_len = offsetof(GB_PPU, rgb555_lut) - offsetof(GB_PPU, lcdc);
    if (ppu_len > sizeof(snap->ppu_state)) ppu_len = sizeof(snap->ppu_state);
    memcpy(&gb->ppu.lcdc, snap->ppu_state, ppu_len);

    if (snap->cart_ram && gb->cart.ram && gb->cart.ram_size > 0) {
        memcpy(gb->cart.ram, snap->cart_ram, gb->cart.ram_size);
        gb->cart.ram_dirty = true;
    }
    mmu_init_tables(gb);
}

