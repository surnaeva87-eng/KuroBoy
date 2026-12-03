#include "gb.h"
#include <string.h>

static const uint8_t duty_table[4][8] = {
    { 0, 0, 0, 0, 0, 0, 0, 1 }, /* 12.5% */
    { 1, 0, 0, 0, 0, 0, 0, 1 }, /* 25%   */
    { 1, 0, 0, 0, 0, 1, 1, 1 }, /* 50%   */
    { 0, 1, 1, 1, 1, 1, 1, 0 }  /* 75%   */
};

static const uint16_t noise_divisors[8] = { 8, 16, 32, 48, 64, 80, 96, 112 };

void apu_init(GB_Core *gb) {
    GB_APU *a = &gb->apu;
    bool muted = a->muted;
    float gain = (a->master_gain > 0.0f) ? a->master_gain : 0.75f;
    memset(a, 0, sizeof(*a));
    a->muted = muted;
    a->master_gain = gain;
    a->ch4.lfsr = 0x7FFFU;
    a->master_enable = true;
    a->nr50 = 0x77U;
    a->nr51 = 0xF3U;
}

static uint16_t calc_sweep_freq(APU_Pulse *p) {
    uint16_t delta = p->sweep_shadow >> p->sweep_shift;
    uint16_t next = p->sweep_neg ? (uint16_t)(p->sweep_shadow - delta)
                                 : (uint16_t)(p->sweep_shadow + delta);
    if (p->sweep_neg) p->sweep_neg_used = true;
    if (next > 2047U) p->enabled = false;
    return next;
}

static void step_length(GB_APU *a) {
    if (a->ch1.length_enabled && a->ch1.length_counter > 0U && --a->ch1.length_counter == 0U) a->ch1.enabled = false;
    if (a->ch2.length_enabled && a->ch2.length_counter > 0U && --a->ch2.length_counter == 0U) a->ch2.enabled = false;
    if (a->ch3.length_enabled && a->ch3.length_counter > 0U && --a->ch3.length_counter == 0U) a->ch3.enabled = false;
    if (a->ch4.length_enabled && a->ch4.length_counter > 0U && --a->ch4.length_counter == 0U) a->ch4.enabled = false;
}

static void step_pulse_env(APU_Pulse *p) {
    if (p->env_period == 0U) return;
    if (p->env_timer > 0U) p->env_timer--;
    if (p->env_timer == 0U) {
        p->env_timer = p->env_period;
        if (p->env_add && p->volume < 15U) p->volume++;
        else if (!p->env_add && p->volume > 0U) p->volume--;
    }
}

static void step_noise_env(APU_Noise *n) {
    if (n->env_period == 0U) return;
    if (n->env_timer > 0U) n->env_timer--;
    if (n->env_timer == 0U) {
        n->env_timer = n->env_period;
        if (n->env_add && n->volume < 15U) n->volume++;
        else if (!n->env_add && n->volume > 0U) n->volume--;
    }
}

static void step_sweep(APU_Pulse *p) {
    if (p->sweep_timer > 0U) p->sweep_timer--;
    if (p->sweep_timer == 0U) {
        p->sweep_timer = p->sweep_period ? p->sweep_period : 8U;
        if (p->sweep_enabled && p->sweep_period > 0U) {
            uint16_t next = calc_sweep_freq(p);
            if (next <= 2047U && p->sweep_shift > 0U) {
                p->frequency = next;
                p->sweep_shadow = next;
                (void)calc_sweep_freq(p);
            }
        }
    }
}

static void step_frame_sequencer(GB_APU *a) {
    switch (a->frame_seq_step & 7U) {
        case 0: step_length(a); break;
        case 2: step_length(a); step_sweep(&a->ch1); break;
        case 4: step_length(a); break;
        case 6: step_length(a); step_sweep(&a->ch1); break;
        case 7:
            step_pulse_env(&a->ch1);
            step_pulse_env(&a->ch2);
            step_noise_env(&a->ch4);
            break;
        default: break;
    }
    a->frame_seq_step = (a->frame_seq_step + 1U) & 7U;
}

static void push_ring_sample(GB_APU *a, int16_t l, int16_t r) {
    uint32_t w = a->ring.write_idx;
    uint32_t next_w = w + 1U;
    if ((next_w - a->ring.read_idx) <= APU_RING_FRAMES) {
        uint32_t idx = (w & APU_RING_MASK) * 2U;
        a->ring.samples[idx] = l;
        a->ring.samples[idx + 1U] = r;
        __atomic_store_n(&a->ring.write_idx, next_w, __ATOMIC_RELEASE);
    }
}

