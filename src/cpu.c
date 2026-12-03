#include "gb.h"
#include <string.h>

#define FLAG_Z 0x80U
#define FLAG_N 0x40U
#define FLAG_H 0x20U
#define FLAG_C 0x10U

#define SET_FLAG(c, mask, cond) do { \
    if (cond) (c)->f |= (mask);      \
    else      (c)->f &= (uint8_t)~(mask); \
} while (0)

#define GET_Z(c) (((c)->f & FLAG_Z) != 0)
#define GET_N(c) (((c)->f & FLAG_N) != 0)
#define GET_H(c) (((c)->f & FLAG_H) != 0)
#define GET_C(c) (((c)->f & FLAG_C) != 0)

void cpu_init(GB_Core *gb) {
    GB_CPU *c = &gb->cpu;
    memset(c, 0, sizeof(*c));

    /* Post-Boot ROM state for DMG vs CGB */
    if (gb->cgb_mode) {
        c->a = 0x11U;
        c->f = 0x80U;
        c->bc = 0x0000U;
        c->de = 0xFF56U;
        c->hl = 0x000DU;
    } else {
        c->a = 0x01U;
        c->f = 0xB0U;
        c->bc = 0x0013U;
        c->de = 0x00D8U;
        c->hl = 0x014DU;
    }
    c->sp = 0xFFFEU;
    c->pc = 0x0100U;
    c->ime = false;
    c->ime_pending = false;
    c->halted = false;
    c->halt_bug = false;
    c->stopped = false;
}

GB_INLINE uint8_t fetch8(GB_Core *gb) {
    uint8_t v = gb_read8(gb, gb->cpu.pc);
    if (GB_UNLIKELY(gb->cpu.halt_bug)) {
        gb->cpu.halt_bug = false;
    } else {
        gb->cpu.pc++;
    }
    return v;
}

GB_INLINE uint16_t fetch16(GB_Core *gb) {
    uint8_t lo = fetch8(gb);
    uint8_t hi = fetch8(gb);
    return (uint16_t)lo | ((uint16_t)hi << 8);
}

GB_INLINE void push16(GB_Core *gb, uint16_t v) {
    gb->cpu.sp -= 2U;
    gb_write16(gb, gb->cpu.sp, v);
}

GB_INLINE uint16_t pop16(GB_Core *gb) {
    uint16_t v = gb_read16(gb, gb->cpu.sp);
    gb->cpu.sp += 2U;
    return v;
}

GB_INLINE void alu_add(GB_CPU *c, uint8_t v, bool with_carry) {
    uint16_t carry = (with_carry && GET_C(c)) ? 1U : 0U;
    uint16_t sum = (uint16_t)c->a + (uint16_t)v + carry;
    uint8_t res = (uint8_t)sum;
    c->f = (res == 0 ? FLAG_Z : 0) |
           (((c->a & 0x0FU) + (v & 0x0FU) + carry) > 0x0FU ? FLAG_H : 0) |
           (sum > 0xFFU ? FLAG_C : 0);
    c->a = res;
}

GB_INLINE void alu_sub(GB_CPU *c, uint8_t v, bool with_borrow) {
    uint16_t borrow = (with_borrow && GET_C(c)) ? 1U : 0U;
    int32_t diff = (int32_t)c->a - (int32_t)v - (int32_t)borrow;
    uint8_t res = (uint8_t)diff;
    c->f = FLAG_N |
           (res == 0 ? FLAG_Z : 0) |
           (((int32_t)(c->a & 0x0FU) - (int32_t)(v & 0x0FU) - (int32_t)borrow) < 0 ? FLAG_H : 0) |
           (diff < 0 ? FLAG_C : 0);
    c->a = res;
}

GB_INLINE void alu_cp(GB_CPU *c, uint8_t v) {
    int32_t diff = (int32_t)c->a - (int32_t)v;
    c->f = FLAG_N |
           ((uint8_t)diff == 0 ? FLAG_Z : 0) |
           ((c->a & 0x0FU) < (v & 0x0FU) ? FLAG_H : 0) |
           (c->a < v ? FLAG_C : 0);
}

GB_INLINE void alu_and(GB_CPU *c, uint8_t v) {
    c->a &= v;
    c->f = FLAG_H | (c->a == 0 ? FLAG_Z : 0);
}

GB_INLINE void alu_or(GB_CPU *c, uint8_t v) {
    c->a |= v;
    c->f = (c->a == 0 ? FLAG_Z : 0);
}

