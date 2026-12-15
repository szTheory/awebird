#include <awebird/machine.h>

#ifdef AWB_TRACE
#include "trace.h"
#endif

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TAIL_FRAMES = 240, MAX_FRAMES = 20000 };

static uint8_t *read_image(const char *path, size_t limit, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    uint8_t *bytes = malloc(limit + 1);
    if (bytes) {
        *size = fread(bytes, 1, limit + 1, file);
        if (ferror(file) || *size == 0 || *size > limit) {
            free(bytes);
            bytes = NULL;
        }
    }
    fclose(file);
    return bytes;
}

static bool nonuniform(const awb_frame *frame)
{
    for (size_t i = 1; i < sizeof(frame->pixels); ++i)
        if (frame->pixels[i] != frame->pixels[0]) return true;
    return false;
}

static bool audible(const awb_frame *frame)
{
    for (size_t i = 0; i < AWB_AUDIO_FRAMES * AWB_AUDIO_CHANNELS; ++i)
        if (frame->audio[i]) return true;
    return false;
}

static void report_tail(const uint32_t *tail, unsigned completed)
{
    unsigned length = completed < TAIL_FRAMES ? completed : TAIL_FRAMES;
    unsigned unique = 0, same = 0;
    for (unsigned i = 0; i < length; ++i) {
        unsigned matches = 0;
        for (unsigned j = 0; j < length; ++j)
            if (tail[j] == tail[i]) ++matches;
        if (matches > same) same = matches;
        unsigned j = 0;
        while (tail[j] != tail[i]) ++j;
        if (j == i) ++unique;
    }
    printf("tail frames=%u distinct_pc=%u dominant_frames=%u\n", length, unique, same);
}

int main(int argc, char **argv)
{
    if (argc < 3 || argc > 4) {
        fputs("usage: sampler CARTRIDGE FIRMWARE|- [FRAMES]\n", stderr);
        return 2;
    }
    unsigned long limit = 2000;
    if (argc == 4) {
        char *end;
        errno = 0;
        limit = strtoul(argv[3], &end, 10);
        if (errno || end == argv[3] || *end || !limit || limit > MAX_FRAMES) {
            fputs("frame limit must be between 1 and 20000\n", stderr);
            return 2;
        }
    }

    size_t rom_size = 0, firmware_size = 0;
    uint8_t *rom = read_image(argv[1], AWB_MAX_ROM_BYTES, &rom_size);
    bool cold_boot = strcmp(argv[2], "-") != 0;
    uint8_t *firmware = cold_boot ? read_image(argv[2], AWB_FIRMWARE_BYTES, &firmware_size) : NULL;
    awb_machine *machine = awb_create(NULL);
    if (!rom || (cold_boot && !firmware) || !machine) {
        fputs("could not read the cartridge or firmware, or allocate a machine\n", stderr);
        free(rom);
        free(firmware);
        awb_destroy(machine);
        return 1;
    }
    awb_status status = cold_boot ?
        awb_load_with_firmware(machine, rom, rom_size, firmware, firmware_size) :
        awb_load_diagnostic(machine, rom, rom_size);
    free(rom);
    free(firmware);
    if (status != AWB_OK) {
        fprintf(stderr, "load failed: %s\n", awb_status_string(status));
        awb_destroy(machine);
        return 1;
    }

    uint32_t tail[TAIL_FRAMES];
    unsigned completed = 0, video_frames = 0, audio_frames = 0;
    while (completed < limit) {
        const awb_frame *frame;
        status = awb_run_frame(machine, 0, &frame);
        awb_execution execution = awb_get_execution(machine);
        if (status != AWB_OK) {
            printf("stop frame=%u clocks=%" PRIu64 " pc=%05" PRIx32 " opcode=%02x status=%s\n",
                   completed + 1, execution.clocks, execution.instruction_address,
                   execution.opcode, awb_status_string(status));
            break;
        }
        tail[completed % TAIL_FRAMES] = execution.instruction_address;
        ++completed;
        bool video = nonuniform(frame);
        bool audio = audible(frame);
        video_frames += video;
        audio_frames += audio;
        printf("frame=%u clocks=%" PRIu64 " pc=%05" PRIx32 " video=%d audio=%d\n",
               completed, execution.clocks, execution.instruction_address, video, audio);
#ifdef AWB_TRACE
        trace_frame();
#endif
    }
    awb_boot boot = awb_get_boot(machine);
    printf("boot supplied=%d locked=%d entered=%d lockout_clock=%" PRIu64
           " entry_clock=%" PRIu64 "\n", boot.firmware_supplied, boot.firmware_locked,
           boot.cartridge_entered, boot.lockout_clock, boot.entry_clock);
    printf("completed=%u video_frames=%u audio_frames=%u\n", completed, video_frames, audio_frames);
    report_tail(tail, completed);
#ifdef AWB_TRACE
    trace_report();
#endif
    awb_destroy(machine);
    return fflush(stdout) == EOF || status != AWB_OK;
}
