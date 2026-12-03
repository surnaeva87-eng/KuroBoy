#ifndef GB_H
#define GB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Hardware Constants (DMG & CGB)
 * ========================================================================== */
#define GB_SCREEN_W       160
#define GB_SCREEN_H       144
#define GB_FRAME_PIXELS   (GB_SCREEN_W * GB_SCREEN_H)

#define GB_CPU_FREQ_HZ    4194304U
#define GB_CYCLES_FRAME   70224U
#define GB_SCANLINE_DOTS  456U

#define APU_SAMPLE_RATE   48000U
#define APU_RING_FRAMES   4096U /* Must be power of 2 */
#define APU_RING_MASK     (APU_RING_FRAMES - 1U)

#define REWIND_SLOTS      180U  /* 180 snapshots * every 10 frames = ~30 sec */
#define REWIND_INTERVAL   10U

/* Branch prediction hints for hot CPU/MMU paths */
#if defined(__GNUC__) || defined(__clang__)
#  define GB_LIKELY(x)   __builtin_expect(!!(x), 1)
#  define GB_UNLIKELY(x) __builtin_expect(!!(x), 0)
#  define GB_INLINE      static inline __attribute__((always_inline))
#else
#  define GB_LIKELY(x)   (x)
#  define GB_UNLIKELY(x) (x)
#  define GB_INLINE      static inline
#endif

/* Interrupt bits */
enum {
    INT_VBLANK = 1U << 0,
    INT_STAT   = 1U << 1,
    INT_TIMER  = 1U << 2,
    INT_SERIAL = 1U << 3,
    INT_JOYPAD = 1U << 4
};

/* Joypad button indices */
typedef enum {
    BTN_RIGHT = 0,
    BTN_LEFT,
    BTN_UP,
    BTN_DOWN,
    BTN_A,
    BTN_B,
    BTN_SELECT,
    BTN_START,
    BTN_COUNT
} GB_Button;

typedef enum {
    MBC_NONE = 0,
    MBC_1,
    MBC_2,
    MBC_3,
    MBC_5
} MBC_Type;

typedef enum {
    PALETTE_DMG_CLASSIC = 0,
    PALETTE_POCKET_GRAY,
    PALETTE_LIGHT_CYAN,
    PALETTE_AMBER_CRT,
    PALETTE_SGB_WARM,
    PALETTE_BGB_CRISP,
    PALETTE_COUNT
} DMG_PalettePreset;

typedef enum {
    EFFECT_NONE = 0,
    EFFECT_LCD_GRID,
    EFFECT_SCANLINES,
    EFFECT_FRAME_BLEND,
    EFFECT_COUNT
} Video_Effect;

/* ============================================================================
 * User Controls & Preferences Config (gbc_emu.ini)
 * ========================================================================== */
typedef struct {
    char key_buttons[BTN_COUNT][32];
    char key_turbo[32];
    char key_pause[32];
    char key_mute[32];
    char key_palette[32];
    char key_effect[32];
    char key_rewind[32];
    char key_save[32];
    char key_load[32];
    char key_slot_next[32];
    char key_screenshot[32];
    char key_frame_step[32];
    char key_reset[32];
    char key_remap[32];
    char key_quit[32];

    int               scale;
    DMG_PalettePreset palette;
    Video_Effect      effect;
    int               volume_pct;       /* 0..100 */
    int               gamepad_deadzone; /* 2000..24000 */
    bool              rewind_enabled;
    bool              vsync;
    bool              force_dmg;
    char              ini_path[512];
} GB_Config;

/* ============================================================================
 * CPU State (Sharp SM83 / LR35902)
 * ========================================================================== */
typedef struct {
    union {
        struct { uint8_t f, a; };
        uint16_t af;
    };
    union {
        struct { uint8_t c, b; };
        uint16_t bc;
    };
    union {
        struct { uint8_t e, d; };
        uint16_t de;
    };
    union {
        struct { uint8_t l, h; };
        uint16_t hl;
    };
    uint16_t sp;
    uint16_t pc;

    bool ime;
    bool ime_pending;
    bool halted;
    bool halt_bug;
    bool stopped;
} GB_CPU;

/* ============================================================================
 * Cartridge & MBC State
 * ========================================================================== */
typedef struct {
    uint8_t  sec;
    uint8_t  min;
    uint8_t  hour;
    uint16_t day;
    bool     halt;
    bool     carry;
    uint64_t last_epoch;
} MBC3_RTC;