size_t apu_ring_available(const GB_APU *apu) {
    uint32_t w = __atomic_load_n(&apu->ring.write_idx, __ATOMIC_ACQUIRE);
    uint32_t r = apu->ring.read_idx;
    return (size_t)(w - r);
}

size_t apu_ring_read(GB_APU *apu, int16_t *out_stereo, size_t max_frames) {
    uint32_t w = __atomic_load_n(&apu->ring.write_idx, __ATOMIC_ACQUIRE);
    uint32_t r = apu->ring.read_idx;
    uint32_t avail = w - r;
    uint32_t count = (avail < (uint32_t)max_frames) ? avail : (uint32_t)max_frames;

    for (uint32_t i = 0; i < count; i++) {
        uint32_t idx = ((r + i) & APU_RING_MASK) * 2U;
        out_stereo[i * 2U]      = apu->ring.samples[idx];
        out_stereo[i * 2U + 1U] = apu->ring.samples[idx + 1U];
    }
    __atomic_store_n(&apu->ring.read_idx, r + count, __ATOMIC_RELEASE);
    return count;
}

void apu_step(GB_Core *gb, uint32_t base_t_cycles) {
    GB_APU *a = &gb->apu;

    a->frame_seq_timer += base_t_cycles;
    while (a->frame_seq_timer >= 8192U) {
        a->frame_seq_timer -= 8192U;
        if (a->master_enable) step_frame_sequencer(a);
    }

    if (a->master_enable) {
        /* Channel 1 timer */
        if (a->ch1.enabled) {
            uint16_t period = (uint16_t)((2048U - a->ch1.frequency) * 4U);
            if (period == 0U) period = 4U;
            uint32_t rem = base_t_cycles;
            while (rem >= a->ch1.timer) {
                rem -= a->ch1.timer;
                a->ch1.timer = period;
                a->ch1.duty_pos = (a->ch1.duty_pos + 1U) & 7U;
            }
            a->ch1.timer -= (uint16_t)rem;
        }
        /* Channel 2 timer */
        if (a->ch2.enabled) {
            uint16_t period = (uint16_t)((2048U - a->ch2.frequency) * 4U);
            if (period == 0U) period = 4U;
            uint32_t rem = base_t_cycles;
            while (rem >= a->ch2.timer) {
                rem -= a->ch2.timer;
                a->ch2.timer = period;
                a->ch2.duty_pos = (a->ch2.duty_pos + 1U) & 7U;
            }
            a->ch2.timer -= (uint16_t)rem;
        }
        /* Channel 3 timer */
        if (a->ch3.enabled) {
            uint16_t period = (uint16_t)((2048U - a->ch3.frequency) * 2U);
            if (period == 0U) period = 2U;
            uint32_t rem = base_t_cycles;
            while (rem >= a->ch3.timer) {
                rem -= a->ch3.timer;
                a->ch3.timer = period;
                a->ch3.sample_pos = (a->ch3.sample_pos + 1U) & 31U;
            }
            a->ch3.timer -= (uint16_t)rem;
        }
        /* Channel 4 LFSR timer */
        if (a->ch4.enabled) {
            uint32_t period = (uint32_t)noise_divisors[a->ch4.divisor_code] << a->ch4.clock_shift;
            if (period == 0U) period = 8U;
            uint32_t rem = base_t_cycles;
            while (rem >= a->ch4.timer) {
                rem -= a->ch4.timer;
                a->ch4.timer = (uint16_t)(period > 65535U ? 65535U : period);
                uint16_t xor_bit = (a->ch4.lfsr & 1U) ^ ((a->ch4.lfsr >> 1) & 1U);
                a->ch4.lfsr = (uint16_t)((a->ch4.lfsr >> 1) | (xor_bit << 14));
                if (a->ch4.width_mode_7) {
                    a->ch4.lfsr = (uint16_t)((a->ch4.lfsr & ~(1U << 6)) | (xor_bit << 6));
                }
            }
            a->ch4.timer -= (uint16_t)rem;
        }
    }

    /* Sample current channel DAC outputs */
    int32_t s1 = (a->ch1.enabled && a->ch1.dac_enabled)
        ? (duty_table[a->ch1.duty][a->ch1.duty_pos] ? (int32_t)a->ch1.volume : -(int32_t)a->ch1.volume) : 0;
    int32_t s2 = (a->ch2.enabled && a->ch2.dac_enabled)
        ? (duty_table[a->ch2.duty][a->ch2.duty_pos] ? (int32_t)a->ch2.volume : -(int32_t)a->ch2.volume) : 0;

    int32_t s3 = 0;
    if (a->ch3.enabled && a->ch3.dac_enabled && a->ch3.vol_code != 0U) {
        uint8_t byte = a->ch3.wave_ram[a->ch3.sample_pos >> 1];
        uint8_t nib = (a->ch3.sample_pos & 1U) ? (byte & 0x0FU) : (byte >> 4);
        uint8_t shift = (uint8_t)(a->ch3.vol_code - 1U);
        s3 = ((int32_t)(nib >> shift) * 2) - 15;
    }

    int32_t s4 = (a->ch4.enabled && a->ch4.dac_enabled)
        ? (((a->ch4.lfsr & 1U) == 0U) ? (int32_t)a->ch4.volume : -(int32_t)a->ch4.volume) : 0;

    int32_t out_l = 0, out_r = 0;
    if (a->master_enable && !a->muted) {
        if (a->nr51 & 0x10U) out_l += s1;
        if (a->nr51 & 0x20U) out_l += s2;
        if (a->nr51 & 0x40U) out_l += s3;
        if (a->nr51 & 0x80U) out_l += s4;

        if (a->nr51 & 0x01U) out_r += s1;
        if (a->nr51 & 0x02U) out_r += s2;
        if (a->nr51 & 0x04U) out_r += s3;
        if (a->nr51 & 0x08U) out_r += s4;

        int32_t vol_l = ((a->nr50 >> 4) & 0x07U) + 1;
        int32_t vol_r = (a->nr50 & 0x07U) + 1;
        out_l *= vol_l;
        out_r *= vol_r;
    }

    a->mix_accum_l += out_l * (int32_t)base_t_cycles;
    a->mix_accum_r += out_r * (int32_t)base_t_cycles;
    a->mix_count += base_t_cycles;

    a->sample_accum += (uint64_t)base_t_cycles * APU_SAMPLE_RATE;
    while (a->sample_accum >= GB_CPU_FREQ_HZ) {
        a->sample_accum -= GB_CPU_FREQ_HZ;

        float raw_l = (a->mix_count > 0U) ? ((float)a->mix_accum_l / (float)a->mix_count) : 0.0f;
        float raw_r = (a->mix_count > 0U) ? ((float)a->mix_accum_r / (float)a->mix_count) : 0.0f;
        a->mix_accum_l = 0;
        a->mix_accum_r = 0;
        a->mix_count = 0;

        /* DC-blocking high-pass filter */
        float hp_l = raw_l - a->hp_prev_in_l + 0.996f * a->hp_prev_out_l;
        float hp_r = raw_r - a->hp_prev_in_r + 0.996f * a->hp_prev_out_r;
        a->hp_prev_in_l = raw_l; a->hp_prev_out_l = hp_l;
        a->hp_prev_in_r = raw_r; a->hp_prev_out_r = hp_r;

        float scale = 54.0f * a->master_gain;
        int32_t il = (int32_t)(hp_l * scale);
        int32_t ir = (int32_t)(hp_r * scale);
        if (il > 32767) il = 32767; else if (il < -32768) il = -32768;
        if (ir > 32767) ir = 32767; else if (ir < -32768) ir = -32768;
        push_ring_sample(a, (int16_t)il, (int16_t)ir);
    }
}