GB_INLINE void alu_xor(GB_CPU *c, uint8_t v) {
    c->a ^= v;
    c->f = (c->a == 0 ? FLAG_Z : 0);
}

GB_INLINE uint8_t alu_inc(GB_CPU *c, uint8_t v) {
    uint8_t res = (uint8_t)(v + 1U);
    uint8_t keep_c = c->f & FLAG_C;
    c->f = keep_c | (res == 0 ? FLAG_Z : 0) | ((v & 0x0FU) == 0x0FU ? FLAG_H : 0);
    return res;
}

GB_INLINE uint8_t alu_dec(GB_CPU *c, uint8_t v) {
    uint8_t res = (uint8_t)(v - 1U);
    uint8_t keep_c = c->f & FLAG_C;
    c->f = keep_c | FLAG_N | (res == 0 ? FLAG_Z : 0) | ((v & 0x0FU) == 0x00U ? FLAG_H : 0);
    return res;
}

GB_INLINE void alu_add_hl(GB_CPU *c, uint16_t v) {
    uint32_t sum = (uint32_t)c->hl + (uint32_t)v;
    uint8_t keep_z = c->f & FLAG_Z;
    c->f = keep_z |
           (((c->hl & 0x0FFFU) + (v & 0x0FFFU)) > 0x0FFFU ? FLAG_H : 0) |
           (sum > 0xFFFFU ? FLAG_C : 0);
    c->hl = (uint16_t)sum;
}

GB_INLINE uint16_t alu_add_sp_e8(GB_CPU *c, int8_t e8) {
    uint16_t u8 = (uint8_t)e8;
    uint16_t sp = c->sp;
    c->f = (((sp & 0x0FU) + (u8 & 0x0FU)) > 0x0FU ? FLAG_H : 0) |
           (((sp & 0xFFU) + u8) > 0xFFU ? FLAG_C : 0);
    return (uint16_t)((int32_t)sp + (int32_t)e8);
}

static void alu_daa(GB_CPU *c) {
    uint8_t a = c->a;
    uint8_t adjust = 0;
    bool set_c = GET_C(c);

    if (!GET_N(c)) {
        if (GET_H(c) || (a & 0x0FU) > 0x09U) {
            adjust |= 0x06U;
        }
        if (set_c || a > 0x99U) {
            adjust |= 0x60U;
            set_c = true;
        }
        a = (uint8_t)(a + adjust);
    } else {
        if (GET_H(c)) {
            adjust |= 0x06U;
        }
        if (set_c) {
            adjust |= 0x60U;
        }
        a = (uint8_t)(a - adjust);
    }

    c->a = a;
    c->f = (c->f & FLAG_N) | (a == 0 ? FLAG_Z : 0) | (set_c ? FLAG_C : 0);
}

GB_INLINE uint8_t read_r8(GB_Core *gb, uint8_t idx) {
    switch (idx) {
        case 0: return gb->cpu.b;
        case 1: return gb->cpu.c;
        case 2: return gb->cpu.d;
        case 3: return gb->cpu.e;
        case 4: return gb->cpu.h;
        case 5: return gb->cpu.l;
        case 6: return gb_read8(gb, gb->cpu.hl);
        default: return gb->cpu.a;
    }
}

GB_INLINE void write_r8(GB_Core *gb, uint8_t idx, uint8_t val) {
    switch (idx) {
        case 0: gb->cpu.b = val; break;
        case 1: gb->cpu.c = val; break;
        case 2: gb->cpu.d = val; break;
        case 3: gb->cpu.e = val; break;
        case 4: gb->cpu.h = val; break;
        case 5: gb->cpu.l = val; break;
        case 6: gb_write8(gb, gb->cpu.hl, val); break;
        default: gb->cpu.a = val; break;
    }
}