typedef struct {
    uint8_t *rom;
    size_t   rom_size;
    uint16_t rom_banks;

    uint8_t *ram;
    size_t   ram_size;
    uint8_t  ram_banks;

    MBC_Type mbc_type;
    bool     has_battery;
    bool     has_rtc;
    bool     ram_enabled;
    bool     ram_dirty;

    uint16_t rom_bank;
    uint8_t  ram_bank;
    uint8_t  mbc1_mode;
    uint8_t  rtc_reg;
    uint8_t  rtc_latch_prev;
    MBC3_RTC rtc;
    MBC3_RTC rtc_latched;

    char     save_path[1024];
    char     state_prefix[1024];
    char     title[17];
    bool     is_cgb_cart;
    bool     cgb_only;
} GB_Cart;

/* ============================================================================
 * PPU State (DMG + CGB)
 * ========================================================================== */
typedef struct {
    uint8_t  lcdc;
    uint8_t  stat;
    uint8_t  scy;
    uint8_t  scx;
    uint8_t  ly;
    uint8_t  lyc;
    uint8_t  bgp;
    uint8_t  obp0;
    uint8_t  obp1;
    uint8_t  wy;
    uint8_t  wx;

    /* CGB Palette Registers & Memory */
    uint8_t  bcps;
    uint8_t  ocps;
    uint8_t  bg_cram[64];
    uint8_t  obj_cram[64];
    uint32_t bg_pal_rgb[8][4];
    uint32_t obj_pal_rgb[8][4];

    /* Internal timing & state */
    uint32_t dot_clock;
    uint8_t  mode;
    uint8_t  window_line;
    bool     window_triggered_frame;
    bool     stat_irq_line;
    bool     frame_ready;

    DMG_PalettePreset dmg_preset;

    /* Precomputed RGB555 -> ARGB8888 LUT for zero-cost CGB color lookup */
    uint32_t rgb555_lut[32768];
    uint32_t framebuffer[GB_FRAME_PIXELS];
} GB_PPU;

/* ============================================================================
 * APU State (4-Channel Sound + Lock-Free SPSC Ring Buffer)
 * ========================================================================== */
typedef struct {
    bool     enabled;
    bool     dac_enabled;
    bool     length_enabled;
    uint16_t length_counter;
    uint16_t timer;
    uint16_t frequency;
    uint8_t  duty;
    uint8_t  duty_pos;
    uint8_t  volume;
    uint8_t  env_init_vol;
    bool     env_add;
    uint8_t  env_period;
    uint8_t  env_timer;
    /* Sweep (Channel 1 only) */
    uint8_t  sweep_period;
    bool     sweep_neg;
    uint8_t  sweep_shift;
    uint16_t sweep_shadow;
    uint8_t  sweep_timer;
    bool     sweep_enabled;
    bool     sweep_neg_used;
} APU_Pulse;

typedef struct {
    bool     enabled;
    bool     dac_enabled;
    bool     length_enabled;
    uint16_t length_counter;
    uint16_t timer;
    uint16_t frequency;
    uint8_t  vol_code;
    uint8_t  sample_pos;
    uint8_t  wave_ram[16];
} APU_Wave;

typedef struct {
    bool     enabled;
    bool     dac_enabled;
    bool     length_enabled;
    uint16_t length_counter;
    uint16_t timer;
    uint8_t  clock_shift;
    bool     width_mode_7;
    uint8_t  divisor_code;
    uint16_t lfsr;
    uint8_t  volume;
    uint8_t  env_init_vol;
    bool     env_add;
    uint8_t  env_period;
    uint8_t  env_timer;
} APU_Noise;

typedef struct {
    /* Interleaved stereo int16_t frames: [L0, R0, L1, R1, ...] */
    int16_t            samples[APU_RING_FRAMES * 2];
    volatile uint32_t  write_idx;
    volatile uint32_t  read_idx;
} APU_RingBuffer;