uint8_t apu_read_reg(GB_Core *gb, uint16_t addr) {
    const GB_APU *a = &gb->apu;
    if (addr >= 0xFF30U && addr <= 0xFF3FU) {
        return a->ch3.wave_ram[addr - 0xFF30U];
    }
    switch (addr) {
        case 0xFF10U: return (uint8_t)(0x80U | (a->ch1.sweep_period << 4) | (a->ch1.sweep_neg ? 8U : 0U) | a->ch1.sweep_shift);
        case 0xFF11U: return (uint8_t)((a->ch1.duty << 6) | 0x3FU);
        case 0xFF12U: return (uint8_t)((a->ch1.env_init_vol << 4) | (a->ch1.env_add ? 8U : 0U) | a->ch1.env_period);
        case 0xFF14U: return (uint8_t)(a->ch1.length_enabled ? 0xFFU : 0xBFU);
        case 0xFF16U: return (uint8_t)((a->ch2.duty << 6) | 0x3FU);
        case 0xFF17U: return (uint8_t)((a->ch2.env_init_vol << 4) | (a->ch2.env_add ? 8U : 0U) | a->ch2.env_period);
        case 0xFF19U: return (uint8_t)(a->ch2.length_enabled ? 0xFFU : 0xBFU);
        case 0xFF1AU: return (uint8_t)((a->ch3.dac_enabled ? 0x80U : 0U) | 0x7FU);
        case 0xFF1CU: return (uint8_t)((a->ch3.vol_code << 5) | 0x9FU);
        case 0xFF1EU: return (uint8_t)(a->ch3.length_enabled ? 0xFFU : 0xBFU);
        case 0xFF21U: return (uint8_t)((a->ch4.env_init_vol << 4) | (a->ch4.env_add ? 8U : 0U) | a->ch4.env_period);
        case 0xFF22U: return (uint8_t)((a->ch4.clock_shift << 4) | (a->ch4.width_mode_7 ? 8U : 0U) | a->ch4.divisor_code);
        case 0xFF23U: return (uint8_t)(a->ch4.length_enabled ? 0xFFU : 0xBFU);
        case 0xFF24U: return a->nr50;
        case 0xFF25U: return a->nr51;
        case 0xFF26U:
            return (uint8_t)((a->master_enable ? 0x80U : 0U) | 0x70U |
                             (a->ch1.enabled ? 1U : 0U) |
                             (a->ch2.enabled ? 2U : 0U) |
                             (a->ch3.enabled ? 4U : 0U) |
                             (a->ch4.enabled ? 8U : 0U));
        default: return 0xFFU;
    }
}

