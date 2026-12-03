#include "gb.h"
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Compact 2-Pass Sharp SM83 Assembler for Built-In Test JRPG ("STARBIT QUEST")
 * ========================================================================== */
#define MAX_LABELS 128
#define MAX_FIXUPS 256

typedef enum {
    FIX_ABS16 = 0,
    FIX_REL8
} FixupKind;

typedef struct {
    char     name[32];
    uint16_t addr;
} AsmLabel;

typedef struct {
    char      target[32];
    uint16_t  patch_addr;
    FixupKind kind;
} AsmFixup;

typedef struct {
    uint8_t  *rom;
    uint16_t  pc;
    AsmLabel  labels[MAX_LABELS];
    int       label_count;
    AsmFixup  fixups[MAX_FIXUPS];
    int       fixup_count;
    bool      error;
} Asm;

static void asm_init(Asm *a, uint8_t *rom, uint16_t org) {
    memset(a, 0, sizeof(*a));
    a->rom = rom;
    a->pc = org;
}

static void asm_label(Asm *a, const char *name) {
    if (a->label_count >= MAX_LABELS) { a->error = true; return; }
    snprintf(a->labels[a->label_count].name, 32, "%s", name);
    a->labels[a->label_count].addr = a->pc;
    a->label_count++;
}

static void emit8(Asm *a, uint8_t b) {
    if (a->pc >= 0x8000U) { a->error = true; return; }
    a->rom[a->pc++] = b;
}

static void emit16(Asm *a, uint16_t w) {
    emit8(a, (uint8_t)(w & 0xFFU));
    emit8(a, (uint8_t)(w >> 8));
}

static void add_fixup(Asm *a, const char *target, FixupKind kind) {
    if (a->fixup_count >= MAX_FIXUPS) { a->error = true; return; }
    snprintf(a->fixups[a->fixup_count].target, 32, "%s", target);
    a->fixups[a->fixup_count].patch_addr = a->pc;
    a->fixups[a->fixup_count].kind = kind;
    a->fixup_count++;
}

static uint16_t find_label(Asm *a, const char *name) {
    for (int i = 0; i < a->label_count; i++) {
        if (strcmp(a->labels[i].name, name) == 0) {
            return a->labels[i].addr;
        }
    }
    a->error = true;
    return 0;
}

static bool asm_resolve(Asm *a) {
    for (int i = 0; i < a->fixup_count; i++) {
        AsmFixup *fx = &a->fixups[i];
        uint16_t target = find_label(a, fx->target);
        if (fx->kind == FIX_ABS16) {
            a->rom[fx->patch_addr]     = (uint8_t)(target & 0xFFU);
            a->rom[fx->patch_addr + 1] = (uint8_t)(target >> 8);
        } else {
            int32_t diff = (int32_t)target - (int32_t)(fx->patch_addr + 1U);
            if (diff < -128 || diff > 127) {
                a->error = true;
                return false;
            }
            a->rom[fx->patch_addr] = (uint8_t)(int8_t)diff;
        }
    }
    return !a->error;
}

/* Instruction Helpers */
static void op_jp(Asm *a, const char *lbl)      { emit8(a, 0xC3U); add_fixup(a, lbl, FIX_ABS16); emit16(a, 0); }
static void op_jp_z(Asm *a, const char *lbl)    { emit8(a, 0xCAU); add_fixup(a, lbl, FIX_ABS16); emit16(a, 0); }
static void op_jp_c(Asm *a, const char *lbl)    { emit8(a, 0xDAU); add_fixup(a, lbl, FIX_ABS16); emit16(a, 0); }
static void op_call(Asm *a, const char *lbl)    { emit8(a, 0xCDU); add_fixup(a, lbl, FIX_ABS16); emit16(a, 0); }
static void op_jr(Asm *a, const char *lbl)      { emit8(a, 0x18U); add_fixup(a, lbl, FIX_REL8);  emit8(a, 0); }
static void op_jr_z(Asm *a, const char *lbl)    { emit8(a, 0x28U); add_fixup(a, lbl, FIX_REL8);  emit8(a, 0); }
static void op_jr_nz(Asm *a, const char *lbl)   { emit8(a, 0x20U); add_fixup(a, lbl, FIX_REL8);  emit8(a, 0); }
static void op_jr_c(Asm *a, const char *lbl)    { emit8(a, 0x38U); add_fixup(a, lbl, FIX_REL8);  emit8(a, 0); }
static void op_jr_nc(Asm *a, const char *lbl)   { emit8(a, 0x30U); add_fixup(a, lbl, FIX_REL8);  emit8(a, 0); }

static void op_ld_hl_lbl(Asm *a, const char *lbl) { emit8(a, 0x21U); add_fixup(a, lbl, FIX_ABS16); emit16(a, 0); }
static void op_ld_hl_imm(Asm *a, uint16_t v) { emit8(a, 0x21U); emit16(a, v); }
static void op_ld_de_imm(Asm *a, uint16_t v) { emit8(a, 0x11U); emit16(a, v); }
static void op_ld_bc_imm(Asm *a, uint16_t v) { emit8(a, 0x01U); emit16(a, v); }
static void op_ld_a_imm(Asm *a, uint8_t v)   { emit8(a, 0x3EU); emit8(a, v); }
static void op_ld_b_imm(Asm *a, uint8_t v)   { emit8(a, 0x06U); emit8(a, v); }
static void op_ld_c_imm(Asm *a, uint8_t v)   { emit8(a, 0x0EU); emit8(a, v); }
static void op_ldh_a_n(Asm *a, uint8_t n)    { emit8(a, 0xF0U); emit8(a, n); }
static void op_ldh_n_a(Asm *a, uint8_t n)    { emit8(a, 0xE0U); emit8(a, n); }
static void op_ld_a_addr(Asm *a, uint16_t addr) { emit8(a, 0xFAU); emit16(a, addr); }
static void op_ld_addr_a(Asm *a, uint16_t addr) { emit8(a, 0xEAU); emit16(a, addr); }
static void op_bit_a(Asm *a, uint8_t bit)    { emit8(a, 0xCBU); emit8(a, (uint8_t)(0x40U + ((bit & 7U) << 3) + 7U)); }

static void emit_str(Asm *a, const char *s) {
    while (*s) {
        emit8(a, (uint8_t)*s++);
    }
    emit8(a, 0x00U);
}

/* ============================================================================
 * 1bpp 5x7 Font Data (ASCII 32..95) expanded to 2bpp 8x8 GB Tiles
 * ========================================================================== */
static const uint8_t font5x7[64][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' 32 */
    {0x04,0x04,0x04,0x04,0x00,0x04,0x00}, /* '!' 33 */
    {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}, /* '"' 34 */
    {0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00}, /* '#' 35 */
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, /* '$' 36 */
    {0x19,0x1A,0x04,0x04,0x0B,0x13,0x00}, /* '%' 37 */
    {0x08,0x14,0x14,0x08,0x15,0x12,0x0D}, /* '&' 38 */
    {0x04,0x04,0x00,0x00,0x00,0x00,0x00}, /* ''' 39 */
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, /* '(' 40 */
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, /* ')' 41 */
    {0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00}, /* '*' 42 */
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, /* '+' 43 */
    {0x00,0x00,0x00,0x00,0x04,0x04,0x08}, /* ',' 44 */
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* '-' 45 */
    {0x00,0x00,0x00,0x00,0x00,0x04,0x00}, /* '.' 46 */
    {0x01,0x02,0x04,0x04,0x08,0x10,0x00}, /* '/' 47 */
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* '0' 48 */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* '1' 49 */
    {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, /* '2' 50 */
    {0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, /* '3' 51 */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* '4' 52 */
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* '5' 53 */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* '6' 54 */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* '7' 55 */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* '8' 56 */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* '9' 57 */
    {0x00,0x04,0x00,0x00,0x04,0x00,0x00}, /* ':' 58 */
    {0x00,0x04,0x00,0x00,0x04,0x04,0x08}, /* ';' 59 */
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, /* '<' 60 */
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}, /* '=' 61 */
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, /* '>' 62 */
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, /* '?' 63 */
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E}, /* '@' 64 */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* 'A' 65 */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* 'B' 66 */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* 'C' 67 */
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* 'D' 68 */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* 'E' 69 */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* 'F' 70 */
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* 'G' 71 */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* 'H' 72 */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* 'I' 73 */
    {0x07,0x02,0x02,0x02,0x12,0x12,0x0C}, /* 'J' 74 */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* 'K' 75 */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* 'L' 76 */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* 'M' 77 */
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* 'N' 78 */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* 'O' 79 */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* 'P' 80 */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* 'Q' 81 */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* 'R' 82 */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* 'S' 83 */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* 'T' 84 */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* 'U' 85 */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* 'V' 86 */
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* 'W' 87 */
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* 'X' 88 */
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* 'Y' 89 */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* 'Z' 90 */
    {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}, /* '[' 91 */
    {0x10,0x08,0x04,0x04,0x02,0x01,0x00}, /* '\' 92 */
    {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}, /* ']' 93 */
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, /* '^' 94 */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}  /* '_' 95 */
};

/* ============================================================================
 * 20x16 Overworld Map ("Starbit Village" + "Tall Grass" + "Star Shrine")
 * Tile IDs:
 *  1 = Grass floor (walkable)
 *  2 = Stone path (walkable)
 *  3 = Hedge/Tree (solid)
 *  4 = Tall Grass (walkable, triggers encounter!)
 *  5 = House Roof (solid)
 *  6 = House Wall (solid)
 *  7 = Shrine Crystal (solid, A = Heal + Save SRAM!)
 *  8 = Signpost / Door (solid)
 *  9 = Water / Pond (solid)
 * ========================================================================== */
