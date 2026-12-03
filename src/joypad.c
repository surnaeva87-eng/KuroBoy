#include "gb.h"

void joypad_init(GB_Core *gb) {
    gb->joypad.select_bits = 0x30U;
    gb->joypad.state = 0x00U;
}

void joypad_set_button(GB_Core *gb, GB_Button btn, bool pressed) {
    uint8_t mask = (uint8_t)(1U << (uint8_t)btn);
    uint8_t prev = gb->joypad.state;
    if (pressed) {
        gb->joypad.state |= mask;
        if ((prev & mask) == 0U) {
            gb_request_irq(gb, INT_JOYPAD);
        }
    } else {
        gb->joypad.state &= (uint8_t)~mask;
    }
}

uint8_t joypad_read(const GB_Core *gb) {
    uint8_t sel = gb->joypad.select_bits;
    uint8_t low = 0x0FU;

    /* Bit 4 = 0 selects D-pad (Right, Left, Up, Down = bits 0..3) */
    if ((sel & 0x10U) == 0U) {
        low &= (uint8_t)~(gb->joypad.state & 0x0FU);
    }
    /* Bit 5 = 0 selects Action (A, B, Select, Start = bits 4..7) */
    if ((sel & 0x20U) == 0U) {
        low &= (uint8_t)~((gb->joypad.state >> 4) & 0x0FU);
    }
    return (uint8_t)(0xC0U | sel | low);
}

void joypad_write(GB_Core *gb, uint8_t val) {
    gb->joypad.select_bits = val & 0x30U;
}