typedef struct {
    bool      master_enable;
    uint8_t   nr50; /* Master volume & Vin */
    uint8_t   nr51; /* Stereo panning */

    APU_Pulse ch1;
    APU_Pulse ch2;
    APU_Wave  ch3;
    APU_Noise ch4;

    uint32_t  frame_seq_timer;
    uint8_t   frame_seq_step;

    /* Fixed-point accumulator for 4.194304 MHz -> 48 kHz downsampling */
    uint64_t  sample_accum;
    int32_t   mix_accum_l;
    int32_t   mix_accum_r;
    uint32_t  mix_count;

    /* Simple first-order DC-blocking high-pass filter state */
    float     hp_prev_in_l;
    float     hp_prev_out_l;
    float     hp_prev_in_r;
    float     hp_prev_out_r;

    bool      muted;
    float     master_gain;
    APU_RingBuffer ring;
} GB_APU;

/* ============================================================================
 * Timer & Joypad
 * ========================================================================== */
typedef struct {
    uint16_t div_counter; /* Upper 8 bits = FF04 (DIV) */
    uint8_t  tima;        /* FF05 */
    uint8_t  tma;         /* FF06 */
    uint8_t  tac;         /* FF07 */
    bool     prev_bit;
    bool     overflow_pending;
    uint8_t  overflow_delay;
} GB_Timer;

typedef struct {
    uint8_t select_bits; /* Bits 4 & 5 of FF00 */
    uint8_t state;       /* Bitmask of pressed buttons (1 = pressed) */
} GB_Joypad;

/* ============================================================================
 * In-Memory Snapshot for Zero-Allocation Rewind
 * ========================================================================== */
typedef struct {
    GB_CPU    cpu;
    GB_Timer  timer;
    uint8_t   vram[2][0x2000];
    uint8_t   wram[8][0x1000];
    uint8_t   oam[0xA0];
    uint8_t   hram[0x7F];
    bool      double_speed;
    bool      speed_switch_armed;
    uint8_t   vram_bank;
    uint8_t   wram_bank;
    uint8_t   ie;
    uint8_t   if_reg;
    uint16_t  rom_bank;
    uint8_t   ram_bank;
    uint8_t   mbc1_mode;
    bool      ram_enabled;
    uint8_t   ppu_state[256]; /* Raw copy of PPU registers & CRAM */
    uint8_t  *cart_ram;
} GB_Snapshot;

/* ============================================================================
 * Complete Emulator Machine Context (Contiguous Cache-Friendly Layout)
 * ========================================================================== */
typedef struct GB_Core {
    GB_CPU    cpu;
    GB_Cart   cart;
    GB_PPU    ppu;
    GB_APU    apu;
    GB_Timer  timer;
    GB_Joypad joypad;

    /* Core Memory Arrays */
    uint8_t   vram[2][0x2000];  /* 16KB CGB VRAM (8KB DMG) */
    uint8_t   wram[8][0x1000];  /* 32KB CGB WRAM (8KB DMG) */
    uint8_t   oam[0xA0];        /* 160B OAM */
    uint8_t   hram[0x7F];       /* 127B High RAM */
    uint8_t   io_unmapped[0x80];

    /* CGB Control & DMA Registers */
    bool      cgb_mode;
    bool      double_speed;
    bool      speed_switch_armed;
    uint8_t   vram_bank;        /* FF4F */
    uint8_t   wram_bank;        /* FF70 (1..7) */
    uint16_t  hdma_src;
    uint16_t  hdma_dst;
    uint8_t   hdma_len;
    bool      hdma_active;
    bool      hdma_hblank;

    /* Interrupt Registers */
    uint8_t   ie;               /* FFFF */
    uint8_t   if_reg;           /* FF0F */

    /* O(1) 256-byte Page Lookup Tables for Fast Memory Access */
    const uint8_t *read_page[256];
    uint8_t       *write_page[256];

    uint64_t  total_t_cycles;
    uint32_t  frame_cycles;
} GB_Core;

/* ============================================================================
 * Public API
 * ========================================================================== */
bool gb_init(GB_Core *gb, const char *rom_path, bool force_dmg);
bool gb_init_memory(GB_Core *gb, const uint8_t *rom_data, size_t rom_size, bool force_dmg);
void gb_destroy(GB_Core *gb);
void gb_reset(GB_Core *gb);
void gb_run_frame(GB_Core *gb);
void demo_rom_build(uint8_t *rom, size_t rom_size);

/* Memory & MMU */
void    mmu_init_tables(GB_Core *gb);
void    mmu_update_rom_bank(GB_Core *gb);
void    mmu_update_ram_bank(GB_Core *gb);
void    mmu_update_vram_bank(GB_Core *gb);
void    mmu_update_wram_bank(GB_Core *gb);
uint8_t mmu_read_slow(GB_Core *gb, uint16_t addr);
void    mmu_write_slow(GB_Core *gb, uint16_t addr, uint8_t val);
void    mmu_step_hdma_hblank(GB_Core *gb);

