#include "machine_internal.h"

void awb_tick_audio(awb_machine *m)
{
    bool enabled = (m->ports[0x90] & 1) != 0;
    if (enabled) {
        unsigned divisor = m->ports[0x80] | ((m->ports[0x81] & 7u) << 8);
        if (++m->wave_clocks >= 2048 - divisor) {
            m->wave_clocks = 0;
            m->wave_position = (m->wave_position + 1) & 31u;
        }
    }
    if (m->execution.clocks % (AWB_CLOCK_HZ / AWB_AUDIO_HZ) != 0) return;
    int left = 0;
    int right = 0;
    if (enabled && (m->ports[0x91] & 8)) {
        unsigned base = (m->ports[0x8f] & 255u) * 64;
        unsigned pair = m->ram[base + m->wave_position / 2];
        int level = (int)(((pair >> ((m->wave_position & 1) * 4)) & 15) * 2) - 15;
        left = level * (m->ports[0x88] >> 4) * 64;
        right = level * (m->ports[0x88] & 15) * 64;
    }
    m->frame.audio[m->audio_index * AWB_AUDIO_CHANNELS] = (int16_t)left;
    m->frame.audio[m->audio_index * AWB_AUDIO_CHANNELS + 1] = (int16_t)right;
    ++m->audio_index;
}