static uint8_t exec_cb(GB_Core *gb) {
    GB_CPU *c = &gb->cpu;
    uint8_t op = fetch8(gb);
    uint8_t reg = op & 0x07U;
    uint8_t bit = (op >> 3) & 0x07U;
    uint8_t grp = op >> 6;
    uint8_t v = read_r8(gb, reg);
    uint8_t cycles = (reg == 6U) ? 16U : 8U;

    if (grp == 0U) {
        /* Rotates & Shifts */
        uint8_t res = 0;
        uint8_t carry = 0;
        switch (bit) {
            case 0: /* RLC */
                carry = (v >> 7) & 1U;
                res = (uint8_t)((v << 1) | carry);
                break;
            case 1: /* RRC */
                carry = v & 1U;
                res = (uint8_t)((v >> 1) | (carry << 7));
                break;
            case 2: /* RL */
                carry = (v >> 7) & 1U;
                res = (uint8_t)((v << 1) | (GET_C(c) ? 1U : 0U));
                break;
            case 3: /* RR */
                carry = v & 1U;
                res = (uint8_t)((v >> 1) | (GET_C(c) ? 0x80U : 0U));
                break;
            case 4: /* SLA */
                carry = (v >> 7) & 1U;
                res = (uint8_t)(v << 1);
                break;
            case 5: /* SRA */
                carry = v & 1U;
                res = (uint8_t)((v >> 1) | (v & 0x80U));
                break;
            case 6: /* SWAP */
                carry = 0;
                res = (uint8_t)((v << 4) | (v >> 4));
                break;
            default: /* SRL */
                carry = v & 1U;
                res = (uint8_t)(v >> 1);
                break;
        }
        c->f = (res == 0 ? FLAG_Z : 0) | (carry ? FLAG_C : 0);
        write_r8(gb, reg, res);
        return cycles;
    }

    if (grp == 1U) {
        /* BIT b, r */
        uint8_t keep_c = c->f & FLAG_C;
        c->f = keep_c | FLAG_H | ((v & (1U << bit)) == 0 ? FLAG_Z : 0);
        return (reg == 6U) ? 12U : 8U;
    }

    if (grp == 2U) {
        /* RES b, r */
        write_r8(gb, reg, (uint8_t)(v & ~(1U << bit)));
        return cycles;
    }

    /* SET b, r */
    write_r8(gb, reg, (uint8_t)(v | (1U << bit)));
    return cycles;
}

static uint8_t handle_interrupts(GB_Core *gb) {
    GB_CPU *c = &gb->cpu;
    uint8_t pending = gb->ie & gb->if_reg & 0x1FU;

    if (pending == 0U) {
        return 0U;
    }

    c->halted = false;
    c->stopped = false;

    if (!c->ime) {
        return 0U;
    }

    c->ime = false;
    for (uint8_t i = 0; i < 5U; i++) {
        uint8_t mask = (uint8_t)(1U << i);
        if (pending & mask) {
            gb->if_reg &= (uint8_t)~mask;
            push16(gb, c->pc);
            c->pc = (uint16_t)(0x0040U + (uint16_t)i * 8U);
            return 20U;
        }
    }
    return 0U;
}

