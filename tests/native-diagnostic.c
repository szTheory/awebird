#include <libfuturo/libfuturo.h>

#include "diagnostic-oracle.h"

#include <string.h>

enum { WIDTH = 224, HEIGHT = 144, STRIDE = WIDTH + 4, SAMPLES = 636 * 2 };
enum { EXTENT = STRIDE * (HEIGHT - 1) + WIDTH, ROM_BYTES = 128 * 1024 };
static const char profile_id[] = "awebird-wonderswan-diagnostic-v1";

typedef struct { unsigned live, remaining; } tracked_allocator;

static void *allocate(void *context, size_t bytes)
{
    tracked_allocator *tracker = context;
    if (!tracker->remaining) return NULL;
    --tracker->remaining;
    void *buffer = malloc(bytes);
    if (buffer) ++tracker->live;
    return buffer;
}

static void deallocate(void *context, void *buffer)
{
    tracked_allocator *tracker = context;
    CHECK(buffer && tracker->live);
    --tracker->live;
    free(buffer);
}

static void check_profile(void)
{
    lf_profile profile = {.struct_size = sizeof(profile)};
    CHECK(lf_get_profile(profile_id, NULL, &profile) == LF_OK);
    CHECK(profile.frame_rate_numerator == 4000 && profile.frame_rate_denominator == 53);
    CHECK(profile.input_mask == 0xeff && profile.input_sampling == LF_INPUT_AT_ADVANCE_START);
    CHECK(profile.time_unit == LF_TIME_FRAME && profile.max_work_units == 1);
    CHECK(profile.max_overshoot_units == 0 && profile.atomic_quantum_units == 1);
    CHECK(profile.video_width == WIDTH && profile.video_height == HEIGHT);
    CHECK(profile.video_format == LF_VIDEO_GRAY8 && profile.video_bytes_per_pixel == 1);
    CHECK(profile.audio_channels == 2 && profile.audio_rate_numerator == 48000);
    CHECK(profile.max_audio_samples_per_call == SAMPLES);
    uint32_t supported = 0;
    CHECK(lf_get_capability(profile_id, NULL, LF_CAP_AUDIO, &supported) == LF_OK && supported);
    CHECK(lf_get_capability(profile_id, NULL, LF_CAP_IN_MEMORY_MEDIA_COPY,
                            &supported) == LF_UNSUPPORTED && !supported);
    CHECK(lf_get_capability(profile_id, NULL, LF_CAP_SNAPSHOT, &supported) == LF_UNSUPPORTED);
    printf("%s %s %u/%u Hz\n", profile.profile_id, profile.build_id,
           profile.frame_rate_numerator, profile.frame_rate_denominator);
}

static void check_rejected_frames(lf_instance *instance, const lf_run_request *request)
{
    lf_run_result result = {.struct_size = sizeof(result)};
    lf_run_request invalid = *request;
    invalid.video_capacity_bytes = EXTENT - 1;
    CHECK(lf_advance(instance, &invalid, &result) == LF_BUFFER_TOO_SMALL);
    CHECK(result.stop_reason == LF_STOP_REJECTED && result.cumulative_units == 0);
    invalid = *request;
    invalid.audio_capacity_samples = SAMPLES - 1;
    CHECK(lf_advance(instance, &invalid, &result) == LF_BUFFER_TOO_SMALL);
    invalid = *request;
    invalid.video_stride_bytes = SIZE_MAX;
    CHECK(lf_advance(instance, &invalid, &result) == LF_LIMIT_EXCEEDED);
    invalid = *request;
    invalid.work_units = 2;
    CHECK(lf_advance(instance, &invalid, &result) == LF_LIMIT_EXCEEDED);
    const lf_run_request noop = {.struct_size = sizeof(noop)};
    CHECK(lf_advance(instance, &noop, &result) == LF_OK && result.actual_units == 0);
    for (size_t i = 0; i < EXTENT; ++i) CHECK(request->video_data[i] == 0xA5);
    for (size_t i = 0; i < SAMPLES; ++i) CHECK(request->audio_data[i] == 117);
}

