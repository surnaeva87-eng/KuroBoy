#include "gb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#  include <direct.h>
#else
#  include <sys/stat.h>
#  include <sys/types.h>
#endif

void mbc_ensure_saves_dir(void) {
#ifdef _WIN32
    _mkdir("saves");
#else
    mkdir("saves", 0755);
#endif
}

static void rtc_sync(MBC3_RTC *rtc) {
    if (rtc->halt) {
        rtc->last_epoch = (uint64_t)time(NULL);
        return;
    }
    uint64_t now = (uint64_t)time(NULL);
    if (now <= rtc->last_epoch) return;

    uint64_t elapsed = now - rtc->last_epoch;
    rtc->last_epoch = now;

    uint64_t total_sec = (uint64_t)rtc->sec + elapsed;
    rtc->sec = (uint8_t)(total_sec % 60U);
    uint64_t total_min = (uint64_t)rtc->min + (total_sec / 60U);
    rtc->min = (uint8_t)(total_min % 60U);
    uint64_t total_hr = (uint64_t)rtc->hour + (total_min / 60U);
    rtc->hour = (uint8_t)(total_hr % 24U);
    uint64_t total_days = (uint64_t)rtc->day + (total_hr / 24U);
    if (total_days > 511U) {
        rtc->carry = true;
        total_days %= 512U;
    }
    rtc->day = (uint16_t)total_days;
}

static void decode_cart_header(GB_Cart *cart) {
    if (cart->rom_size < 0x150U) return;

    const uint8_t *hdr = cart->rom;
    memcpy(cart->title, &hdr[0x134], 16);
    cart->title[16] = '\0';

    uint8_t cgb_flag = hdr[0x143];
    cart->is_cgb_cart = (cgb_flag == 0x80U || cgb_flag == 0xC0U);
    cart->cgb_only = (cgb_flag == 0xC0U);

    uint8_t type = hdr[0x147];
    cart->mbc_type = MBC_NONE;
    cart->has_battery = false;
    cart->has_rtc = false;

    switch (type) {
        case 0x00: cart->mbc_type = MBC_NONE; break;
        case 0x01: case 0x02: cart->mbc_type = MBC_1; break;
        case 0x03: cart->mbc_type = MBC_1; cart->has_battery = true; break;
        case 0x05: cart->mbc_type = MBC_2; break;
        case 0x06: cart->mbc_type = MBC_2; cart->has_battery = true; break;
        case 0x0F: case 0x10:
            cart->mbc_type = MBC_3; cart->has_battery = true; cart->has_rtc = true; break;
        case 0x11: case 0x12: cart->mbc_type = MBC_3; break;
        case 0x13: cart->mbc_type = MBC_3; cart->has_battery = true; break;
        case 0x19: case 0x1A: case 0x1C: case 0x1D:
            cart->mbc_type = MBC_5; break;
        case 0x1B: case 0x1E:
            cart->mbc_type = MBC_5; cart->has_battery = true; break;
        default:
            cart->mbc_type = MBC_5;
            break;
    }

    uint8_t ram_code = hdr[0x149];
    switch (ram_code) {
        case 0x01: cart->ram_size = 0x800U;  cart->ram_banks = 1U; break;
        case 0x02: cart->ram_size = 0x2000U; cart->ram_banks = 1U; break;
        case 0x03: cart->ram_size = 0x8000U; cart->ram_banks = 4U; break;
        case 0x04: cart->ram_size = 0x20000U; cart->ram_banks = 16U; break;
        case 0x05: cart->ram_size = 0x10000U; cart->ram_banks = 8U; break;
        default:
            cart->ram_size = (cart->mbc_type == MBC_2) ? 512U : 0U;
            cart->ram_banks = (cart->mbc_type == MBC_2) ? 1U : 0U;
            break;
    }
}

static void build_save_path(GB_Cart *cart, const char *rom_path) {
    const char *slash_f = strrchr(rom_path, '/');
    const char *slash_b = strrchr(rom_path, '\\');
    const char *base = rom_path;
    if (slash_f && slash_b) base = (slash_f > slash_b ? slash_f : slash_b) + 1;
    else if (slash_f) base = slash_f + 1;
    else if (slash_b) base = slash_b + 1;

    char stem[512];
    snprintf(stem, sizeof(stem), "%s", base[0] ? base : "rom");
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) {
        *dot = '\0';
    }

    snprintf(cart->state_prefix, sizeof(cart->state_prefix), "saves/%s", stem);
    snprintf(cart->save_path, sizeof(cart->save_path), "saves/%s.sav", stem);
}

