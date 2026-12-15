#include <awebird/machine.h>

#include <stdio.h>
#include <stdlib.h>

/* For nibbles 0, 3, 9, 15 and volumes 15 + 14, the unsigned sum is
 * 0, 87, 261, 435. The speaker selects an eight-bit window of those codes. */
static const struct {
    uint32_t buttons;
    int16_t left[4], right[4];
} cases[] = {
    {AWB_Y1, {0, 11136, 640, 22912}, {0, 11136, 640, 22912}},
    {0, {0}, {0}},
    {AWB_Y2 | AWB_Y3, {0}, {0}},
    {AWB_Y1 | AWB_Y2, {0, 5504, 16640, 27776}, {0, 5504, 16640, 27776}},
    {AWB_Y1 | AWB_Y3, {0, 2688, 8320, 13824}, {0, 2688, 8320, 13824}},
    {AWB_Y1 | AWB_Y2 | AWB_Y3, {0, 1280, 4096, 6912}, {0, 1280, 4096, 6912}},
    {AWB_Y4, {-14400, -8640, 2880, 14400}, {-13440, -8064, 2688, 13440}},
    {AWB_Y1 | AWB_Y4, {-14400, -8640, 2880, 14400}, {-13440, -8064, 2688, 13440}},
};

enum {
    /* Reset jump, data segment setup, eight waveform stores, five immediate
       port writes, input read and mask, route write, and MOV before enable. */
    ENABLE_CLOCK = 7 + 3 + 8 * 4 + 5 * 7 + 6 + 2 + 6 + 1,
    FRAME_CLOCKS = 40704,
    SAMPLE_CLOCKS = 64,
    WAVE_CLOCKS = 128,
};

static int check_route(awb_machine *machine, const uint8_t *rom, unsigned route)
{
    awb_status loaded = awb_load_diagnostic(machine, rom, AWB_ROM_BYTES);
    if (loaded != AWB_OK) {
        fprintf(stderr, "speaker witness load failed: %s\n", awb_status_string(loaded));
        return 2;
    }
    for (unsigned number = 0; number < 3; ++number) {
        const awb_frame *frame;
        if (awb_run_frame(machine, cases[route].buttons, &frame) != AWB_OK ||
            awb_get_execution(machine).clocks != (number + 1) * FRAME_CLOCKS) {
            fputs("speaker witness did not complete at the expected frame clock\n", stderr);
            return 2;
        }
        for (unsigned i = 0; i < AWB_AUDIO_FRAMES; ++i) {
            unsigned clock = number * FRAME_CLOCKS + (i + 1) * SAMPLE_CLOCKS;
            int16_t left = 0, right = 0;
            if (clock > ENABLE_CLOCK) {
                unsigned nibble = (clock - ENABLE_CLOCK) / WAVE_CLOCKS % 4;
                left = cases[route].left[nibble];
                right = cases[route].right[nibble];
            }
            if (frame->audio[2 * i] != left || frame->audio[2 * i + 1] != right) {
                fprintf(stderr, "speaker PCM mismatch: route=0x%02x clock=%u expected=(%d,%d) actual=(%d,%d)\n",
                        (unsigned)cases[route].buttons, clock,
                        left, right, frame->audio[2 * i], frame->audio[2 * i + 1]);
                return 1;
            }
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *file = fopen(argv[1], "rb");
    if (!file) return 2;
    static uint8_t rom[AWB_ROM_BYTES];
    bool valid = fread(rom, 1, sizeof(rom), file) == sizeof(rom) &&
                 fgetc(file) == EOF && !ferror(file);
    if (fclose(file) != 0 || !valid) return 2;
    awb_machine *machine = awb_create(NULL);
    if (!machine) return 2;
    int status = 0;
    for (unsigned route = 0; route < sizeof(cases) / sizeof(*cases) && !status; ++route)
        status = check_route(machine, rom, route);
    awb_destroy(machine);
    return status;
}