uint8_t cpu_step(GB_Core *gb) {
    GB_CPU *c = &gb->cpu;

    uint8_t irq_cycles = handle_interrupts(gb);
    if (irq_cycles > 0U) {
        return irq_cycles;
    }

    if (c->halted || c->stopped) {
        return 4U;
    }

    bool enable_ime_after = c->ime_pending;
    c->ime_pending = false;

    uint8_t op = fetch8(gb);
    uint8_t cycles = 4U;

    /* Fast block decode for 0x40..0x7F (LD r, r') and 0x80..0xBF (ALU A, r) */
    if ((op & 0xC0U) == 0x40U) {
        if (op == 0x76U) { /* HALT */
            uint8_t pending = gb->ie & gb->if_reg & 0x1FU;
            if (!c->ime && pending != 0U) {
                c->halt_bug = true;
            } else {
                c->halted = true;
            }
            cycles = 4U;
        } else {
            uint8_t dst = (op >> 3) & 0x07U;
            uint8_t src = op & 0x07U;
            uint8_t val = read_r8(gb, src);
            write_r8(gb, dst, val);
            cycles = (dst == 6U || src == 6U) ? 8U : 4U;
        }
        goto finish;
    }

    if ((op & 0xC0U) == 0x80U) {
        uint8_t src = op & 0x07U;
        uint8_t val = read_r8(gb, src);
        switch ((op >> 3) & 0x07U) {
            case 0: alu_add(c, val, false); break;
            case 1: alu_add(c, val, true);  break;
            case 2: alu_sub(c, val, false); break;
            case 3: alu_sub(c, val, true);  break;
            case 4: alu_and(c, val);        break;
            case 5: alu_xor(c, val);        break;
            case 6: alu_or(c, val);         break;
            case 7: alu_cp(c, val);         break;
        }
        cycles = (src == 6U) ? 8U : 4U;
        goto finish;
    }

    switch (op) {
        case 0x00: cycles = 4; break; /* NOP */
        case 0x01: c->bc = fetch16(gb); cycles = 12; break;
        case 0x02: gb_write8(gb, c->bc, c->a); cycles = 8; break;
        case 0x03: c->bc++; cycles = 8; break;
        case 0x04: c->b = alu_inc(c, c->b); cycles = 4; break;
        case 0x05: c->b = alu_dec(c, c->b); cycles = 4; break;
        case 0x06: c->b = fetch8(gb); cycles = 8; break;
        case 0x07: { /* RLCA */
            uint8_t carry = (c->a >> 7) & 1U;
            c->a = (uint8_t)((c->a << 1) | carry);
            c->f = carry ? FLAG_C : 0;
            cycles = 4;
            break;
        }
        case 0x08: { /* LD (a16), SP */
            uint16_t addr = fetch16(gb);
            gb_write16(gb, addr, c->sp);
            cycles = 20;
            break;
        }
        case 0x09: alu_add_hl(c, c->bc); cycles = 8; break;
        case 0x0A: c->a = gb_read8(gb, c->bc); cycles = 8; break;
        case 0x0B: c->bc--; cycles = 8; break;
        case 0x0C: c->c = alu_inc(c, c->c); cycles = 4; break;
        case 0x0D: c->c = alu_dec(c, c->c); cycles = 4; break;
        case 0x0E: c->c = fetch8(gb); cycles = 8; break;
        case 0x0F: { /* RRCA */
            uint8_t carry = c->a & 1U;
            c->a = (uint8_t)((c->a >> 1) | (carry << 7));
            c->f = carry ? FLAG_C : 0;
            cycles = 4;
            break;
        }

        case 0x10: { /* STOP (CGB double-speed switch) */
            (void)fetch8(gb);
            if (gb->cgb_mode && gb->speed_switch_armed) {
                gb->double_speed = !gb->double_speed;
                gb->speed_switch_armed = false;
                gb->timer.div_counter = 0;
            } else {
                c->stopped = true;
            }
            cycles = 4;
            break;
        }
        case 0x11: c->de = fetch16(gb); cycles = 12; break;
        case 0x12: gb_write8(gb, c->de, c->a); cycles = 8; break;
        case 0x13: c->de++; cycles = 8; break;
        case 0x14: c->d = alu_inc(c, c->d); cycles = 4; break;
        case 0x15: c->d = alu_dec(c, c->d); cycles = 4; break;
        case 0x16: c->d = fetch8(gb); cycles = 8; break;
        case 0x17: { /* RLA */
            uint8_t carry = (c->a >> 7) & 1U;
            c->a = (uint8_t)((c->a << 1) | (GET_C(c) ? 1U : 0U));
            c->f = carry ? FLAG_C : 0;
            cycles = 4;
            break;
        }
        case 0x18: { /* JR e8 */
            int8_t e8 = (int8_t)fetch8(gb);
            c->pc = (uint16_t)((int32_t)c->pc + e8);
            cycles = 12;
            break;
        }
        case 0x19: alu_add_hl(c, c->de); cycles = 8; break;
        case 0x1A: c->a = gb_read8(gb, c->de); cycles = 8; break;
        case 0x1B: c->de--; cycles = 8; break;
        case 0x1C: c->e = alu_inc(c, c->e); cycles = 4; break;
        case 0x1D: c->e = alu_dec(c, c->e); cycles = 4; break;
        case 0x1E: c->e = fetch8(gb); cycles = 8; break;
        case 0x1F: { /* RRA */
            uint8_t carry = c->a & 1U;
            c->a = (uint8_t)((c->a >> 1) | (GET_C(c) ? 0x80U : 0U));
            c->f = carry ? FLAG_C : 0;
            cycles = 4;
            break;
        }

        case 0x20: { /* JR NZ, e8 */
            int8_t e8 = (int8_t)fetch8(gb);
            if (!GET_Z(c)) { c->pc = (uint16_t)((int32_t)c->pc + e8); cycles = 12; }
            else cycles = 8;
            break;
        }
        case 0x21: c->hl = fetch16(gb); cycles = 12; break;
        case 0x22: gb_write8(gb, c->hl++, c->a); cycles = 8; break;
        case 0x23: c->hl++; cycles = 8; break;
        case 0x24: c->h = alu_inc(c, c->h); cycles = 4; break;
        case 0x25: c->h = alu_dec(c, c->h); cycles = 4; break;
        case 0x26: c->h = fetch8(gb); cycles = 8; break;
        case 0x27: alu_daa(c); cycles = 4; break;
        case 0x28: { /* JR Z, e8 */
            int8_t e8 = (int8_t)fetch8(gb);
            if (GET_Z(c)) { c->pc = (uint16_t)((int32_t)c->pc + e8); cycles = 12; }
            else cycles = 8;
            break;
        }
        case 0x29: alu_add_hl(c, c->hl); cycles = 8; break;
        case 0x2A: c->a = gb_read8(gb, c->hl++); cycles = 8; break;
        case 0x2B: c->hl--; cycles = 8; break;
        case 0x2C: c->l = alu_inc(c, c->l); cycles = 4; break;
        case 0x2D: c->l = alu_dec(c, c->l); cycles = 4; break;
        case 0x2E: c->l = fetch8(gb); cycles = 8; break;
        case 0x2F: c->a ^= 0xFFU; c->f |= FLAG_N | FLAG_H; cycles = 4; break; /* CPL */

        case 0x30: { /* JR NC, e8 */
            int8_t e8 = (int8_t)fetch8(gb);
            if (!GET_C(c)) { c->pc = (uint16_t)((int32_t)c->pc + e8); cycles = 12; }
            else cycles = 8;
            break;
        }
        case 0x31: c->sp = fetch16(gb); cycles = 12; break;
        case 0x32: gb_write8(gb, c->hl--, c->a); cycles = 8; break;
        case 0x33: c->sp++; cycles = 8; break;
        case 0x34: {
            uint8_t v = alu_inc(c, gb_read8(gb, c->hl));
            gb_write8(gb, c->hl, v);
            cycles = 12;
            break;
        }
        case 0x35: {
            uint8_t v = alu_dec(c, gb_read8(gb, c->hl));
            gb_write8(gb, c->hl, v);
            cycles = 12;
            break;
        }
        case 0x36: gb_write8(gb, c->hl, fetch8(gb)); cycles = 12; break;
        case 0x37: c->f = (c->f & FLAG_Z) | FLAG_C; cycles = 4; break; /* SCF */
        case 0x38: { /* JR C, e8 */
            int8_t e8 = (int8_t)fetch8(gb);
            if (GET_C(c)) { c->pc = (uint16_t)((int32_t)c->pc + e8); cycles = 12; }
            else cycles = 8;
            break;
        }
        case 0x39: alu_add_hl(c, c->sp); cycles = 8; break;
        case 0x3A: c->a = gb_read8(gb, c->hl--); cycles = 8; break;
        case 0x3B: c->sp--; cycles = 8; break;
        case 0x3C: c->a = alu_inc(c, c->a); cycles = 4; break;
        case 0x3D: c->a = alu_dec(c, c->a); cycles = 4; break;
        case 0x3E: c->a = fetch8(gb); cycles = 8; break;
        case 0x3F: c->f = (c->f & FLAG_Z) | (GET_C(c) ? 0U : FLAG_C); cycles = 4; break; /* CCF */

        case 0xC0: if (!GET_Z(c)) { c->pc = pop16(gb); cycles = 20; } else cycles = 8; break;
        case 0xC1: c->bc = pop16(gb); cycles = 12; break;
        case 0xC2: { uint16_t a = fetch16(gb); if (!GET_Z(c)) { c->pc = a; cycles = 16; } else cycles = 12; break; }
        case 0xC3: c->pc = fetch16(gb); cycles = 16; break;
        case 0xC4: { uint16_t a = fetch16(gb); if (!GET_Z(c)) { push16(gb, c->pc); c->pc = a; cycles = 24; } else cycles = 12; break; }
        case 0xC5: push16(gb, c->bc); cycles = 16; break;
        case 0xC6: alu_add(c, fetch8(gb), false); cycles = 8; break;
        case 0xC7: push16(gb, c->pc); c->pc = 0x0000U; cycles = 16; break;
        case 0xC8: if (GET_Z(c)) { c->pc = pop16(gb); cycles = 20; } else cycles = 8; break;
        case 0xC9: c->pc = pop16(gb); cycles = 16; break;
        case 0xCA: { uint16_t a = fetch16(gb); if (GET_Z(c)) { c->pc = a; cycles = 16; } else cycles = 12; break; }
        case 0xCB: cycles = exec_cb(gb); break;
        case 0xCC: { uint16_t a = fetch16(gb); if (GET_Z(c)) { push16(gb, c->pc); c->pc = a; cycles = 24; } else cycles = 12; break; }
        case 0xCD: { uint16_t a = fetch16(gb); push16(gb, c->pc); c->pc = a; cycles = 24; break; }
        case 0xCE: alu_add(c, fetch8(gb), true); cycles = 8; break;
        case 0xCF: push16(gb, c->pc); c->pc = 0x0008U; cycles = 16; break;

        case 0xD0: if (!GET_C(c)) { c->pc = pop16(gb); cycles = 20; } else cycles = 8; break;
        case 0xD1: c->de = pop16(gb); cycles = 12; break;
        case 0xD2: { uint16_t a = fetch16(gb); if (!GET_C(c)) { c->pc = a; cycles = 16; } else cycles = 12; break; }
        case 0xD4: { uint16_t a = fetch16(gb); if (!GET_C(c)) { push16(gb, c->pc); c->pc = a; cycles = 24; } else cycles = 12; break; }
        case 0xD5: push16(gb, c->de); cycles = 16; break;
        case 0xD6: alu_sub(c, fetch8(gb), false); cycles = 8; break;
        case 0xD7: push16(gb, c->pc); c->pc = 0x0010U; cycles = 16; break;
        case 0xD8: if (GET_C(c)) { c->pc = pop16(gb); cycles = 20; } else cycles = 8; break;
        case 0xD9: c->pc = pop16(gb); c->ime = true; cycles = 16; break; /* RETI */
        case 0xDA: { uint16_t a = fetch16(gb); if (GET_C(c)) { c->pc = a; cycles = 16; } else cycles = 12; break; }
        case 0xDC: { uint16_t a = fetch16(gb); if (GET_C(c)) { push16(gb, c->pc); c->pc = a; cycles = 24; } else cycles = 12; break; }
        case 0xDE: alu_sub(c, fetch8(gb), true); cycles = 8; break;
        case 0xDF: push16(gb, c->pc); c->pc = 0x0018U; cycles = 16; break;

        case 0xE0: gb_write8(gb, (uint16_t)(0xFF00U + fetch8(gb)), c->a); cycles = 12; break;
        case 0xE1: c->hl = pop16(gb); cycles = 12; break;
        case 0xE2: gb_write8(gb, (uint16_t)(0xFF00U + c->c), c->a); cycles = 8; break;
        case 0xE5: push16(gb, c->hl); cycles = 16; break;
        case 0xE6: alu_and(c, fetch8(gb)); cycles = 8; break;
        case 0xE7: push16(gb, c->pc); c->pc = 0x0020U; cycles = 16; break;
        case 0xE8: c->sp = alu_add_sp_e8(c, (int8_t)fetch8(gb)); cycles = 16; break;
        case 0xE9: c->pc = c->hl; cycles = 4; break;
        case 0xEA: gb_write8(gb, fetch16(gb), c->a); cycles = 16; break;
        case 0xEE: alu_xor(c, fetch8(gb)); cycles = 8; break;
        case 0xEF: push16(gb, c->pc); c->pc = 0x0028U; cycles = 16; break;

        case 0xF0: c->a = gb_read8(gb, (uint16_t)(0xFF00U + fetch8(gb))); cycles = 12; break;
        case 0xF1: c->af = pop16(gb) & 0xFFF0U; cycles = 12; break;
        case 0xF2: c->a = gb_read8(gb, (uint16_t)(0xFF00U + c->c)); cycles = 8; break;
        case 0xF3: c->ime = false; c->ime_pending = false; cycles = 4; break; /* DI */
        case 0xF5: push16(gb, c->af & 0xFFF0U); cycles = 16; break;
        case 0xF6: alu_or(c, fetch8(gb)); cycles = 8; break;
        case 0xF7: push16(gb, c->pc); c->pc = 0x0030U; cycles = 16; break;
        case 0xF8: c->hl = alu_add_sp_e8(c, (int8_t)fetch8(gb)); cycles = 12; break;
        case 0xF9: c->sp = c->hl; cycles = 8; break;
        case 0xFA: c->a = gb_read8(gb, fetch16(gb)); cycles = 16; break;
        case 0xFB: c->ime_pending = true; cycles = 4; break; /* EI */
        case 0xFE: alu_cp(c, fetch8(gb)); cycles = 8; break;
        case 0xFF: push16(gb, c->pc); c->pc = 0x0038U; cycles = 16; break;

        default: cycles = 4; break; /* Undefined opcodes behave as NOP */
    }

finish:
    if (enable_ime_after) {
        c->ime = true;
    }
    return cycles;
}