bool mbc_load_memory(GB_Core *gb, const uint8_t *data, size_t size, const char *save_base) {
    GB_Cart *cart = &gb->cart;
    if (!data || size < 0x150U || size > 16U * 1024U * 1024U) {
        return false;
    }

    size_t alloc_sz = size;
    if (alloc_sz < 0x8000U) alloc_sz = 0x8000U;

    cart->rom = (uint8_t *)calloc(1, alloc_sz);
    if (!cart->rom) return false;
    memcpy(cart->rom, data, size);

    cart->rom_size = alloc_sz;
    cart->rom_banks = (uint16_t)(alloc_sz / 0x4000U);
    if (cart->rom_banks == 0U) cart->rom_banks = 2U;

    decode_cart_header(cart);
    if (save_base && save_base[0]) {
        build_save_path(cart, save_base);
    } else {
        cart->state_prefix[0] = '\0';
        cart->save_path[0] = '\0';
    }

    if (cart->ram_size > 0U) {
        cart->ram = (uint8_t *)calloc(1, cart->ram_size);
        if (cart->has_battery && save_base && save_base[0]) {
            FILE *sf = fopen(cart->save_path, "rb");
            if (sf) {
                if (fread(cart->ram, 1, cart->ram_size, sf) != cart->ram_size) {
                    /* Partial read tolerated; zero-initialized tail remains clean */
                }
                fclose(sf);
            }
        }
    }

    cart->rom_bank = 1U;
    cart->rtc.last_epoch = (uint64_t)time(NULL);
    return true;
}

bool mbc_load_rom(GB_Core *gb, const char *rom_path) {
    FILE *f = fopen(rom_path, "rb");
    if (!f) return false;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0x150L || sz > 16L * 1024L * 1024L) {
        fclose(f);
        return false;
    }

    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return false;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return false;
    }
    fclose(f);

    bool ok = mbc_load_memory(gb, buf, (size_t)sz, rom_path);
    free(buf);
    return ok;
}

void mbc_save_ram(GB_Core *gb) {
    GB_Cart *cart = &gb->cart;
    if (!cart->has_battery || !cart->ram || cart->ram_size == 0U ||
        !cart->ram_dirty || !cart->save_path[0]) {
        return;
    }
    mbc_ensure_saves_dir();
    FILE *sf = fopen(cart->save_path, "wb");
    if (sf) {
        fwrite(cart->ram, 1, cart->ram_size, sf);
        fclose(sf);
        cart->ram_dirty = false;
    }
}

void mbc_unload(GB_Core *gb) {
    mbc_save_ram(gb);
    free(gb->cart.rom);
    free(gb->cart.ram);
    gb->cart.rom = NULL;
    gb->cart.ram = NULL;
}

uint8_t mbc_read_ram(GB_Core *gb, uint16_t addr) {
    GB_Cart *cart = &gb->cart;
    if (!cart->ram_enabled) return 0xFFU;

    if (cart->mbc_type == MBC_2) {
        if (!cart->ram) return 0xFFU;
        return (uint8_t)(cart->ram[addr & 0x01FFU] | 0xF0U);
    }

    if (cart->mbc_type == MBC_3 && cart->rtc_reg >= 0x08U) {
        switch (cart->rtc_reg) {
            case 0x08: return cart->rtc_latched.sec;
            case 0x09: return cart->rtc_latched.min;
            case 0x0A: return cart->rtc_latched.hour;
            case 0x0B: return (uint8_t)(cart->rtc_latched.day & 0xFFU);
            case 0x0C:
                return (uint8_t)(((cart->rtc_latched.day >> 8) & 1U) |
                                 (cart->rtc_latched.halt ? 0x40U : 0U) |
                                 (cart->rtc_latched.carry ? 0x80U : 0U));
            default: return 0xFFU;
        }
    }

    if (!cart->ram || cart->ram_banks == 0U) return 0xFFU;
    uint8_t bank = (cart->mbc_type == MBC_1 && cart->mbc1_mode == 0U)
                   ? 0U
                   : (uint8_t)(cart->ram_bank % cart->ram_banks);
    size_t offset = (size_t)bank * 0x2000U + (addr - 0xA000U);
    if (offset < cart->ram_size) {
        return cart->ram[offset];
    }
    return 0xFFU;
}