static void run_case(const char *path)
{
    tracked_allocator tracker = {0, 1};
    lf_create_options options = {sizeof(options), allocate, deallocate, &tracker};
    lf_instance *instance = NULL;
    CHECK(lf_create(profile_id, &options, &instance) == LF_RESOURCE_EXHAUSTED);
    CHECK(!instance && tracker.live == 0);
    tracker.remaining = 2;
    CHECK(lf_create(profile_id, &options, &instance) == LF_OK);
    CHECK(tracker.live == 2);

    uint8_t *rom = malloc(ROM_BYTES);
    CHECK(rom);
    FILE *file = fopen(path, "rb");
    CHECK(file);
    CHECK(fread(rom, 1, ROM_BYTES, file) == ROM_BYTES);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);

    lf_load_request load = {sizeof(load), rom, ROM_BYTES, NULL};
    lf_load_result loaded = {.struct_size = sizeof(loaded)};
    CHECK(lf_load(instance, &load, &loaded) == LF_OK && loaded.loaded);
    CHECK(loaded.content_size_bytes == ROM_BYTES);
    memset(rom, 0, ROM_BYTES);

    uint8_t raster[EXTENT + 1];
    int16_t pcm[SAMPLES + 1];
    memset(raster, 0xA5, sizeof(raster));
    for (unsigned i = 0; i <= SAMPLES; ++i) pcm[i] = 117;
    lf_run_request request = {sizeof(request), 1, raster, EXTENT, STRIDE, pcm, SAMPLES};
    check_rejected_frames(instance, &request);

    const uint32_t inputs[] = {0, 0x10, 0x02, 0x12, 0};
    for (unsigned frame = 0; frame < sizeof(inputs) / sizeof(inputs[0]); ++frame) {
        lf_input input = {sizeof(input), inputs[frame]};
        CHECK(lf_set_input(instance, &input) == LF_OK);
        if (frame == 1) {
            CHECK(lf_load(instance, &load, &loaded) == LF_UNSUPPORTED && !loaded.loaded);
            input.buttons = 0x100;
            CHECK(lf_set_input(instance, &input) == LF_INVALID_ARGUMENT);
        }
        lf_run_result result = {.struct_size = sizeof(result)};
        CHECK(lf_advance(instance, &request, &result) == LF_OK);
        CHECK(result.stop_reason == LF_STOP_BUDGET_REACHED && result.actual_units == 1);
        CHECK(result.cumulative_units == frame + 1 && result.sampled_buttons == inputs[frame]);
        CHECK(result.video_valid && result.video_extent_bytes == EXTENT);
        CHECK(result.audio_valid && result.audio_produced_samples == SAMPLES);
        check_picture(raster, STRIDE, frame, inputs[frame]);
        check_tone(pcm);
        for (size_t y = 0; y < HEIGHT - 1; ++y) {
            for (size_t x = WIDTH; x < STRIDE; ++x) CHECK(raster[y * STRIDE + x] == 0xA5);
        }
        CHECK(raster[EXTENT] == 0xA5 && pcm[SAMPLES] == 117);
    }
    lf_media_info media = {.struct_size = sizeof(media)};
    CHECK(lf_copy_media(instance, raster, sizeof(raster), &media) == LF_UNSUPPORTED);
    CHECK(lf_import_media(instance, "diagnostic", raster, sizeof(raster)) == LF_UNSUPPORTED);
    CHECK(lf_destroy(&instance) == LF_OK && !instance && tracker.live == 0);
    free(rom);
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    check_profile();
    run_case(argv[1]);
    puts("landscape guest raster, input, timing and PCM passed");
    run_case(argv[2]);
    puts("portrait guest raster, input, timing and PCM passed");
    return 0;
}