void apu_write_reg(GB_Core *gb, uint16_t addr, uint8_t val) {
    GB_APU *a = &gb->apu;

    if (addr >= 0xFF30U && addr <= 0xFF3FU) {
        a->ch3.wave_ram[addr - 0xFF30U] = val;
        return;
    }

    if (!a->master_enable && addr != 0xFF26U) {
        return;
    }

    switch (addr) {
        case 0xFF10U:
            a->ch1.sweep_period = (val >> 4) & 0x07U;
            a->ch1.sweep_neg = (val & 0x08U) != 0U;
            a->ch1.sweep_shift = val & 0x07U;
            break;
        case 0xFF11U:
            a->ch1.duty = (val >> 6) & 0x03U;
            a->ch1.length_counter = (uint16_t)(64U - (val & 0x3FU));
            break;
        case 0xFF12U:
            a->ch1.env_init_vol = (val >> 4) & 0x0FU;
            a->ch1.env_add = (val & 0x08U) != 0U;
            a->ch1.env_period = val & 0x07U;
            a->ch1.dac_enabled = (val & 0xF8U) != 0U;
            if (!a->ch1.dac_enabled) a->ch1.enabled = false;
            break;
        case 0xFF13U:
            a->ch1.frequency = (uint16_t)((a->ch1.frequency & 0x700U) | val);
            break;
        case 0xFF14U:
            a->ch1.frequency = (uint16_t)((a->ch1.frequency & 0x0FFU) | ((uint16_t)(val & 0x07U) << 8));
            a->ch1.length_enabled = (val & 0x40U) != 0U;
            if (val & 0x80U) {
                a->ch1.enabled = a->ch1.dac_enabled;
                if (a->ch1.length_counter == 0U) a->ch1.length_counter = 64U;
                a->ch1.timer = (uint16_t)((2048U - a->ch1.frequency) * 4U);
                a->ch1.volume = a->ch1.env_init_vol;
                a->ch1.env_timer = a->ch1.env_period;
                a->ch1.sweep_shadow = a->ch1.frequency;
                a->ch1.sweep_timer = a->ch1.sweep_period ? a->ch1.sweep_period : 8U;
                a->ch1.sweep_enabled = (a->ch1.sweep_period > 0U || a->ch1.sweep_shift > 0U);
                if (a->ch1.sweep_shift > 0U) (void)calc_sweep_freq(&a->ch1);
            }
            break;

        case 0xFF16U:
            a->ch2.duty = (val >> 6) & 0x03U;
            a->ch2.length_counter = (uint16_t)(64U - (val & 0x3FU));
            break;
        case 0xFF17U:
            a->ch2.env_init_vol = (val >> 4) & 0x0FU;
            a->ch2.env_add = (val & 0x08U) != 0U;
            a->ch2.env_period = val & 0x07U;
            a->ch2.dac_enabled = (val & 0xF8U) != 0U;
            if (!a->ch2.dac_enabled) a->ch2.enabled = false;
            break;
        case 0xFF18U:
            a->ch2.frequency = (uint16_t)((a->ch2.frequency & 0x700U) | val);
            break;
        case 0xFF19U:
            a->ch2.frequency = (uint16_t)((a->ch2.frequency & 0x0FFU) | ((uint16_t)(val & 0x07U) << 8));
            a->ch2.length_enabled = (val & 0x40U) != 0U;
            if (val & 0x80U) {
                a->ch2.enabled = a->ch2.dac_enabled;
                if (a->ch2.length_counter == 0U) a->ch2.length_counter = 64U;
                a->ch2.timer = (uint16_t)((2048U - a->ch2.frequency) * 4U);
                a->ch2.volume = a->ch2.env_init_vol;
                a->ch2.env_timer = a->ch2.env_period;
            }
            break;

        case 0xFF1AU:
            a->ch3.dac_enabled = (val & 0x80U) != 0U;
            if (!a->ch3.dac_enabled) a->ch3.enabled = false;
            break;
        case 0xFF1BU:
            a->ch3.length_counter = (uint16_t)(256U - val);
            break;
        case 0xFF1CU:
            a->ch3.vol_code = (val >> 5) & 0x03U;
            break;
        case 0xFF1DU:
            a->ch3.frequency = (uint16_t)((a->ch3.frequency & 0x700U) | val);
            break;
        case 0xFF1EU:
            a->ch3.frequency = (uint16_t)((a->ch3.frequency & 0x0FFU) | ((uint16_t)(val & 0x07U) << 8));
            a->ch3.length_enabled = (val & 0x40U) != 0U;
            if (val & 0x80U) {
                a->ch3.enabled = a->ch3.dac_enabled;
                if (a->ch3.length_counter == 0U) a->ch3.length_counter = 256U;
                a->ch3.timer = (uint16_t)((2048U - a->ch3.frequency) * 2U);
                a->ch3.sample_pos = 0U;
            }
            break;

        case 0xFF20U:
            a->ch4.length_counter = (uint16_t)(64U - (val & 0x3FU));
            break;
        case 0xFF21U:
            a->ch4.env_init_vol = (val >> 4) & 0x0FU;
            a->ch4.env_add = (val & 0x08U) != 0U;
            a->ch4.env_period = val & 0x07U;
            a->ch4.dac_enabled = (val & 0xF8U) != 0U;
            if (!a->ch4.dac_enabled) a->ch4.enabled = false;
            break;
        case 0xFF22U:
            a->ch4.clock_shift = (val >> 4) & 0x0FU;
            a->ch4.width_mode_7 = (val & 0x08U) != 0U;
            a->ch4.divisor_code = val & 0x07U;
            break;
        case 0xFF23U:
            a->ch4.length_enabled = (val & 0x40U) != 0U;
            if (val & 0x80U) {
                a->ch4.enabled = a->ch4.dac_enabled;
                if (a->ch4.length_counter == 0U) a->ch4.length_counter = 64U;
                a->ch4.lfsr = 0x7FFFU;
                a->ch4.volume = a->ch4.env_init_vol;
                a->ch4.env_timer = a->ch4.env_period;
                uint32_t period = (uint32_t)noise_divisors[a->ch4.divisor_code] << a->ch4.clock_shift;
                a->ch4.timer = (uint16_t)(period > 65535U ? 65535U : period);
            }
            break;

        case 0xFF24U: a->nr50 = val; break;
        case 0xFF25U: a->nr51 = val; break;
        case 0xFF26U: {
            bool en = (val & 0x80U) != 0U;
            if (!en) {
                memset(&a->ch1, 0, sizeof(a->ch1));
                memset(&a->ch2, 0, sizeof(a->ch2));
                uint8_t wave_bak[16];
                memcpy(wave_bak, a->ch3.wave_ram, 16);
                memset(&a->ch3, 0, sizeof(a->ch3));
                memcpy(a->ch3.wave_ram, wave_bak, 16);
                memset(&a->ch4, 0, sizeof(a->ch4));
                a->ch4.lfsr = 0x7FFFU;
                a->nr50 = 0U;
                a->nr51 = 0U;
            }
            a->master_enable = en;
            break;
        }
        default: break;
    }
}