void mbc_write_ram(GB_Core *gb, uint16_t addr, uint8_t val) {
    GB_Cart *cart = &gb->cart;
    if (!cart->ram_enabled) return;

    if (cart->mbc_type == MBC_2) {
        if (cart->ram) {
            cart->ram[addr & 0x01FFU] = val & 0x0FU;
            cart->ram_dirty = true;
        }
        return;
    }

    if (cart->mbc_type == MBC_3 && cart->rtc_reg >= 0x08U) {
        rtc_sync(&cart->rtc);
        switch (cart->rtc_reg) {
            case 0x08: cart->rtc.sec = val % 60U; break;
            case 0x09: cart->rtc.min = val % 60U; break;
            case 0x0A: cart->rtc.hour = val % 24U; break;
            case 0x0B: cart->rtc.day = (uint16_t)((cart->rtc.day & 0x100U) | val); break;
            case 0x0C:
                cart->rtc.day = (uint16_t)((cart->rtc.day & 0xFFU) | ((uint16_t)(val & 1U) << 8));
                cart->rtc.halt = (val & 0x40U) != 0;
                cart->rtc.carry = (val & 0x80U) != 0;
                break;
        }
        return;
    }

    if (!cart->ram || cart->ram_banks == 0U) return;
    uint8_t bank = (cart->mbc_type == MBC_1 && cart->mbc1_mode == 0U)
                   ? 0U
                   : (uint8_t)(cart->ram_bank % cart->ram_banks);
    size_t offset = (size_t)bank * 0x2000U + (addr - 0xA000U);
    if (offset < cart->ram_size) {
        cart->ram[offset] = val;
        cart->ram_dirty = true;
    }
}

void mbc_write_reg(GB_Core *gb, uint16_t addr, uint8_t val) {
    GB_Cart *cart = &gb->cart;

    switch (cart->mbc_type) {
        case MBC_NONE:
            break;

        case MBC_1:
            if (addr < 0x2000U) {
                cart->ram_enabled = ((val & 0x0FU) == 0x0AU);
                mmu_update_ram_bank(gb);
            } else if (addr < 0x4000U) {
                uint8_t lo = val & 0x1FU;
                if (lo == 0U) lo = 1U;
                cart->rom_bank = (uint16_t)((cart->rom_bank & 0x60U) | lo);
                mmu_update_rom_bank(gb);
            } else if (addr < 0x6000U) {
                uint8_t hi = val & 0x03U;
                cart->rom_bank = (uint16_t)((cart->rom_bank & 0x1FU) | ((uint16_t)hi << 5));
                cart->ram_bank = hi;
                mmu_update_rom_bank(gb);
                mmu_update_ram_bank(gb);
            } else {
                cart->mbc1_mode = val & 0x01U;
                mmu_update_rom_bank(gb);
                mmu_update_ram_bank(gb);
            }
            break;

        case MBC_2:
            if (addr < 0x4000U) {
                if ((addr & 0x0100U) == 0U) {
                    cart->ram_enabled = ((val & 0x0FU) == 0x0AU);
                    mmu_update_ram_bank(gb);
                } else {
                    uint8_t b = val & 0x0FU;
                    cart->rom_bank = (b == 0U) ? 1U : b;
                    mmu_update_rom_bank(gb);
                }
            }
            break;

        case MBC_3:
            if (addr < 0x2000U) {
                cart->ram_enabled = ((val & 0x0FU) == 0x0AU);
                mmu_update_ram_bank(gb);
            } else if (addr < 0x4000U) {
                uint8_t b = val & 0x7FU;
                cart->rom_bank = (b == 0U) ? 1U : b;
                mmu_update_rom_bank(gb);
            } else if (addr < 0x6000U) {
                if (val <= 0x03U) {
                    cart->ram_bank = val;
                    cart->rtc_reg = 0U;
                } else if (val >= 0x08U && val <= 0x0CU) {
                    cart->rtc_reg = val;
                }
                mmu_update_ram_bank(gb);
            } else {
                if (cart->rtc_latch_prev == 0x00U && val == 0x01U) {
                    rtc_sync(&cart->rtc);
                    cart->rtc_latched = cart->rtc;
                }
                cart->rtc_latch_prev = val;
            }
            break;

        case MBC_5:
            if (addr < 0x2000U) {
                cart->ram_enabled = ((val & 0x0FU) == 0x0AU);
                mmu_update_ram_bank(gb);
            } else if (addr < 0x3000U) {
                cart->rom_bank = (uint16_t)((cart->rom_bank & 0x100U) | val);
                mmu_update_rom_bank(gb);
            } else if (addr < 0x4000U) {
                cart->rom_bank = (uint16_t)((cart->rom_bank & 0x0FFU) | (((uint16_t)(val & 0x01U)) << 8));
                mmu_update_rom_bank(gb);
            } else if (addr < 0x6000U) {
                cart->ram_bank = val & 0x0FU;
                mmu_update_ram_bank(gb);
            }
            break;
    }
}