GB_INLINE uint8_t gb_read8(GB_Core *gb, uint16_t addr) {
    const uint8_t *page = gb->read_page[addr >> 8];
    if (GB_LIKELY(page != NULL)) {
        return page[addr & 0xFFU];
    }
    return mmu_read_slow(gb, addr);
}

GB_INLINE void gb_write8(GB_Core *gb, uint16_t addr, uint8_t val) {
    uint8_t *page = gb->write_page[addr >> 8];
    if (GB_LIKELY(page != NULL)) {
        page[addr & 0xFFU] = val;
        return;
    }
    mmu_write_slow(gb, addr, val);
}

GB_INLINE uint16_t gb_read16(GB_Core *gb, uint16_t addr) {
    uint8_t lo = gb_read8(gb, addr);
    uint8_t hi = gb_read8(gb, (uint16_t)(addr + 1U));
    return (uint16_t)lo | ((uint16_t)hi << 8);
}

GB_INLINE void gb_write16(GB_Core *gb, uint16_t addr, uint16_t val) {
    gb_write8(gb, addr, (uint8_t)(val & 0xFFU));
    gb_write8(gb, (uint16_t)(addr + 1U), (uint8_t)(val >> 8));
}

GB_INLINE void gb_request_irq(GB_Core *gb, uint8_t irq_mask) {
    gb->if_reg |= irq_mask;
}

/* Subsystems */
void    cpu_init(GB_Core *gb);
uint8_t cpu_step(GB_Core *gb);

void    mbc_ensure_saves_dir(void);
bool    mbc_load_rom(GB_Core *gb, const char *rom_path);
bool    mbc_load_memory(GB_Core *gb, const uint8_t *data, size_t size, const char *save_base);
void    mbc_unload(GB_Core *gb);
void    mbc_save_ram(GB_Core *gb);
uint8_t mbc_read_ram(GB_Core *gb, uint16_t addr);
void    mbc_write_ram(GB_Core *gb, uint16_t addr, uint8_t val);
void    mbc_write_reg(GB_Core *gb, uint16_t addr, uint8_t val);

void    ppu_init(GB_Core *gb);
void    ppu_step(GB_Core *gb, uint32_t t_cycles);
void    ppu_cycle_dmg_palette(GB_Core *gb);
uint8_t ppu_read_reg(GB_Core *gb, uint16_t addr);
void    ppu_write_reg(GB_Core *gb, uint16_t addr, uint8_t val);

void    apu_init(GB_Core *gb);
void    apu_step(GB_Core *gb, uint32_t base_t_cycles);
uint8_t apu_read_reg(GB_Core *gb, uint16_t addr);
void    apu_write_reg(GB_Core *gb, uint16_t addr, uint8_t val);
size_t  apu_ring_read(GB_APU *apu, int16_t *out_stereo, size_t max_frames);
size_t  apu_ring_available(const GB_APU *apu);

void    timer_init(GB_Core *gb);
void    timer_step(GB_Core *gb, uint32_t t_cycles);
uint8_t timer_read_reg(GB_Core *gb, uint16_t addr);
void    timer_write_reg(GB_Core *gb, uint16_t addr, uint8_t val);

void    joypad_init(GB_Core *gb);
void    joypad_set_button(GB_Core *gb, GB_Button btn, bool pressed);
uint8_t joypad_read(const GB_Core *gb);
void    joypad_write(GB_Core *gb, uint8_t val);

/* Save State & In-Memory Rewind Snapshots */
bool    gb_save_state(const GB_Core *gb, int slot);
bool    gb_load_state(GB_Core *gb, int slot);
void    gb_capture_snapshot(const GB_Core *gb, GB_Snapshot *snap);
void    gb_restore_snapshot(GB_Core *gb, const GB_Snapshot *snap);

/* INI Configuration */
void    config_set_defaults(GB_Config *cfg);
bool    config_load(GB_Config *cfg, const char *path);
bool    config_save(const GB_Config *cfg, const char *path);

/* SDL2 Frontend */
int     sdl_frontend_run(GB_Core *gb, const GB_Config *cfg);

#ifdef __cplusplus
}
#endif

#endif /* GB_H */
