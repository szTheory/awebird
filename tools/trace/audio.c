#include "trace.h"
#include "machine_internal.h"
#include "sha256.h"

#include <inttypes.h>

static FILE *audio_output;

void trace_audio_to(FILE *output)
{
    audio_output = output;
}

void trace_audio_access(const awb_machine *machine, uint32_t pc, bool write,
                        uint8_t port, uint8_t value)
{
    if (!audio_output) return;
    bool classic = port >= 0x80 && port <= 0x9b;
    bool color = machine->sphinx &&
                 ((port >= 0x4a && port <= 0x52) || (port >= 0x64 && port <= 0x6b));
    if (classic || color)
        fprintf(audio_output, "trace audio %s clock=%" PRIu64 " pc=%05" PRIx32
                " port=%02x bus=%02x stored=%02x\n", write ? "out" : "in",
                machine->execution.clocks, pc, port, value, machine->ports[port]);
}

static void print_digest(const uint8_t *bytes, size_t length)
{
    uint8_t digest[SHA256_BYTES];
    awb_sha256(bytes, length, digest);
    for (size_t i = 0; i < sizeof(digest); ++i) fprintf(audio_output, "%02x", digest[i]);
}

void trace_audio_frame(const awb_machine *machine, const awb_frame *frame, unsigned number)
{
    if (!audio_output) return;
    const uint8_t *ports = machine->ports;
    fprintf(audio_output, "trace audio state frame=%u clock=%" PRIu64
            " buttons=%03" PRIx32 " mode=%02x route=%02x wave_base=%04x"
            " ch1_ticks=%u ch1_position=%u ch1_counter=%u ch1_enabled=%d"
            " ch1_headphone_route=%d ports80_95=", number, machine->execution.clocks,
            machine->buttons, ports[0x90], ports[0x91], (unsigned)ports[0x8f] * 64,
            2048u - (ports[0x80] | ((ports[0x81] & 7u) << 8)),
            machine->waves[0].position, machine->waves[0].clocks, (ports[0x90] & 1) != 0,
            (ports[0x90] & 1) != 0 && (ports[0x91] & 8) != 0);
    for (unsigned port = 0x80; port <= 0x95; ++port) fprintf(audio_output, "%02x", ports[port]);
    fputs(" wave_sha256=", audio_output);
    print_digest(machine->ram + (unsigned)ports[0x8f] * 64, 64);
    fputc('\n', audio_output);

    uint8_t pcm[sizeof(frame->audio)];
    unsigned nonzero = 0;
    int first = -1, last = -1;
    int min_left = frame->audio[0], max_left = frame->audio[0];
    int min_right = frame->audio[1], max_right = frame->audio[1];
    for (unsigned i = 0; i < AWB_AUDIO_FRAMES; ++i) {
        int16_t left = frame->audio[2 * i], right = frame->audio[2 * i + 1];
        if (left || right) {
            if (!nonzero++) first = (int)i;
            last = (int)i;
        }
        if (left < min_left) min_left = left;
        if (left > max_left) max_left = left;
        if (right < min_right) min_right = right;
        if (right > max_right) max_right = right;
        pcm[4 * i] = (uint8_t)left;
        pcm[4 * i + 1] = (uint8_t)((uint16_t)left >> 8);
        pcm[4 * i + 2] = (uint8_t)right;
        pcm[4 * i + 3] = (uint8_t)((uint16_t)right >> 8);
    }
    fprintf(audio_output, "trace audio pcm frame=%u samples=%u nonzero=%u first=%d last=%d"
            " left=%d:%d right=%d:%d sha256=", number, machine->audio_index, nonzero,
            first, last, min_left, max_left, min_right, max_right);
    print_digest(pcm, sizeof(pcm));
    fputc('\n', audio_output);
}