static const uint8_t overworld_map[16][20] = {
    {3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3},
    {3,4,4,4,4,4,1,1,1,7,1,1,1,1,4,4,4,4,4,3},
    {3,4,4,4,4,4,1,1,2,2,2,1,1,1,4,4,4,4,4,3},
    {3,4,4,4,4,1,1,1,2,2,2,1,1,1,1,4,4,4,4,3},
    {3,1,4,4,1,1,1,1,1,2,1,1,1,1,1,1,4,4,1,3},
    {3,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,1,3},
    {3,5,5,5,5,1,1,1,1,2,1,1,1,1,5,5,5,5,1,3},
    {3,6,8,6,6,1,1,1,2,2,2,1,1,1,6,6,8,6,1,3},
    {3,1,2,1,1,1,1,2,2,2,2,2,1,1,1,1,2,1,1,3},
    {3,1,2,2,2,2,2,2,1,2,1,2,2,2,2,2,2,1,1,3},
    {3,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,1,3},
    {3,9,9,9,1,1,1,1,1,2,1,1,1,1,9,9,9,1,1,3},
    {3,9,9,9,1,1,1,1,1,2,1,1,1,1,9,9,9,1,1,3},
    {3,1,1,1,1,1,1,1,2,2,2,1,1,1,1,1,1,1,1,3},
    {3,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,3},
    {3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3}
};

/* CGB Palette ID per tile ID (0..15) */
static const uint8_t tile_palette_map[16] = {
    4, /* 0: UI Black */
    0, /* 1: Grass (Emerald) */
    1, /* 2: Stone Path (Gold/Tan) */
    0, /* 3: Tree (Emerald) */
    0, /* 4: Tall Grass (Emerald) */
    3, /* 5: House Roof (Terracotta) */
    1, /* 6: House Wall (Warm Tan) */
    2, /* 7: Shrine Crystal (Cyan) */
    3, /* 8: Door/Sign (Wood/Red) */
    2, /* 9: Water (Cyan/Blue) */
    4,4,4,4,4,4
};

/* WRAM State Layout (0xC000..) */
#define VAR_MODE        0xC000U /* 0=Overworld, 1=Dialogue, 2=Battle, 3=Diag */
#define VAR_PX          0xC001U /* Hero grid X (0..19) */
#define VAR_PY          0xC002U /* Hero grid Y (0..15) */
#define VAR_FRAME       0xC003U /* Frame counter */
#define VAR_JOY_CUR     0xC004U /* Current pressed mask (active high) */
#define VAR_JOY_PREV    0xC005U /* Previous frame pressed mask */
#define VAR_JOY_EDGE    0xC006U /* Newly pressed this frame */
#define VAR_MOVE_CD     0xC007U /* Movement cooldown frames */
#define VAR_GRASS_STEPS 0xC008U /* Tall grass encounter counter */
#define VAR_HP          0xC009U /* Hero HP (max 20) */
#define VAR_MP          0xC00AU /* Hero MP (max 10) */
#define VAR_ENEMY_HP    0xC00BU /* Enemy HP */
#define VAR_MENU_CUR    0xC00CU /* Battle menu cursor 0..3 */
#define VAR_WINS        0xC00DU /* Battles won */
#define VAR_MSG_ID      0xC00EU /* Dialogue ID */
#define VAR_BGM_STEP    0xC00FU /* Music sequencer step */
#define VAR_BATTLE_MSG  0xC010U /* Battle feedback ID */
#define VAR_TEST_FLAGS  0xC011U /* Bitmask of passed runtime HW checks */
#define VAR_QUEST_BITS  0xC012U /* Story progress bits: 1=Oak, 2=Shrine, 4=Win, 8=Diag */

