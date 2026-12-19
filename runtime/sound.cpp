/* sound.cpp - Rolling Thunder audio.
 *   YM2151: ymfm (BSD-3, Aaron Giles), 3.579545 MHz, right channel only at 0.60 (as MAME routes it)
 *   CUS30:  8-voice wavetable, behaviour from MAME namco.cpp (namco_cus30_device), mixed at 0.50
 *   63701X: sample player, behaviour from MAME n63701x.cpp, mixed at 1.00
 * Register writes are queued with their CPU cycle in the frame and applied at the matching sample.
 */
#include <cstring>
#include <cstdint>
#include <cmath>
#include "sound.h"
#include "ymfm_opm.h"

namespace {

/* ---------------- event queue ---------------- */
enum { EV_YM, EV_CUS30, EV_VOICE };
struct Event { int cycle; uint8_t kind, a, d; };
Event events[8192];
int nevents;

/* ---------------- YM2151 ---------------- */
class YmIntf : public ymfm::ymfm_interface {};
YmIntf ym_intf;
ymfm::ym2151 ym(ym_intf);
const double YM_CLOCK = 3579545.0;
double ym_rate;              /* native output rate (clock / 64) */
double ym_phase;             /* fractional position in native samples */
int32_t ym_prev, ym_cur;     /* last two native samples (right channel) for interpolation */

/* ---------------- CUS30 ---------------- */
const uint8_t *cus30_ram;    /* 0x000-0x0FF wave RAM (packed nibbles), read live */
uint8_t cus30_regs[0x40];
struct Voice {
    uint32_t frequency, counter;
    int volume_l, waveform_select, noise_sw, noise_state;
    uint32_t noise_seed, noise_counter; int noise_hold;
} voices[8];
const int CUS30_FRACBITS = 18;       /* 24 kHz clock doubled 3x to 192 kHz internal: 15 + 3 */
const int CUS30_MIX_RES = 128 * 8;

void cus30_apply(int offset, uint8_t data) {
    cus30_regs[offset] = data;
    int ch = offset >> 3;
    Voice &v = voices[ch];
    switch (offset & 7) {
    case 0: v.volume_l = data & 0x0F; break;
    case 1: v.waveform_select = (data >> 4) & 15; /* fall through */
    case 2: case 3:
        v.frequency = (uint32_t)(cus30_regs[ch * 8 + 1] & 15) << 16;
        v.frequency += (uint32_t)cus30_regs[ch * 8 + 2] << 8;
        v.frequency += cus30_regs[ch * 8 + 3];
        break;
    case 4: voices[(ch + 1) & 7].noise_sw = (data >> 7) & 1; break;
    }
}
inline int cus30_wave(int pos) {   /* packed: high nibble first */
    return ((cus30_ram[(pos >> 1) & 0xFF] >> ((~pos & 1) << 2)) & 0x0F) - 8;
}
/* one 192 kHz internal tick, returns the mono output (left channel, as MAME's non-stereo CUS30) */
inline int cus30_tick() {
    int sum = 0;
    for (Voice &v : voices) {
        int lv = v.volume_l;
        if (v.noise_sw) {
            if (!lv) continue;
            int amp = 0x07 * (lv >> 1);
            sum += v.noise_state ? amp : -amp;
            if (v.noise_hold) { v.noise_hold--; continue; }
            v.noise_hold = 1 << (CUS30_FRACBITS - 16);
            v.noise_counter += (v.frequency & 0xFF) << 4;
            int cnt = v.noise_counter >> 12; v.noise_counter &= (1 << 12) - 1;
            for (; cnt > 0; cnt--) {
                if ((v.noise_seed + 1) & 2) v.noise_state ^= 1;
                if (v.noise_seed & 1) v.noise_seed ^= 0x28000;
                v.noise_seed >>= 1;
            }
        } else if (lv) {
            int pos = (v.waveform_select << 5) + ((v.counter >> CUS30_FRACBITS) & 0x1F);
            sum += cus30_wave(pos) * lv;
            v.counter += v.frequency;
        }
    }
    return sum;
}

/* ---------------- 63701X ---------------- */
const uint8_t *voice_rom;
struct VoiceCh { int select, playing, base, position, volume, silence; } vch[2];
const int vol_table[4] = {26, 84, 200, 258};
double vphase;               /* 6000 Hz sample clock */
float vcur[2];

void voice_apply(int offset, uint8_t data) {
    int ch = offset / 2;
    if (offset & 1) { vch[ch].select = data; return; }
    if (vch[ch].select & 0x1F) {
        VoiceCh &v = vch[ch];
        v.playing = 1;
        v.base = 0x10000 * ((v.select & 0xE0) >> 5);
        int o = v.base + 2 * ((v.select & 0x1F) - 1);
        v.position = (voice_rom[o] << 8) + voice_rom[o + 1];
        v.volume = data >> 6;
        v.silence = 0;
    }
}
float voice_step(VoiceCh &v) {   /* one 6 kHz sample */
    if (!v.playing) return 0;
    if (v.silence) { v.silence--; return 0; }
    int data = voice_rom[v.base + (v.position++ & 0xFFFF)];
    if (data == 0xFF) { v.playing = 0; return 0; }
    if (data == 0x00) { v.silence = voice_rom[v.base + (v.position++ & 0xFFFF)]; return 0; }
    return vol_table[v.volume] * (data - 0x80) / 32768.0f;
}

void apply(const Event &e) {
    switch (e.kind) {
    case EV_YM: if (e.a == 0) ym.write_address(e.d); else ym.write_data(e.d); break;
    case EV_CUS30: cus30_apply(e.a, e.d); break;
    case EV_VOICE: voice_apply(e.a, e.d); break;
    }
}
void push(int cycle, int kind, int a, uint8_t d) {
    if (nevents < (int)(sizeof events / sizeof events[0])) events[nevents++] = {cycle, (uint8_t)kind, (uint8_t)a, d};
}

} // namespace

