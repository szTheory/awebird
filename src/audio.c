#include "machine_internal.h"

enum { SPEAKER_ENABLE = 1, HEADPHONE_ENABLE = 8 };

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
    unsigned route = m->ports[0x91];
    if (enabled && (route & (SPEAKER_ENABLE | HEADPHONE_ENABLE))) {
        unsigned base = (m->ports[0x8f] & 255u) * 64;
        unsigned pair = m->ram[base + m->wave_position / 2];
        unsigned sample = (pair >> ((m->wave_position & 1) * 4)) & 15u;
        unsigned left_volume = m->ports[0x88] >> 4;
        unsigned right_volume = m->ports[0x88] & 15u;
        if (route & HEADPHONE_ENABLE) {
            int level = (int)(sample * 2) - 15;
            left = level * (int)left_volume * 64;
            right = level * (int)right_volume * 64;
        }
#ifndef AWB_TEST_MUTE_SPEAKER
        else {
            /* The speaker DAC sees eight bits of the shifted unsigned mono sum. */
            unsigned mono = sample * (left_volume + right_volume);
            unsigned dac = (mono >> ((route >> 1) & 3u)) & 255u;
            left = right = (int)(dac * 128);
        }
#endif
    }
    m->frame.audio[m->audio_index * AWB_AUDIO_CHANNELS] = (int16_t)left;
    m->frame.audio[m->audio_index * AWB_AUDIO_CHANNELS + 1] = (int16_t)right;
    ++m->audio_index;
}
