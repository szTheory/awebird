#include "machine_internal.h"

enum { SPEAKER_ENABLE = 1, HEADPHONE_ENABLE = 8, VOICE_MODE = 0x20, NOISE_MODE = 0x80 };

static void advance_wave(awb_machine *m, unsigned channel)
{
    unsigned pitch = 0x80 + channel * 2;
    unsigned divisor = m->ports[pitch] | ((m->ports[pitch + 1] & 7u) << 8);
    awb_wave *wave = &m->waves[channel];
    if (++wave->clocks < 2048 - divisor) return;
    wave->clocks = 0;
    wave->position = (wave->position + 1) & 31u;

    if (channel == 3 && (m->ports[0x8e] & 0x10)) {
        static const unsigned taps[] = {14, 10, 13, 4, 8, 6, 9, 11};
        unsigned tap = taps[m->ports[0x8e] & 7u];
        unsigned lfsr = m->noise_lfsr;
        unsigned bit = 1u ^ ((lfsr >> 7 ^ lfsr >> tap) & 1u);
        m->noise_lfsr = (uint16_t)(((lfsr << 1) | bit) & 0x7fffu);
    }
}

static unsigned wave_sample(const awb_machine *m, unsigned channel, unsigned mode)
{
    if (channel == 3 && (mode & NOISE_MODE))
        return (m->noise_lfsr & 1u) * 15;
    unsigned position = m->waves[channel].position;
    unsigned address = m->ports[0x8f] * 64u + channel * 16u + position / 2;
    return (m->ram[address] >> ((position & 1u) * 4)) & 15u;
}

static int voice_level(unsigned sample, unsigned gain, bool stereo)
{
    if (!gain) return 0;
    unsigned shift = (gain & 1u) ? 0 : 1;
    return (int)(sample >> shift) - (stereo ? (128 >> shift) : 0);
}

static int16_t pcm_sample(int value)
{
    if (value > INT16_MAX) return INT16_MAX;
    if (value < INT16_MIN) return INT16_MIN;
    return (int16_t)value;
}

void awb_tick_audio(awb_machine *m)
{
    unsigned mode = m->ports[0x90];
    for (unsigned channel = 0; channel < 4; ++channel) {
        if (mode & (1u << channel)) advance_wave(m, channel);
    }
    if (m->execution.clocks % (AWB_CLOCK_HZ / AWB_AUDIO_HZ) != 0) return;

    unsigned route = m->ports[0x91];
    bool stereo = (route & HEADPHONE_ENABLE) != 0;
    int left = 0;
    int right = 0;
    if (stereo || (route & SPEAKER_ENABLE)) {
        for (unsigned channel = 0; channel < 4; ++channel) {
            if (!(mode & (1u << channel))) continue;
            if (channel == 1 && (mode & VOICE_MODE)) continue;
            unsigned volume = m->ports[0x88 + channel];
            int sample = (int)wave_sample(m, channel, mode);
            int level = stereo ? sample * 2 - 15 : sample;
            left += level * (int)(volume >> 4);
            right += level * (int)(volume & 15u);
        }
        if (mode & VOICE_MODE) {
            unsigned sample = m->ports[0x89];
            unsigned gain = m->ports[0x94];
            /* Stereo wavetable levels already include a factor of two. */
            int scale = stereo ? 2 : 1;
            left += scale * voice_level(sample, (gain >> 2) & 3u, stereo);
            right += scale * voice_level(sample, gain & 3u, stereo);
        }
    }

    if (stereo) {
        /* Four full-scale channels reach 900; 32 keeps that inside 16 bits. */
        left *= 32;
        right *= 32;
    } else {
#ifdef AWB_TEST_MUTE_SPEAKER
        left = right = 0;
#else
        /* The speaker DAC takes eight bits after shifting the unsigned sum. */
        unsigned mono = (unsigned)(left + right);
        unsigned dac = (mono >> ((route >> 1) & 3u)) & 255u;
        left = right = (int)(dac * 128);
#endif
    }
    m->frame.audio[m->audio_index * AWB_AUDIO_CHANNELS] = pcm_sample(left);
    m->frame.audio[m->audio_index * AWB_AUDIO_CHANNELS + 1] = pcm_sample(right);
    ++m->audio_index;
}