extern "C" void sound_init(const uint8_t *vrom, const uint8_t *cram) {
    voice_rom = vrom; cus30_ram = cram;
    ym_rate = ym.sample_rate((uint32_t)YM_CLOCK);
    sound_reset();
}
extern "C" void sound_reset(void) {
    ym.reset(); ym_phase = 0; ym_prev = ym_cur = 0;
    std::memset(cus30_regs, 0, sizeof cus30_regs);
    for (Voice &v : voices) { v = Voice(); v.noise_seed = 1; }
    std::memset(vch, 0, sizeof vch); vphase = 0; vcur[0] = vcur[1] = 0;
    nevents = 0;
}
extern "C" void sound_ym_write(int cycle, int port, uint8_t data) { push(cycle, EV_YM, port, data); }
extern "C" void sound_cus30_write(int cycle, int reg, uint8_t data) { if (reg < 0x40) push(cycle, EV_CUS30, reg, data); }
extern "C" void sound_voice_write(int cycle, int offset, uint8_t data) { push(cycle, EV_VOICE, offset, data); }

extern "C" void sound_render_frame(float *out, int n, int cycles_per_frame) {
    const double out_rate = 48000.0;
    const double ym_step = ym_rate / out_rate;         /* native YM samples per output sample */
    const double v_step = 6000.0 / out_rate;
    int ev = 0;
    for (int i = 0; i < n; i++) {
        /* apply all events due at or before this sample */
        int due = (int)((int64_t)(i + 1) * cycles_per_frame / n);
        while (ev < nevents && events[ev].cycle < due) apply(events[ev++]);

        /* YM2151: advance native samples, linear interpolation, right channel only */
        ym_phase += ym_step;
        while (ym_phase >= 1.0) {
            ymfm::ym2151::output_data o;
            ym.generate(&o, 1);
            ym_prev = ym_cur; ym_cur = o.data[1];
            ym_phase -= 1.0;
        }
        float ymv = (float)(ym_prev + (ym_cur - ym_prev) * ym_phase) / 32768.0f;

        /* CUS30: 4 internal ticks (192 kHz) per 48 kHz sample, averaged */
        int acc = 0;
        for (int k = 0; k < 4; k++) acc += cus30_tick();
        float cus = acc / 4.0f / CUS30_MIX_RES;

        /* 63701X at 6 kHz, sample-and-hold */
        vphase += v_step;
        while (vphase >= 1.0) { vcur[0] = voice_step(vch[0]); vcur[1] = voice_step(vch[1]); vphase -= 1.0; }
        float vox = vcur[0] + vcur[1];

        float s = 0.60f * ymv + 0.50f * cus + 1.00f * vox;
        out[i] = s < -1.0f ? -1.0f : (s > 1.0f ? 1.0f : s);
    }
    while (ev < nevents) apply(events[ev++]);
    nevents = 0;
}