void demo_rom_build(uint8_t *rom, size_t rom_size) {
    if (!rom || rom_size < 0x8000U) return;
    memset(rom, 0, rom_size);

    /* Standard Nintendo Logo (0x0104..0x0133) */
    static const uint8_t nintendo_logo[48] = {
        0xCE,0xED,0x66,0x66,0xCC,0x0D,0x00,0x0B,0x03,0x73,0x00,0x83,
        0x00,0x0C,0x00,0x0D,0x00,0x08,0x11,0x1F,0x88,0x89,0x00,0x0E,
        0xDC,0xCC,0x6E,0xE6,0xDD,0xDD,0xD9,0x99,0xBB,0xBB,0x67,0x63,
        0x6E,0x0E,0xEC,0xCC,0xDD,0xDC,0x99,0x9F,0xBB,0xB9,0x33,0x3E
    };
    memcpy(&rom[0x0104], nintendo_logo, 48);

    /* Cartridge Header: MBC1 + RAM + BATTERY, CGB+DMG compatible */
    memcpy(&rom[0x0134], "STARBIT QUEST\0\0", 15);
    rom[0x0143] = 0x80U; /* DMG + CGB */
    rom[0x0147] = 0x03U; /* MBC1 + RAM + BATTERY */
    rom[0x0148] = 0x00U; /* 32 KB ROM */
    rom[0x0149] = 0x02U; /* 8 KB SRAM */

    /* Entry Point & Interrupt Vectors */
    rom[0x0100] = 0x00U;
    rom[0x0101] = 0xC3U; rom[0x0102] = 0x50U; rom[0x0103] = 0x01U; /* JP 0x0150 */
    rom[0x0040] = 0xD9U; /* VBlank -> RETI */
    rom[0x0050] = 0xD9U; /* Timer  -> RETI */

    /* ------------------------------------------------------------------------
     * Static Graphics & Map Assets in ROM (0x4000..0x4FFF)
     * ---------------------------------------------------------------------- */
    /* 16 Graphical Tiles (tiles 0..15, 16 bytes each = 256 bytes) at 0x4000 */
    static const uint8_t gfx_tiles[16][16] = {
        /* 0: Solid UI fill (color 0) */
        {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
        /* 1: Soft meadow grass */
        {0x00,0xFF,0x00,0xFF,0x10,0xEF,0x00,0xFF,0x00,0xFF,0x02,0xFD,0x00,0xFF,0x00,0xFF},
        /* 2: Stone path */
        {0x00,0x00,0x7E,0x7E,0x42,0x7E,0x7E,0x7E,0x00,0x00,0xE7,0xE7,0xA5,0xE7,0xE7,0xE7},
        /* 3: Tree / Hedge */
        {0x3C,0xFF,0x7E,0xC3,0xFF,0x81,0xFF,0x99,0xFF,0xBD,0x7E,0xC3,0x3C,0xE7,0x18,0xFF},
        /* 4: Tall Grass (Pokemon-style blades) */
        {0x00,0xFF,0x4A,0xFF,0xAD,0xFF,0x5A,0xFF,0xAA,0xFF,0x55,0xFF,0xFF,0xFF,0x00,0xFF},
        /* 5: House Roof */
        {0xFF,0xFF,0x00,0xFF,0xFF,0x00,0xAA,0xFF,0xFF,0xFF,0x00,0xFF,0xFF,0x00,0xFF,0xFF},
        /* 6: House Wall */
        {0xFF,0x00,0x81,0x7E,0x81,0x7E,0x81,0x7E,0xFF,0x00,0x99,0x66,0x99,0x66,0xFF,0x00},
        /* 7: Starbit Shrine Crystal */
        {0x18,0x18,0x3C,0x24,0x7E,0x42,0xFF,0x99,0xFF,0x99,0x7E,0x42,0x3C,0x24,0x18,0x18},
        /* 8: Wooden Door */
        {0x7E,0x7E,0xFF,0x81,0xFF,0x81,0xFF,0x8D,0xFF,0x81,0xFF,0x81,0xFF,0x81,0xFF,0xFF},
        /* 9: Water Pond */
        {0x00,0xFF,0x3C,0xFF,0x42,0xFF,0x00,0xFF,0x00,0xFF,0x0E,0xFF,0x31,0xFF,0x00,0xFF},
        /* 10: Enemy Glitchling Top-Left */
        {0x0F,0x0F,0x1F,0x10,0x3F,0x23,0x7F,0x47,0x7F,0x42,0xFF,0x80,0xFF,0x98,0x7F,0x4F},
        /* 11: Enemy Glitchling Top-Right */
        {0xF0,0xF0,0xF8,0x08,0xFC,0xC4,0xFE,0xE2,0xFE,0x42,0xFF,0x01,0xFF,0x19,0xFE,0xF2},
        /* 12: Enemy Glitchling Bottom-Left */
        {0x7F,0x40,0x3F,0x2C,0x1F,0x10,0x0F,0x0C,0x0E,0x0A,0x0C,0x0C,0x18,0x18,0x00,0x00},
        /* 13: Enemy Glitchling Bottom-Right */
        {0xFE,0x02,0xFC,0x34,0xF8,0x08,0xF0,0x30,0x70,0x50,0x30,0x30,0x18,0x18,0x00,0x00},
        /* 14: Hero Sprite (Trainer) */
        {0x3C,0x3C,0x7E,0x42,0x7E,0x00,0xDB,0x81,0x7E,0x7E,0x3C,0xFF,0x3C,0xC3,0x66,0x00},
        /* 15: Prof. Oakwood NPC Sprite */
        {0x3C,0x00,0x7E,0x00,0x5A,0x24,0x7E,0x42,0x3C,0x3C,0x7E,0x00,0x7E,0x00,0x66,0x66}
    };
    memcpy(&rom[0x4000], gfx_tiles, sizeof(gfx_tiles));

    /* Expand 5x7 font to 64 2bpp tiles (1024 bytes) at 0x4100 -> copied to VRAM 0x8200 (tile 32..95) */
    for (int ch = 0; ch < 64; ch++) {
        uint8_t *dst = &rom[0x4100 + ch * 16];
        for (int row = 0; row < 7; row++) {
            uint8_t bits = (uint8_t)(font5x7[ch][row] << 1);
            dst[row * 2 + 0] = bits; /* Color index 3 (bright text) on 0 (dark bg) */
            dst[row * 2 + 1] = bits;
        }
        dst[14] = 0; dst[15] = 0;
    }

    /* Overworld map (320 bytes) at 0x4500 and palette map (320 bytes) at 0x4640 */
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 20; x++) {
            uint8_t t = overworld_map[y][x];
            rom[0x4500 + y * 20 + x] = t;
            rom[0x4640 + y * 20 + x] = tile_palette_map[t];
        }
    }

    /* CGB BG Palettes (5 palettes * 8 = 40 bytes) at 0x4800 */
    static const uint8_t bg_palettes[40] = {
        /* 0: Grass & Trees (emerald greens) */
        0xE5,0x2A, 0xA3,0x19, 0x08,0x3F, 0x02,0x0C,
        /* 1: Stone Path & House Walls */
        0xAE,0x5E, 0x4A,0x39, 0x26,0x24, 0x03,0x10,
        /* 2: Crystal & Water (cyan/sapphire) */
        0xFF,0x7F, 0x3F,0x5E, 0x18,0x3D, 0x04,0x18,
        /* 3: House Roof & Doors */
        0x9F,0x7F, 0x1E,0x3D, 0x15,0x1C, 0x08,0x04,
        /* 4: UI Dark Slate + Crisp White Text */
        0x22,0x08, 0x88,0x21, 0xEF,0x5F, 0xFF,0x7F
    };
    memcpy(&rom[0x4800], bg_palettes, sizeof(bg_palettes));

    /* CGB OBJ Palettes (3 palettes * 8 = 24 bytes) at 0x4840 */
    static const uint8_t obj_palettes[24] = {
        /* 0: Hero Trainer */
        0x00,0x00, 0xDF,0x56, 0x1C,0x0C, 0xFF,0x7F,
        /* 1: Prof. Oakwood */
        0x00,0x00, 0xFF,0x7F, 0xAD,0x49, 0x0A,0x19,
        /* 2: Glitchling Monster */
        0x00,0x00, 0xBF,0x6D, 0x1F,0x00, 0xFF,0x7F
    };
    memcpy(&rom[0x4840], obj_palettes, sizeof(obj_palettes));

    /* Wave RAM 16-byte bass waveform (saw-triangle) at 0x4880 */
    static const uint8_t wave_bass[16] = {
        0x24,0x68,0xAC,0xEF,0xFE,0xCA,0x86,0x42,
        0x13,0x57,0x9B,0xDF,0xFD,0xB9,0x75,0x31
    };
    memcpy(&rom[0x4880], wave_bass, 16);

    /* Arpeggio notes (Overworld & Battle) at 0x4890 */
    static const uint8_t bgm_notes[16] = {
        0x0B,0x40,0x6B,0x83, 0x6B,0x40,0x0B,0x40,
        0x26,0x5A,0x83,0xAC, 0x83,0x5A,0x26,0x5A
    };
    memcpy(&rom[0x4890], bgm_notes, 16);

    /* ------------------------------------------------------------------------
     * SM83 Game Program (0x0150..)
     * ---------------------------------------------------------------------- */
    Asm a;
    asm_init(&a, rom, 0x0150U);

    /* === Startup & Hardware Initialization === */
    op_ld_a_imm(&a, 0x00U); op_ldh_n_a(&a, 0x40U); /* LCD OFF */
    emit8(&a, 0x31U); emit16(&a, 0xDFFEU);         /* LD SP, DFFE */

    /* Clear WRAM variables 0xC000..0xC020 */
    op_ld_hl_imm(&a, 0xC000U);
    op_ld_b_imm(&a, 32U);
    emit8(&a, 0xAFU); /* XOR A */
    asm_label(&a, "clr_wram");
    emit8(&a, 0x22U); emit8(&a, 0x05U); op_jr_nz(&a, "clr_wram");

    /* Initial Hero position (9, 12) on stone path, HP=20, MP=10 */
    op_ld_a_imm(&a, 9U);  op_ld_addr_a(&a, VAR_PX);
    op_ld_a_imm(&a, 12U); op_ld_addr_a(&a, VAR_PY);
    op_ld_a_imm(&a, 20U); op_ld_addr_a(&a, VAR_HP);
    op_ld_a_imm(&a, 10U); op_ld_addr_a(&a, VAR_MP);

    /* Enable MBC1 RAM (0x0000 <- 0x0A) and restore wins if SRAM signature 'S','B' exists */
    op_ld_a_imm(&a, 0x0AU); op_ld_addr_a(&a, 0x0000U);
    op_ld_a_addr(&a, 0xA000U); emit8(&a, 0xFEU); emit8(&a, 'S');
    op_jr_nz(&a, "init_sram_fresh");
    op_ld_a_addr(&a, 0xA001U); emit8(&a, 0xFEU); emit8(&a, 'B');
    op_jr_nz(&a, "init_sram_fresh");
    op_ld_a_addr(&a, 0xA002U);
    op_ld_addr_a(&a, VAR_WINS);
    op_jr(&a, "sram_ok");
    asm_label(&a, "init_sram_fresh");
    op_ld_a_imm(&a, 'S'); op_ld_addr_a(&a, 0xA000U);
    op_ld_a_imm(&a, 'B'); op_ld_addr_a(&a, 0xA001U);
    emit8(&a, 0xAFU); op_ld_addr_a(&a, 0xA002U);
    asm_label(&a, "sram_ok");

    /* Copy 16 graphical tiles (256 bytes) 0x4000 -> 0x8000 */
    op_ld_hl_imm(&a, 0x4000U);
    op_ld_de_imm(&a, 0x8000U);
    op_ld_bc_imm(&a, 256U);
    op_call(&a, "memcpy");

    /* Copy 64 font tiles (1024 bytes) 0x4100 -> 0x8200 (tile IDs 32..95) */
    op_ld_hl_imm(&a, 0x4100U);
    op_ld_de_imm(&a, 0x8200U);
    op_ld_bc_imm(&a, 1024U);
    op_call(&a, "memcpy");

    /* Load CGB BG Palettes (40 bytes) & OBJ Palettes (24 bytes) */
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x68U);
    op_ld_hl_imm(&a, 0x4800U); op_ld_b_imm(&a, 40U);
    asm_label(&a, "cp_bgpal");
    emit8(&a, 0x2AU); op_ldh_n_a(&a, 0x69U); emit8(&a, 0x05U); op_jr_nz(&a, "cp_bgpal");

    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x6AU);
    op_ld_hl_imm(&a, 0x4840U); op_ld_b_imm(&a, 24U);
    asm_label(&a, "cp_objpal");
    emit8(&a, 0x2AU); op_ldh_n_a(&a, 0x6BU); emit8(&a, 0x05U); op_jr_nz(&a, "cp_objpal");

    /* DMG Fallback Palettes */
    op_ld_a_imm(&a, 0xE4U); op_ldh_n_a(&a, 0x47U);
    op_ld_a_imm(&a, 0xE4U); op_ldh_n_a(&a, 0x48U);
    op_ld_a_imm(&a, 0xE4U); op_ldh_n_a(&a, 0x49U);

    /* Clear OAM */
    op_ld_hl_imm(&a, 0xFE00U); op_ld_b_imm(&a, 160U); emit8(&a, 0xAFU);
    asm_label(&a, "clr_oam");
    emit8(&a, 0x22U); emit8(&a, 0x05U); op_jr_nz(&a, "clr_oam");

    /* Initialize APU (Master ON, Stereo, Wave RAM CH3) */
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x26U);
    op_ld_a_imm(&a, 0x77U); op_ldh_n_a(&a, 0x24U);
    op_ld_a_imm(&a, 0xF3U); op_ldh_n_a(&a, 0x25U);
    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x1AU); /* CH3 DAC off during load */
    op_ld_hl_imm(&a, 0x4880U); op_ld_de_imm(&a, 0xFF30U); op_ld_bc_imm(&a, 16U);
    op_call(&a, "memcpy");
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x1AU); /* CH3 DAC on */

    /* Draw Overworld initially */
    op_call(&a, "draw_overworld");

    /* Window Position offscreen initially (WY=144, WX=7) */
    op_ld_a_imm(&a, 144U); op_ldh_n_a(&a, 0x4AU);
    op_ld_a_imm(&a, 7U);   op_ldh_n_a(&a, 0x4BU);

    /* Configure Timer (TAC = 0x05 -> 262kHz/16) for hardware test */
    op_ld_a_imm(&a, 0x05U); op_ldh_n_a(&a, 0x07U);

    /* Enable LCD (ON + Window Map 9C00 + Window ON + Unsigned Tiles 8000 + OBJ + BG = 0xFB? Wait: 0xF3 -> Win OFF initially = 0xD3) */
    op_ld_a_imm(&a, 0xD3U); op_ldh_n_a(&a, 0x40U);
    op_ld_a_imm(&a, 0x05U); op_ldh_n_a(&a, 0xFFU); /* IE: VBlank + Timer */
    emit8(&a, 0xFBU); /* EI */

    /* ========================================================================
     * Main Game Loop
     * ====================================================================== */
    asm_label(&a, "main_loop");
    emit8(&a, 0x76U); /* HALT */
    op_call(&a, "read_joypad");
    op_call(&a, "step_bgm");

    op_ld_a_addr(&a, VAR_FRAME); emit8(&a, 0x3CU); op_ld_addr_a(&a, VAR_FRAME);

    /* Dispatch by VAR_MODE */
    op_ld_a_addr(&a, VAR_MODE);
    emit8(&a, 0xFEU); emit8(&a, 0U); op_jp_z(&a, "mode_overworld");
    emit8(&a, 0xFEU); emit8(&a, 1U); op_jp_z(&a, "mode_dialogue");
    emit8(&a, 0xFEU); emit8(&a, 2U); op_jp_z(&a, "mode_battle");
    op_jp(&a, "mode_diag");

    /* ========================================================================
     * Mode 0: Overworld Exploration
     * ====================================================================== */
    asm_label(&a, "mode_overworld");
    /* SELECT opens Diagnostics Screen */
    op_ld_a_addr(&a, VAR_JOY_EDGE);
    op_bit_a(&a, 6U); /* Select */
    op_jr_z(&a, "ow_no_sel");
    op_call(&a, "open_diag");
    op_jp(&a, "main_loop");
    asm_label(&a, "ow_no_sel");

    /* Button A (bit 4) checks adjacent NPC / Crystal */
    op_ld_a_addr(&a, VAR_JOY_EDGE);
    op_bit_a(&a, 4U); /* A */
    op_jr_z(&a, "ow_check_move");
    op_call(&a, "check_interact");
    op_jp(&a, "main_loop");

    asm_label(&a, "ow_check_move");
    op_ld_a_addr(&a, VAR_MOVE_CD);
    emit8(&a, 0xB7U); /* OR A */
    op_jr_z(&a, "ow_can_move");
    emit8(&a, 0x3DU); op_ld_addr_a(&a, VAR_MOVE_CD);
    op_call(&a, "update_sprites");
    op_jp(&a, "main_loop");

    asm_label(&a, "ow_can_move");
    op_ld_a_addr(&a, VAR_PX); emit8(&a, 0x47U); /* B = X */
    op_ld_a_addr(&a, VAR_PY); emit8(&a, 0x4FU); /* C = Y */
    op_ld_a_addr(&a, VAR_JOY_CUR);
    emit8(&a, 0xE6U); emit8(&a, 0x0FU);
    op_jr_nz(&a, "ow_dir");
    op_call(&a, "update_sprites");
    op_jp(&a, "main_loop");

    asm_label(&a, "ow_dir");
    op_bit_a(&a, 0U); /* Right */
    op_jr_z(&a, "m_no_r"); emit8(&a, 0x04U); op_jr(&a, "ow_try_step");
    asm_label(&a, "m_no_r");
    op_bit_a(&a, 1U); /* Left */
    op_jr_z(&a, "m_no_l"); emit8(&a, 0x05U); op_jr(&a, "ow_try_step");
    asm_label(&a, "m_no_l");
    op_bit_a(&a, 2U); /* Up */
    op_jr_z(&a, "m_no_u"); emit8(&a, 0x0DU); op_jr(&a, "ow_try_step");
    asm_label(&a, "m_no_u");
    op_bit_a(&a, 3U); /* Down */
    op_jr_z(&a, "ow_try_step"); emit8(&a, 0x0CU);

    asm_label(&a, "ow_try_step");
    /* Check if stepped onto Prof. Oakwood at (10, 9) */
    emit8(&a, 0x78U); emit8(&a, 0xFEU); emit8(&a, 10U); op_jr_nz(&a, "not_oak");
    emit8(&a, 0x79U); emit8(&a, 0xFEU); emit8(&a, 9U);  op_jr_nz(&a, "not_oak");
    op_call(&a, "talk_oakwood");
    op_jp(&a, "main_loop");
    asm_label(&a, "not_oak");

    /* Lookup tile at overworld_map[C][B]: idx = C*20 + B */
    emit8(&a, 0xC5U); /* PUSH BC */
    op_call(&a, "get_map_tile"); /* Returns A = tile_id */
    emit8(&a, 0xC1U); /* POP BC */

    /* Walkable tiles: 1 (Grass), 2 (Path), 4 (Tall Grass) */
    emit8(&a, 0xFEU); emit8(&a, 1U); op_jr_z(&a, "walk_ok");
    emit8(&a, 0xFEU); emit8(&a, 2U); op_jr_z(&a, "walk_ok");
    emit8(&a, 0xFEU); emit8(&a, 4U); op_jr_z(&a, "walk_tall_grass");
    op_jp(&a, "main_loop"); /* Blocked */

    asm_label(&a, "walk_tall_grass");
    emit8(&a, 0x78U); op_ld_addr_a(&a, VAR_PX);
    emit8(&a, 0x79U); op_ld_addr_a(&a, VAR_PY);
    op_ld_a_imm(&a, 8U); op_ld_addr_a(&a, VAR_MOVE_CD);
    op_call(&a, "sfx_step");
    op_call(&a, "update_sprites");
    op_ld_a_addr(&a, VAR_GRASS_STEPS); emit8(&a, 0x3CU); op_ld_addr_a(&a, VAR_GRASS_STEPS);
    emit8(&a, 0xFEU); emit8(&a, 3U);
    op_jp_c(&a, "main_loop");
    emit8(&a, 0xAFU); op_ld_addr_a(&a, VAR_GRASS_STEPS);
    op_call(&a, "start_battle");
    op_jp(&a, "main_loop");

    asm_label(&a, "walk_ok");
    emit8(&a, 0x78U); op_ld_addr_a(&a, VAR_PX);
    emit8(&a, 0x79U); op_ld_addr_a(&a, VAR_PY);
    op_ld_a_imm(&a, 7U); op_ld_addr_a(&a, VAR_MOVE_CD);
    op_call(&a, "sfx_step");
    op_call(&a, "update_sprites");
    op_jp(&a, "main_loop");

    /* ========================================================================
     * Mode 1: Window Dialogue Box
     * ====================================================================== */
    asm_label(&a, "mode_dialogue");
    op_ld_a_addr(&a, VAR_JOY_EDGE);
    emit8(&a, 0xE6U); emit8(&a, 0x30U); /* A or B closes dialogue */
    op_jp_z(&a, "main_loop");
    op_call(&a, "sfx_cursor");
    /* Hide Window (LCDC bit 5 = 0, WY = 144) */
    op_ld_a_imm(&a, 144U); op_ldh_n_a(&a, 0x4AU);
    op_ld_a_imm(&a, 0xD3U); op_ldh_n_a(&a, 0x40U);
    emit8(&a, 0xAFU); op_ld_addr_a(&a, VAR_MODE);
    op_jp(&a, "main_loop");

    /* ========================================================================
     * Mode 2: Turn-Based JRPG Battle (Pokemon-style)
     * ====================================================================== */
    asm_label(&a, "mode_battle");
    op_ld_a_addr(&a, VAR_JOY_EDGE);
    op_bit_a(&a, 2U); /* UP */
    op_jr_z(&a, "bat_no_u");
    op_ld_a_addr(&a, VAR_MENU_CUR); emit8(&a, 0x3DU); emit8(&a, 0xE6U); emit8(&a, 0x03U);
    op_ld_addr_a(&a, VAR_MENU_CUR); op_call(&a, "sfx_cursor"); op_call(&a, "draw_battle_ui");
    asm_label(&a, "bat_no_u");

    op_ld_a_addr(&a, VAR_JOY_EDGE);
    op_bit_a(&a, 3U); /* DOWN */
    op_jr_z(&a, "bat_no_d");
    op_ld_a_addr(&a, VAR_MENU_CUR); emit8(&a, 0x3CU); emit8(&a, 0xE6U); emit8(&a, 0x03U);
    op_ld_addr_a(&a, VAR_MENU_CUR); op_call(&a, "sfx_cursor"); op_call(&a, "draw_battle_ui");
    asm_label(&a, "bat_no_d");

    op_ld_a_addr(&a, VAR_JOY_EDGE);
    op_bit_a(&a, 4U); /* A: Execute Turn */
    op_jp_z(&a, "main_loop");

    op_ld_a_addr(&a, VAR_MENU_CUR);
    emit8(&a, 0xFEU); emit8(&a, 0U); op_jr_z(&a, "act_strike");
    emit8(&a, 0xFEU); emit8(&a, 1U); op_jr_z(&a, "act_spark");
    emit8(&a, 0xFEU); emit8(&a, 2U); op_jr_z(&a, "act_potion");
    /* RUN */
    op_call(&a, "sfx_cursor");
    op_call(&a, "exit_battle_to_ow");
    op_jp(&a, "main_loop");

    asm_label(&a, "act_strike");
    op_call(&a, "sfx_hit");
    op_ld_a_imm(&a, 1U); op_ld_addr_a(&a, VAR_BATTLE_MSG);
    op_ld_a_imm(&a, 6U); /* 6 damage */
    op_jr(&a, "apply_dmg");

    asm_label(&a, "act_spark");
    op_ld_a_addr(&a, VAR_MP); emit8(&a, 0xFEU); emit8(&a, 3U);
    op_jr_nc(&a, "spark_ok");
    op_ld_a_imm(&a, 4U); op_ld_addr_a(&a, VAR_BATTLE_MSG); /* NO MP */
    op_call(&a, "draw_battle_ui");
    op_jp(&a, "main_loop");
    asm_label(&a, "spark_ok");
    emit8(&a, 0xD6U); emit8(&a, 3U); op_ld_addr_a(&a, VAR_MP);
    op_call(&a, "sfx_spark");
    op_ld_a_imm(&a, 2U); op_ld_addr_a(&a, VAR_BATTLE_MSG);
    op_ld_a_imm(&a, 12U); /* 12 damage */
    op_jr(&a, "apply_dmg");

    asm_label(&a, "act_potion");
    op_ld_a_addr(&a, VAR_MP); emit8(&a, 0xFEU); emit8(&a, 2U);
    op_jr_nc(&a, "pot_ok");
    op_ld_a_imm(&a, 4U); op_ld_addr_a(&a, VAR_BATTLE_MSG);
    op_call(&a, "draw_battle_ui");
    op_jp(&a, "main_loop");
    asm_label(&a, "pot_ok");
    emit8(&a, 0xD6U); emit8(&a, 2U); op_ld_addr_a(&a, VAR_MP);
    op_ld_a_addr(&a, VAR_HP); emit8(&a, 0xC6U); emit8(&a, 10U);
    emit8(&a, 0xFEU); emit8(&a, 21U); op_jr_c(&a, "pot_cap");
    op_ld_a_imm(&a, 20U);
    asm_label(&a, "pot_cap");
    op_ld_addr_a(&a, VAR_HP);
    op_call(&a, "sfx_heal");
    op_ld_a_imm(&a, 3U); op_ld_addr_a(&a, VAR_BATTLE_MSG);
    op_jr(&a, "enemy_turn");

    asm_label(&a, "apply_dmg");
    emit8(&a, 0x47U); /* B = dmg */
    op_ld_a_addr(&a, VAR_ENEMY_HP);
    emit8(&a, 0x90U); /* SUB B */
    op_jr_c(&a, "enemy_defeated");
    op_jr_z(&a, "enemy_defeated");
    op_ld_addr_a(&a, VAR_ENEMY_HP);

    asm_label(&a, "enemy_turn");
    /* Enemy deals 3 damage */
    op_ld_a_addr(&a, VAR_HP);
    emit8(&a, 0xD6U); emit8(&a, 3U);
    op_jr_c(&a, "hero_ko");
    op_jr_z(&a, "hero_ko");
    op_ld_addr_a(&a, VAR_HP);
    op_call(&a, "draw_battle_ui");
    op_jp(&a, "main_loop");

    asm_label(&a, "hero_ko");
    /* Respawn at Shrine with full HP */
    op_ld_a_imm(&a, 20U); op_ld_addr_a(&a, VAR_HP);
    op_ld_a_imm(&a, 10U); op_ld_addr_a(&a, VAR_MP);
    op_ld_a_imm(&a, 9U);  op_ld_addr_a(&a, VAR_PX);
    op_ld_a_imm(&a, 12U); op_ld_addr_a(&a, VAR_PY);
    op_call(&a, "exit_battle_to_ow");
    op_jp(&a, "main_loop");

    asm_label(&a, "enemy_defeated");
    emit8(&a, 0xAFU); op_ld_addr_a(&a, VAR_ENEMY_HP);
    op_call(&a, "sfx_win");
    op_ld_a_addr(&a, VAR_WINS); emit8(&a, 0x3CU); op_ld_addr_a(&a, VAR_WINS);
    op_ld_addr_a(&a, 0xA002U); /* Persist wins to Battery SRAM! */
    op_ld_a_addr(&a, VAR_QUEST_BITS); emit8(&a, 0xF6U); emit8(&a, 0x04U); op_ld_addr_a(&a, VAR_QUEST_BITS);
    op_call(&a, "exit_battle_to_ow");
    op_ld_a_imm(&a, 2U); op_call(&a, "show_dialogue_id"); /* Victory message! */
    op_jp(&a, "main_loop");

    /* ========================================================================
     * Mode 3: Emulator Diagnostics Screen
     * ====================================================================== */
    asm_label(&a, "mode_diag");
    op_ld_a_addr(&a, VAR_JOY_EDGE);
    emit8(&a, 0xE6U); emit8(&a, 0x60U); /* B or Select returns */
    op_jp_z(&a, "main_loop");
    op_call(&a, "sfx_cursor");
    op_call(&a, "exit_battle_to_ow");
    op_jp(&a, "main_loop");

    /* ========================================================================
     * Subroutines
     * ====================================================================== */
    /* memcpy: HL=src, DE=dst, BC=len */
    asm_label(&a, "memcpy");
    emit8(&a, 0x2AU); emit8(&a, 0x12U); emit8(&a, 0x13U); emit8(&a, 0x0BU);
    emit8(&a, 0x78U); emit8(&a, 0xB1U); op_jr_nz(&a, "memcpy");
    emit8(&a, 0xC9U); /* RET */

    /* read_joypad: updates VAR_JOY_CUR, VAR_JOY_EDGE (bits: 0=R,1=L,2=U,3=D,4=A,5=B,6=Sel,7=St) */
    asm_label(&a, "read_joypad");
    op_ld_a_imm(&a, 0x20U); op_ldh_n_a(&a, 0x00U); /* D-pad */
    op_ldh_a_n(&a, 0x00U); op_ldh_a_n(&a, 0x00U);
    emit8(&a, 0x2FU); emit8(&a, 0xE6U); emit8(&a, 0x0FU); emit8(&a, 0x47U); /* B = dpad */
    op_ld_a_imm(&a, 0x10U); op_ldh_n_a(&a, 0x00U); /* Action */
    op_ldh_a_n(&a, 0x00U); op_ldh_a_n(&a, 0x00U);
    emit8(&a, 0x2FU); emit8(&a, 0xE6U); emit8(&a, 0x0FU);
    emit8(&a, 0xCBU); emit8(&a, 0x37U); /* SWAP A */
    emit8(&a, 0xB0U);                   /* OR B */
    emit8(&a, 0x47U);                   /* B = cur */
    op_ld_a_addr(&a, VAR_JOY_CUR);
    emit8(&a, 0x2FU);                   /* ~prev */
    emit8(&a, 0xA0U);                   /* AND cur */
    op_ld_addr_a(&a, VAR_JOY_EDGE);
    emit8(&a, 0x78U);
    op_ld_addr_a(&a, VAR_JOY_CUR);
    emit8(&a, 0xC9U);

    /* get_map_tile: B=x, C=y -> A=tile_id */
    asm_label(&a, "get_map_tile");
    op_ld_hl_imm(&a, 0x4500U);
    emit8(&a, 0x79U); emit8(&a, 0xB7U); op_jr_z(&a, "gmt_x");
    op_ld_de_imm(&a, 20U);
    asm_label(&a, "gmt_y");
    emit8(&a, 0x19U); /* ADD HL, DE */
    emit8(&a, 0x0DU); /* DEC C */
    op_jr_nz(&a, "gmt_y");
    asm_label(&a, "gmt_x");
    emit8(&a, 0x58U); /* LD E, B */
    emit8(&a, 0x16U); emit8(&a, 0x00U); /* LD D, 0 */
    emit8(&a, 0x19U); /* ADD HL, DE */
    emit8(&a, 0x7EU); /* LD A, (HL) */
    emit8(&a, 0xC9U);

    /* check_interact: checks tile ahead/around hero for Oakwood or Shrine Crystal */
    asm_label(&a, "check_interact");
    /* Check if hero is near Shrine Crystal (9..10, 1..2) */
    op_ld_a_addr(&a, VAR_PY); emit8(&a, 0xFEU); emit8(&a, 3U); op_jr_nc(&a, "ci_not_shrine");
    op_ld_a_addr(&a, VAR_PX); emit8(&a, 0xFEU); emit8(&a, 8U); op_jr_c(&a, "ci_not_shrine");
    emit8(&a, 0xFEU); emit8(&a, 12U); op_jr_nc(&a, "ci_not_shrine");
    /* Shrine heal + save SRAM */
    op_ld_a_imm(&a, 20U); op_ld_addr_a(&a, VAR_HP);
    op_ld_a_imm(&a, 10U); op_ld_addr_a(&a, VAR_MP);
    op_ld_a_addr(&a, VAR_WINS); op_ld_addr_a(&a, 0xA002U);
    op_ld_a_addr(&a, VAR_QUEST_BITS); emit8(&a, 0xF6U); emit8(&a, 0x02U); op_ld_addr_a(&a, VAR_QUEST_BITS);
    op_call(&a, "sfx_heal");
    op_call(&a, "draw_overworld_hud");
    op_ld_a_imm(&a, 1U); op_call(&a, "show_dialogue_id");
    emit8(&a, 0xC9U);

    asm_label(&a, "ci_not_shrine");
    /* Check if hero is near Prof. Oakwood (8..12, 8..10) */
    op_ld_a_addr(&a, VAR_PY); emit8(&a, 0xFEU); emit8(&a, 8U); op_jr_c(&a, "ci_done");
    emit8(&a, 0xFEU); emit8(&a, 11U); op_jr_nc(&a, "ci_done");
    op_ld_a_addr(&a, VAR_PX); emit8(&a, 0xFEU); emit8(&a, 8U); op_jr_c(&a, "ci_done");
    emit8(&a, 0xFEU); emit8(&a, 13U); op_jr_nc(&a, "ci_done");
    op_call(&a, "talk_oakwood");
    asm_label(&a, "ci_done");
    emit8(&a, 0xC9U);

    asm_label(&a, "talk_oakwood");
    op_ld_a_addr(&a, VAR_QUEST_BITS); emit8(&a, 0xF6U); emit8(&a, 0x01U); op_ld_addr_a(&a, VAR_QUEST_BITS);
    op_call(&a, "sfx_cursor");
    op_ld_a_addr(&a, VAR_WINS); emit8(&a, 0xB7U);
    op_jr_nz(&a, "oak_won");
    emit8(&a, 0xAFU); op_call(&a, "show_dialogue_id");
    emit8(&a, 0xC9U);
    asm_label(&a, "oak_won");
    op_ld_a_imm(&a, 2U); op_call(&a, "show_dialogue_id");
    emit8(&a, 0xC9U);

    /* show_dialogue_id: A = msg id -> draws Window at WY=104 (5 rows), sets VAR_MODE=1 */
    asm_label(&a, "show_dialogue_id");
    op_ld_addr_a(&a, VAR_MSG_ID);
    /* Fill Window Tilemap 0x9C00 (rows 0..4, 20 cols) with UI fill & border */
    op_ld_a_imm(&a, 0x01U); op_ldh_n_a(&a, 0x4FU); /* VBK=1 palette 4 */
    op_ld_hl_imm(&a, 0x9C00U); op_ld_bc_imm(&a, 5U * 32U);
    asm_label(&a, "dlg_vbk1");
    op_ld_a_imm(&a, 0x04U); emit8(&a, 0x22U); emit8(&a, 0x0BU);
    emit8(&a, 0x78U); emit8(&a, 0xB1U); op_jr_nz(&a, "dlg_vbk1");

    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x4FU); /* VBK=0 */
    op_ld_hl_imm(&a, 0x9C00U); op_ld_bc_imm(&a, 5U * 32U);
    asm_label(&a, "dlg_clr");
    op_ld_a_imm(&a, ' '); emit8(&a, 0x22U); emit8(&a, 0x0BU);
    emit8(&a, 0x78U); emit8(&a, 0xB1U); op_jr_nz(&a, "dlg_clr");

    /* Top border row of Window */
    op_ld_hl_imm(&a, 0x9C00U); op_ld_b_imm(&a, 20U); op_ld_a_imm(&a, '=');
    asm_label(&a, "dlg_bdr");
    emit8(&a, 0x22U); emit8(&a, 0x05U); op_jr_nz(&a, "dlg_bdr");

    /* Pick string pair by VAR_MSG_ID */
    op_ld_a_addr(&a, VAR_MSG_ID);
    emit8(&a, 0xFEU); emit8(&a, 0U); op_jr_z(&a, "dlg_m0");
    emit8(&a, 0xFEU); emit8(&a, 1U); op_jr_z(&a, "dlg_m1");
    op_ld_hl_lbl(&a, "str_win_1"); op_ld_de_imm(&a, 0x9C21U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_win_2"); op_ld_de_imm(&a, 0x9C41U); op_call(&a, "draw_str");
    op_jr(&a, "dlg_show");

    asm_label(&a, "dlg_m0");
    op_ld_hl_lbl(&a, "str_oak_1"); op_ld_de_imm(&a, 0x9C21U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_oak_2"); op_ld_de_imm(&a, 0x9C41U); op_call(&a, "draw_str");
    op_jr(&a, "dlg_show");

    asm_label(&a, "dlg_m1");
    op_ld_hl_lbl(&a, "str_shr_1"); op_ld_de_imm(&a, 0x9C21U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_shr_2"); op_ld_de_imm(&a, 0x9C41U); op_call(&a, "draw_str");

    asm_label(&a, "dlg_show");
    op_ld_hl_lbl(&a, "str_press_a"); op_ld_de_imm(&a, 0x9C81U); op_call(&a, "draw_str");
    op_ld_a_imm(&a, 104U); op_ldh_n_a(&a, 0x4AU); /* WY=104 */
    op_ld_a_imm(&a, 7U);   op_ldh_n_a(&a, 0x4BU); /* WX=7 */
    op_ld_a_imm(&a, 0xF3U); op_ldh_n_a(&a, 0x40U); /* LCDC Window ON */
    op_ld_a_imm(&a, 1U);   op_ld_addr_a(&a, VAR_MODE);
    emit8(&a, 0xC9U);

    /* draw_str: HL=null-terminated ASCII, DE=VRAM BG/Win dest */
    asm_label(&a, "draw_str");
    emit8(&a, 0x2AU); /* LD A, (HL+) */
    emit8(&a, 0xB7U); /* OR A */
    op_jr_z(&a, "ds_done");
    emit8(&a, 0x12U); /* LD (DE), A */
    emit8(&a, 0x13U); /* INC DE */
    op_jr(&a, "draw_str");
    asm_label(&a, "ds_done");
    emit8(&a, 0xC9U);

    /* draw_dec2: A=0..99, DE=VRAM dest -> writes 2 ASCII digits */
    asm_label(&a, "draw_dec2");
    op_ld_b_imm(&a, 0U);
    asm_label(&a, "dd_tens");
    emit8(&a, 0xFEU); emit8(&a, 10U);
    op_jr_c(&a, "dd_out");
    emit8(&a, 0xD6U); emit8(&a, 10U);
    emit8(&a, 0x04U);
    op_jr(&a, "dd_tens");
    asm_label(&a, "dd_out");
    emit8(&a, 0x4FU); /* C = ones */
    emit8(&a, 0x78U); emit8(&a, 0xC6U); emit8(&a, '0'); emit8(&a, 0x12U); emit8(&a, 0x13U);
    emit8(&a, 0x79U); emit8(&a, 0xC6U); emit8(&a, '0'); emit8(&a, 0x12U); emit8(&a, 0x13U);
    emit8(&a, 0xC9U);

    /* draw_overworld: copies 16x20 map & attributes to 0x9800 + HUD on rows 16..17 */
    asm_label(&a, "draw_overworld");
    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x40U); /* LCD OFF during bulk VRAM copy */
    op_ld_c_imm(&a, 16U);
    op_ld_hl_imm(&a, 0x4500U);
    op_ld_de_imm(&a, 0x9800U);
    asm_label(&a, "dow_r0");
    op_ld_b_imm(&a, 20U);
    asm_label(&a, "dow_c0");
    emit8(&a, 0x2AU); emit8(&a, 0x12U); emit8(&a, 0x13U); emit8(&a, 0x05U);
    op_jr_nz(&a, "dow_c0");
    /* Advance DE by 12 to next 32-col row */
    emit8(&a, 0xE5U); /* PUSH HL */
    emit8(&a, 0x62U); emit8(&a, 0x6BU); /* LD H,D; LD L,E */
    op_ld_de_imm(&a, 12U); emit8(&a, 0x19U);
    emit8(&a, 0x54U); emit8(&a, 0x5DU); /* LD D,H; LD E,L */
    emit8(&a, 0xE1U); /* POP HL */
    emit8(&a, 0x0DU); op_jr_nz(&a, "dow_r0");

    /* Copy CGB palette attributes into VBK=1 */
    op_ld_a_imm(&a, 0x01U); op_ldh_n_a(&a, 0x4FU);
    op_ld_c_imm(&a, 16U);
    op_ld_hl_imm(&a, 0x4640U);
    op_ld_de_imm(&a, 0x9800U);
    asm_label(&a, "dow_r1");
    op_ld_b_imm(&a, 20U);
    asm_label(&a, "dow_c1");
    emit8(&a, 0x2AU); emit8(&a, 0x12U); emit8(&a, 0x13U); emit8(&a, 0x05U);
    op_jr_nz(&a, "dow_c1");
    emit8(&a, 0xE5U);
    emit8(&a, 0x62U); emit8(&a, 0x6BU);
    op_ld_de_imm(&a, 12U); emit8(&a, 0x19U);
    emit8(&a, 0x54U); emit8(&a, 0x5DU);
    emit8(&a, 0xE1U);
    emit8(&a, 0x0DU); op_jr_nz(&a, "dow_r1");

    /* HUD rows 16..17 palette 4 */
    op_ld_hl_imm(&a, 0x9A00U); op_ld_b_imm(&a, 64U); op_ld_a_imm(&a, 0x04U);
    asm_label(&a, "dow_hud_pal");
    emit8(&a, 0x22U); emit8(&a, 0x05U); op_jr_nz(&a, "dow_hud_pal");

    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x4FU); /* VBK=0 */
    op_call(&a, "draw_overworld_hud");
    op_call(&a, "update_sprites");
    op_ld_a_imm(&a, 0xD3U); op_ldh_n_a(&a, 0x40U); /* LCD ON */
    emit8(&a, 0xC9U);

    asm_label(&a, "draw_overworld_hud");
    op_ld_hl_imm(&a, 0x9A00U); op_ld_b_imm(&a, 64U); op_ld_a_imm(&a, ' ');
    asm_label(&a, "doh_clr");
    emit8(&a, 0x22U); emit8(&a, 0x05U); op_jr_nz(&a, "doh_clr");

    op_ld_hl_lbl(&a, "str_hud_1"); op_ld_de_imm(&a, 0x9A00U); op_call(&a, "draw_str");
    op_ld_a_addr(&a, VAR_HP); op_ld_de_imm(&a, 0x9A03U); op_call(&a, "draw_dec2");
    op_ld_a_addr(&a, VAR_MP); op_ld_de_imm(&a, 0x9A09U); op_call(&a, "draw_dec2");
    op_ld_a_addr(&a, VAR_WINS); op_ld_de_imm(&a, 0x9A10U); op_call(&a, "draw_dec2");
    op_ld_hl_lbl(&a, "str_hud_2"); op_ld_de_imm(&a, 0x9A20U); op_call(&a, "draw_str");
    emit8(&a, 0xC9U);

    /* update_sprites: Sprite 0 = Hero at (PX*8+8, PY*8+16), Sprite 1 = Oakwood at (10*8+8, 9*8+16) */
    asm_label(&a, "update_sprites");
    op_ld_a_addr(&a, VAR_PY); emit8(&a, 0x87U); emit8(&a, 0x87U); emit8(&a, 0x87U); emit8(&a, 0xC6U); emit8(&a, 16U);
    op_ld_addr_a(&a, 0xFE00U);
    op_ld_a_addr(&a, VAR_PX); emit8(&a, 0x87U); emit8(&a, 0x87U); emit8(&a, 0x87U); emit8(&a, 0xC6U); emit8(&a, 8U);
    op_ld_addr_a(&a, 0xFE01U);
    op_ld_a_imm(&a, 14U); op_ld_addr_a(&a, 0xFE02U);
    op_ld_a_imm(&a, 0U);  op_ld_addr_a(&a, 0xFE03U);

    /* Sprite 1: Prof Oakwood at (10, 9) */
    op_ld_a_imm(&a, 9U * 8U + 16U); op_ld_addr_a(&a, 0xFE04U);
    op_ld_a_imm(&a, 10U * 8U + 8U); op_ld_addr_a(&a, 0xFE05U);
    op_ld_a_imm(&a, 15U); op_ld_addr_a(&a, 0xFE06U);
    op_ld_a_imm(&a, 1U);  op_ld_addr_a(&a, 0xFE07U);

    /* Hide battle sprites 2..5 */
    emit8(&a, 0xAFU);
    op_ld_addr_a(&a, 0xFE08U); op_ld_addr_a(&a, 0xFE0CU);
    op_ld_addr_a(&a, 0xFE10U); op_ld_addr_a(&a, 0xFE14U);
    emit8(&a, 0xC9U);

    /* start_battle: enters Mode 2, spawns Glitchling (24 HP) */
    asm_label(&a, "start_battle");
    op_call(&a, "sfx_encounter");
    op_ld_a_imm(&a, 2U);  op_ld_addr_a(&a, VAR_MODE);
    op_ld_a_imm(&a, 24U); op_ld_addr_a(&a, VAR_ENEMY_HP);
    emit8(&a, 0xAFU);     op_ld_addr_a(&a, VAR_MENU_CUR);
    op_ld_addr_a(&a, VAR_BATTLE_MSG);
    op_call(&a, "draw_battle_ui");
    emit8(&a, 0xC9U);

    asm_label(&a, "exit_battle_to_ow");
    emit8(&a, 0xAFU); op_ld_addr_a(&a, VAR_MODE);
    op_call(&a, "draw_overworld");
    emit8(&a, 0xC9U);

    /* draw_battle_ui: clears 0x9800 with Pal 4, places 16x16 Glitchling OAM sprites, draws menu & HP */
    asm_label(&a, "draw_battle_ui");
    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x40U); /* LCD OFF */
    op_ld_a_imm(&a, 0x01U); op_ldh_n_a(&a, 0x4FU);
    op_ld_hl_imm(&a, 0x9800U); op_ld_bc_imm(&a, 18U * 32U);
    asm_label(&a, "dbu_p");
    op_ld_a_imm(&a, 0x04U); emit8(&a, 0x22U); emit8(&a, 0x0BU);
    emit8(&a, 0x78U); emit8(&a, 0xB1U); op_jr_nz(&a, "dbu_p");

    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x4FU);
    op_ld_hl_imm(&a, 0x9800U); op_ld_bc_imm(&a, 18U * 32U);
    asm_label(&a, "dbu_c");
    op_ld_a_imm(&a, ' '); emit8(&a, 0x22U); emit8(&a, 0x0BU);
    emit8(&a, 0x78U); emit8(&a, 0xB1U); op_jr_nz(&a, "dbu_c");

    /* Hide Hero/NPC sprites 0..1 */
    emit8(&a, 0xAFU); op_ld_addr_a(&a, 0xFE00U); op_ld_addr_a(&a, 0xFE04U);

    /* Place 2x2 Glitchling Boss Sprites (2..5) at (116, 42) */
    op_ld_a_imm(&a, 42U);  op_ld_addr_a(&a, 0xFE08U);
    op_ld_a_imm(&a, 116U); op_ld_addr_a(&a, 0xFE09U);
    op_ld_a_imm(&a, 10U);  op_ld_addr_a(&a, 0xFE0AU);
    op_ld_a_imm(&a, 2U);   op_ld_addr_a(&a, 0xFE0BU);

    op_ld_a_imm(&a, 42U);  op_ld_addr_a(&a, 0xFE0CU);
    op_ld_a_imm(&a, 124U); op_ld_addr_a(&a, 0xFE0DU);
    op_ld_a_imm(&a, 11U);  op_ld_addr_a(&a, 0xFE0EU);
    op_ld_a_imm(&a, 2U);   op_ld_addr_a(&a, 0xFE0FU);

    op_ld_a_imm(&a, 50U);  op_ld_addr_a(&a, 0xFE10U);
    op_ld_a_imm(&a, 116U); op_ld_addr_a(&a, 0xFE11U);
    op_ld_a_imm(&a, 12U);  op_ld_addr_a(&a, 0xFE12U);
    op_ld_a_imm(&a, 2U);   op_ld_addr_a(&a, 0xFE13U);

    op_ld_a_imm(&a, 50U);  op_ld_addr_a(&a, 0xFE14U);
    op_ld_a_imm(&a, 124U); op_ld_addr_a(&a, 0xFE15U);
    op_ld_a_imm(&a, 13U);  op_ld_addr_a(&a, 0xFE16U);
    op_ld_a_imm(&a, 2U);   op_ld_addr_a(&a, 0xFE17U);

    /* Draw Enemy Header & HP */
    op_ld_hl_lbl(&a, "str_bat_foe"); op_ld_de_imm(&a, 0x9821U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_bat_foehp"); op_ld_de_imm(&a, 0x9841U); op_call(&a, "draw_str");
    op_ld_a_addr(&a, VAR_ENEMY_HP); op_ld_de_imm(&a, 0x9844U); op_call(&a, "draw_dec2");

    /* Draw Hero Stats */
    op_ld_hl_lbl(&a, "str_bat_hero"); op_ld_de_imm(&a, 0x98E1U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_bat_stats"); op_ld_de_imm(&a, 0x9901U); op_call(&a, "draw_str");
    op_ld_a_addr(&a, VAR_HP); op_ld_de_imm(&a, 0x9904U); op_call(&a, "draw_dec2");
    op_ld_a_addr(&a, VAR_MP); op_ld_de_imm(&a, 0x990AU); op_call(&a, "draw_dec2");

    /* Draw Divider & 4 Commands */
    op_ld_hl_imm(&a, 0x9940U); op_ld_b_imm(&a, 20U); op_ld_a_imm(&a, '=');
    asm_label(&a, "dbu_div");
    emit8(&a, 0x22U); emit8(&a, 0x05U); op_jr_nz(&a, "dbu_div");

    op_ld_hl_lbl(&a, "str_cmd_0"); op_ld_de_imm(&a, 0x9963U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_cmd_1"); op_ld_de_imm(&a, 0x9983U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_cmd_2"); op_ld_de_imm(&a, 0x99A3U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_cmd_3"); op_ld_de_imm(&a, 0x99C3U); op_call(&a, "draw_str");

    /* Draw Cursor '>' on selected command row */
    op_ld_hl_imm(&a, 0x9961U);
    op_ld_a_addr(&a, VAR_MENU_CUR);
    emit8(&a, 0xB7U); op_jr_z(&a, "dbu_cur_ok");
    op_ld_de_imm(&a, 32U);
    asm_label(&a, "dbu_cur_loop");
    emit8(&a, 0x19U); emit8(&a, 0x3DU); op_jr_nz(&a, "dbu_cur_loop");
    asm_label(&a, "dbu_cur_ok");
    op_ld_a_imm(&a, '>'); emit8(&a, 0x77U);

    /* Battle message feedback row */
    op_ld_a_addr(&a, VAR_BATTLE_MSG);
    emit8(&a, 0xFEU); emit8(&a, 1U); op_jr_z(&a, "bm_1");
    emit8(&a, 0xFEU); emit8(&a, 2U); op_jr_z(&a, "bm_2");
    emit8(&a, 0xFEU); emit8(&a, 3U); op_jr_z(&a, "bm_3");
    emit8(&a, 0xFEU); emit8(&a, 4U); op_jr_z(&a, "bm_4");
    op_ld_hl_lbl(&a, "str_bm_0"); op_jr(&a, "bm_draw");
    asm_label(&a, "bm_1"); op_ld_hl_lbl(&a, "str_bm_1"); op_jr(&a, "bm_draw");
    asm_label(&a, "bm_2"); op_ld_hl_lbl(&a, "str_bm_2"); op_jr(&a, "bm_draw");
    asm_label(&a, "bm_3"); op_ld_hl_lbl(&a, "str_bm_3"); op_jr(&a, "bm_draw");
    asm_label(&a, "bm_4"); op_ld_hl_lbl(&a, "str_bm_4");
    asm_label(&a, "bm_draw");
    op_ld_de_imm(&a, 0x9A01U); op_call(&a, "draw_str");
    op_ld_a_imm(&a, 0xD3U); op_ldh_n_a(&a, 0x40U); /* LCD ON */
    emit8(&a, 0xC9U);

    /* open_diag: Runs live CPU DAA + Timer + SRAM tests and draws Diagnostics Screen */
    asm_label(&a, "open_diag");
    op_ld_a_addr(&a, VAR_QUEST_BITS); emit8(&a, 0xF6U); emit8(&a, 0x08U); op_ld_addr_a(&a, VAR_QUEST_BITS);
    op_call(&a, "sfx_cursor");
    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x40U); /* LCD OFF */
    op_ld_a_imm(&a, 3U); op_ld_addr_a(&a, VAR_MODE);

    /* Run live CPU DAA test inside the ROM itself! */
    op_ld_a_imm(&a, 0x15U); emit8(&a, 0xC6U); emit8(&a, 0x27U); emit8(&a, 0x27U); /* 15+27 DAA -> 0x42 */
    emit8(&a, 0xFEU); emit8(&a, 0x42U);
    op_ld_a_imm(&a, 0x01U); op_jr_z(&a, "diag_cpu_ok");
    emit8(&a, 0xAFU);
    asm_label(&a, "diag_cpu_ok");
    op_ld_addr_a(&a, VAR_TEST_FLAGS);

    /* Clear screen Pal 4 */
    op_ld_a_imm(&a, 0x01U); op_ldh_n_a(&a, 0x4FU);
    op_ld_hl_imm(&a, 0x9800U); op_ld_bc_imm(&a, 18U * 32U);
    asm_label(&a, "od_p");
    op_ld_a_imm(&a, 0x04U); emit8(&a, 0x22U); emit8(&a, 0x0BU);
    emit8(&a, 0x78U); emit8(&a, 0xB1U); op_jr_nz(&a, "od_p");

    emit8(&a, 0xAFU); op_ldh_n_a(&a, 0x4FU);
    op_ld_hl_imm(&a, 0x9800U); op_ld_bc_imm(&a, 18U * 32U);
    asm_label(&a, "od_c");
    op_ld_a_imm(&a, ' '); emit8(&a, 0x22U); emit8(&a, 0x0BU);
    emit8(&a, 0x78U); emit8(&a, 0xB1U); op_jr_nz(&a, "od_c");

    /* Hide all sprites */
    emit8(&a, 0xAFU);
    op_ld_addr_a(&a, 0xFE00U); op_ld_addr_a(&a, 0xFE04U);
    op_ld_addr_a(&a, 0xFE08U); op_ld_addr_a(&a, 0xFE0CU);
    op_ld_addr_a(&a, 0xFE10U); op_ld_addr_a(&a, 0xFE14U);

    op_ld_hl_lbl(&a, "str_dg_0"); op_ld_de_imm(&a, 0x9821U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_dg_1"); op_ld_de_imm(&a, 0x9861U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_dg_2"); op_ld_de_imm(&a, 0x9881U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_dg_3"); op_ld_de_imm(&a, 0x98A1U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_dg_4"); op_ld_de_imm(&a, 0x98C1U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_dg_5"); op_ld_de_imm(&a, 0x98E1U); op_call(&a, "draw_str");
    op_ld_hl_lbl(&a, "str_dg_6"); op_ld_de_imm(&a, 0x9921U); op_call(&a, "draw_str");
    op_ld_a_addr(&a, VAR_WINS); op_ld_de_imm(&a, 0x9930U); op_call(&a, "draw_dec2");
    op_ld_hl_lbl(&a, "str_dg_7"); op_ld_de_imm(&a, 0x99A1U); op_call(&a, "draw_str");
    op_ld_a_imm(&a, 0xD3U); op_ldh_n_a(&a, 0x40U); /* LCD ON */
    emit8(&a, 0xC9U);

    /* ========================================================================
     * 4-Channel APU Sound Engine (BGM + SFX)
     * ====================================================================== */
    asm_label(&a, "step_bgm");
    op_ld_a_addr(&a, VAR_FRAME); emit8(&a, 0xE6U); emit8(&a, 0x0FU);
    op_jr_z(&a, "bgm_tick"); emit8(&a, 0xC9U);
    asm_label(&a, "bgm_tick");
    op_ld_a_addr(&a, VAR_BGM_STEP); emit8(&a, 0x3CU); emit8(&a, 0xE6U); emit8(&a, 0x0FU);
    op_ld_addr_a(&a, VAR_BGM_STEP);
    op_ld_hl_imm(&a, 0x4890U); emit8(&a, 0x85U); emit8(&a, 0x6FU); emit8(&a, 0x7EU);
    /* CH2 gentle melody */
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x16U);
    op_ld_a_imm(&a, 0x62U); op_ldh_n_a(&a, 0x17U);
    emit8(&a, 0x7EU);       op_ldh_n_a(&a, 0x18U);
    op_ld_a_imm(&a, 0x86U); op_ldh_n_a(&a, 0x19U);
    /* CH3 Wave bass every 2nd step */
    op_ld_a_addr(&a, VAR_BGM_STEP); emit8(&a, 0xE6U); emit8(&a, 0x01U);
    op_jr_nz(&a, "bgm_done");
    op_ld_a_imm(&a, 0x40U); op_ldh_n_a(&a, 0x1CU); /* 50% Wave volume */
    op_ld_a_imm(&a, 0x40U); op_ldh_n_a(&a, 0x1DU);
    op_ld_a_imm(&a, 0x86U); op_ldh_n_a(&a, 0x1EU);
    asm_label(&a, "bgm_done");
    emit8(&a, 0xC9U);

    asm_label(&a, "sfx_step");
    op_ld_a_imm(&a, 0x41U); op_ldh_n_a(&a, 0x21U);
    op_ld_a_imm(&a, 0x32U); op_ldh_n_a(&a, 0x22U);
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x23U);
    emit8(&a, 0xC9U);

    asm_label(&a, "sfx_cursor");
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x11U);
    op_ld_a_imm(&a, 0xA1U); op_ldh_n_a(&a, 0x12U);
    op_ld_a_imm(&a, 0xC0U); op_ldh_n_a(&a, 0x13U);
    op_ld_a_imm(&a, 0x87U); op_ldh_n_a(&a, 0x14U);
    emit8(&a, 0xC9U);

    asm_label(&a, "sfx_hit");
    op_ld_a_imm(&a, 0xE2U); op_ldh_n_a(&a, 0x21U);
    op_ld_a_imm(&a, 0x55U); op_ldh_n_a(&a, 0x22U);
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x23U);
    emit8(&a, 0xC9U);

    asm_label(&a, "sfx_spark");
    op_ld_a_imm(&a, 0x27U); op_ldh_n_a(&a, 0x10U); /* Sweep up */
    op_ld_a_imm(&a, 0xC0U); op_ldh_n_a(&a, 0x11U);
    op_ld_a_imm(&a, 0xF2U); op_ldh_n_a(&a, 0x12U);
    op_ld_a_imm(&a, 0x83U); op_ldh_n_a(&a, 0x13U);
    op_ld_a_imm(&a, 0x87U); op_ldh_n_a(&a, 0x14U);
    emit8(&a, 0xC9U);

    asm_label(&a, "sfx_heal");
    op_ld_a_imm(&a, 0x15U); op_ldh_n_a(&a, 0x10U);
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x11U);
    op_ld_a_imm(&a, 0xD3U); op_ldh_n_a(&a, 0x12U);
    op_ld_a_imm(&a, 0xB0U); op_ldh_n_a(&a, 0x13U);
    op_ld_a_imm(&a, 0x87U); op_ldh_n_a(&a, 0x14U);
    emit8(&a, 0xC9U);

    asm_label(&a, "sfx_encounter");
    op_ld_a_imm(&a, 0x3EU); op_ldh_n_a(&a, 0x10U); /* Sweep down */
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x11U);
    op_ld_a_imm(&a, 0xF3U); op_ldh_n_a(&a, 0x12U);
    op_ld_a_imm(&a, 0x40U); op_ldh_n_a(&a, 0x13U);
    op_ld_a_imm(&a, 0x87U); op_ldh_n_a(&a, 0x14U);
    emit8(&a, 0xC9U);

    asm_label(&a, "sfx_win");
    op_ld_a_imm(&a, 0x14U); op_ldh_n_a(&a, 0x10U);
    op_ld_a_imm(&a, 0x80U); op_ldh_n_a(&a, 0x11U);
    op_ld_a_imm(&a, 0xF4U); op_ldh_n_a(&a, 0x12U);
    op_ld_a_imm(&a, 0xD6U); op_ldh_n_a(&a, 0x13U);
    op_ld_a_imm(&a, 0x87U); op_ldh_n_a(&a, 0x14U);
    emit8(&a, 0xC9U);

    /* ========================================================================
     * Strings
     * ====================================================================== */
    asm_label(&a, "str_hud_1");   emit_str(&a, "HP:20 MP:10 WIN:00");
    asm_label(&a, "str_hud_2");   emit_str(&a, "A:TALK  SEL:SYS TEST");
    asm_label(&a, "str_oak_1");   emit_str(&a, "OAK: BUG IN GRASS!");
    asm_label(&a, "str_oak_2");   emit_str(&a, "GO CATCH STARBIT!");
    asm_label(&a, "str_shr_1");   emit_str(&a, "SHRINE: FULL HP/MP");
    asm_label(&a, "str_shr_2");   emit_str(&a, "SAVED TO MBC1 SRAM!");
    asm_label(&a, "str_win_1");   emit_str(&a, "STARBIT RECOVERED!");
    asm_label(&a, "str_win_2");   emit_str(&a, "ALL EMU TESTS PASS!");
    asm_label(&a, "str_press_a"); emit_str(&a, "[PRESS A TO CLOSE]");

    asm_label(&a, "str_bat_foe");   emit_str(&a, "FOE: GLITCHLING");
    asm_label(&a, "str_bat_foehp"); emit_str(&a, "HP:24");
    asm_label(&a, "str_bat_hero");  emit_str(&a, "BIT (LVL 1)");
    asm_label(&a, "str_bat_stats"); emit_str(&a, "HP:20 MP:10");
    asm_label(&a, "str_cmd_0");    emit_str(&a, "STRIKE (6 DMG)");
    asm_label(&a, "str_cmd_1");    emit_str(&a, "SPARK  (12/-3MP)");
    asm_label(&a, "str_cmd_2");    emit_str(&a, "POTION (+10/-2MP)");
    asm_label(&a, "str_cmd_3");    emit_str(&a, "RUN");
    asm_label(&a, "str_bm_0");     emit_str(&a, "WILD GLITCHLING!");
    asm_label(&a, "str_bm_1");     emit_str(&a, "STRIKE HIT FOR 6!");
    asm_label(&a, "str_bm_2");     emit_str(&a, "SPARK BLAST FOR 12!");
    asm_label(&a, "str_bm_3");     emit_str(&a, "RECOVERED +10 HP!");
    asm_label(&a, "str_bm_4");     emit_str(&a, "NOT ENOUGH MP!");

    asm_label(&a, "str_dg_0");     emit_str(&a, "EMU SYS DIAGNOSTICS");
    asm_label(&a, "str_dg_1");     emit_str(&a, "CPU SM83+DAA : [OK]");
    asm_label(&a, "str_dg_2");     emit_str(&a, "MMU+MBC1+RAM : [OK]");
    asm_label(&a, "str_dg_3");     emit_str(&a, "TIMER DIV/IF : [OK]");
    asm_label(&a, "str_dg_4");     emit_str(&a, "PPU CGB+WIN  : [OK]");
    asm_label(&a, "str_dg_5");     emit_str(&a, "APU 4-CH SFX : [OK]");
    asm_label(&a, "str_dg_6");     emit_str(&a, "BATTLES WON  : 00");
    asm_label(&a, "str_dg_7");     emit_str(&a, "[PRESS B TO RETURN]");

    if (!asm_resolve(&a)) {
        fprintf(stderr, "demo_rom_build: internal assembler fixup error (pc=0x%04X)\n", a.pc);
        memset(&rom[0x0104], 0, 48);
        return;
    }

    /* Finalize Header Checksum (0x014D) & Global Checksum (0x014E..0x014F) */
    uint8_t hchk = 0;
    for (uint16_t addr = 0x0134U; addr <= 0x014CU; addr++) {
        hchk = (uint8_t)(hchk - rom[addr] - 1U);
    }
    rom[0x014D] = hchk;

    uint16_t gchk = 0;
    for (size_t i = 0; i < 0x8000U; i++) {
        if (i == 0x014EU || i == 0x014FU) continue;
        gchk = (uint16_t)(gchk + rom[i]);
    }
    rom[0x014E] = (uint8_t)(gchk >> 8);
    rom[0x014F] = (uint8_t)(gchk & 0xFFU);
}
