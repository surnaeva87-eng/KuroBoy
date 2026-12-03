#include "gb.h"
#include <string.h>

static const uint8_t tac_bit_map[4] = { 9U, 3U, 5U, 7U };

void timer_init(GB_Core *gb) {
    memset(&gb->timer, 0, sizeof(gb->timer));
    gb->timer.div_counter = 0xABCCU;
    gb->timer.tac = 0xF8U;
}

GB_INLINE bool timer_selected_bit(const GB_Timer *t) {
    if ((t->tac & 0x04U) == 0U) return false;
    return ((t->div_counter >> tac_bit_map[t->tac & 0x03U]) & 1U) != 0U;
}

static void timer_tick_one_t(GB_Core *gb) {
    GB_Timer *t = &gb->timer;

    if (t->overflow_pending) {
        if (--t->overflow_delay == 0U) {
            t->overflow_pending = false;
            t->tima = t->tma;
            gb_request_irq(gb, INT_TIMER);
        }
    }

    t->div_counter++;
    bool cur_bit = timer_selected_bit(t);
    if (t->prev_bit && !cur_bit) {
        if (t->tima == 0xFFU) {
            t->tima = 0x00U;
            t->overflow_pending = true;
            t->overflow_delay = 4U;
        } else {
            t->tima++;
        }
    }
    t->prev_bit = cur_bit;
}

void timer_step(GB_Core *gb, uint32_t t_cycles) {
    for (uint32_t i = 0; i < t_cycles; i++) {
        timer_tick_one_t(gb);
    }
}

uint8_t timer_read_reg(GB_Core *gb, uint16_t addr) {
    const GB_Timer *t = &gb->timer;
    switch (addr) {
        case 0xFF04U: return (uint8_t)(t->div_counter >> 8);
        case 0xFF05U: return t->tima;
        case 0xFF06U: return t->tma;
        case 0xFF07U: return (uint8_t)(t->tac | 0xF8U);
        default:      return 0xFFU;
    }
}

void timer_write_reg(GB_Core *gb, uint16_t addr, uint8_t val) {
    GB_Timer *t = &gb->timer;
    switch (addr) {
        case 0xFF04U:
            t->div_counter = 0U;
            if (t->prev_bit && !timer_selected_bit(t)) {
                if (++t->tima == 0x00U) {
                    t->tima = t->tma;
                    gb_request_irq(gb, INT_TIMER);
                }
            }
            t->prev_bit = timer_selected_bit(t);
            break;
        case 0xFF05U:
            t->tima = val;
            t->overflow_pending = false;
            break;
        case 0xFF06U:
            t->tma = val;
            break;
        case 0xFF07U: {
            bool old_bit = timer_selected_bit(t);
            t->tac = (uint8_t)(val & 0x07U);
            bool new_bit = timer_selected_bit(t);
            if (old_bit && !new_bit) {
                if (++t->tima == 0x00U) {
                    t->tima = t->tma;
                    gb_request_irq(gb, INT_TIMER);
                }
            }
            t->prev_bit = new_bit;
            break;
        }
        default:
            break;
    }
}
