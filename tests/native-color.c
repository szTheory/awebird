#include <awebird/libfuturo.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    WIDTH = 224, HEIGHT = 144, ROW_BYTES = WIDTH * 3,
    STRIDE = ROW_BYTES + 13, EXTENT = (HEIGHT - 1) * STRIDE + ROW_BYTES,
    AUDIO_SAMPLES = 636 * 2, CART_BYTES = 128 * 1024,
    SPHINX_BYTES = 8 * 1024, ASWAN_BYTES = 4 * 1024,
    SRAM_BYTES = 8 * 1024, SRAM_FRAMES = 6,
    GUARD = 0xa7,
};

static void require(int condition, const char *expression, int line)
{
    if (!condition) {
        fprintf(stderr, "native-color.c:%d: check failed: %s\n", line, expression);
        exit(EXIT_FAILURE);
    }
}

#define CHECK(expression) require((expression), #expression, __LINE__)

static uint8_t *read_file(const char *path, size_t size)
{
    uint8_t *bytes = malloc(size);
    CHECK(bytes != NULL);
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL);
    CHECK(fread(bytes, 1, size, file) == size);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
    return bytes;
}

static void write_file(const char *path, const uint8_t *bytes, size_t size)
{
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    CHECK(fwrite(bytes, 1, size, file) == size);
    CHECK(fclose(file) == 0);
}

static void expect_load(lf_instance *instance, const awb_lf_cartridge_request_v1 *request,
                        lf_status expected, const char *configuration)
{
    lf_load_result result = {.struct_size = sizeof(result)};
    CHECK(awb_lf_load_cartridge_v1(instance, request, &result) == expected);
    if (expected == LF_OK) {
        CHECK(result.loaded && result.content_size_bytes == request->cartridge_size_bytes);
        CHECK(result.effective_configuration_id &&
              strcmp(result.effective_configuration_id, configuration) == 0);
    } else {
        CHECK(!result.loaded && !result.content_size_bytes && !result.effective_configuration_id);
    }
}

static void load_color(lf_instance *instance, const char *cart, size_t size, const char *sphinx,
                       const char *configuration)
{
    uint8_t *rom = read_file(cart, size);
    uint8_t *firmware = read_file(sphinx, SPHINX_BYTES);
    const awb_lf_cartridge_request_v1 request = {
        sizeof(request), rom, size, firmware, SPHINX_BYTES,
    };
    expect_load(instance, &request, LF_OK, configuration);
    free(firmware);
    free(rom);
}

static void check_admission(lf_instance *instance, const char *cart, const char *sphinx,
                            const char *aswan, const char *sram_cart)
{
    uint8_t *rom = read_file(cart, CART_BYTES);
    uint8_t *sram_rom = read_file(sram_cart, CART_BYTES);
    uint8_t *color_firmware = read_file(sphinx, SPHINX_BYTES);
    uint8_t *mono_firmware = read_file(aswan, ASWAN_BYTES);
    lf_instance *mono = NULL;
    CHECK(lf_create(AWB_LF_CARTRIDGE_PROFILE, NULL, &mono) == LF_OK);
    awb_lf_cartridge_request_v1 request = {
        sizeof(request), rom, CART_BYTES, mono_firmware, ASWAN_BYTES,
    };
    expect_load(mono, &request, LF_UNSUPPORTED, NULL);
    CHECK(lf_destroy(&mono) == LF_OK);
    expect_load(instance, &request, LF_INVALID_ARGUMENT, NULL);
    request.firmware_data = NULL;
    request.firmware_size_bytes = 0;
    expect_load(instance, &request, LF_INVALID_ARGUMENT, NULL);
    request.firmware_data = color_firmware;
    request.firmware_size_bytes = SPHINX_BYTES;

    // These rejections run on a live diagnostic session.
    rom[CART_BYTES - 1] ^= 1;
    expect_load(instance, &request, LF_UNSUPPORTED, NULL);
    request.cartridge_data = sram_rom;
    expect_load(instance, &request, LF_UNSUPPORTED, NULL);

    uint8_t media[1] = {GUARD};
    lf_media_info info = {.struct_size = sizeof(info)};
    CHECK(lf_copy_media(instance, media, sizeof(media), &info) == LF_UNSUPPORTED);
    CHECK(media[0] == GUARD);
    CHECK(lf_import_media(instance, AWB_LF_CARTRIDGE_SRAM, media, sizeof(media)) == LF_UNSUPPORTED);
    free(mono_firmware);
    free(color_firmware);
    free(sram_rom);
    free(rom);
}

static void check_profile(void)
{
    lf_profile profile = {.struct_size = sizeof(profile)};
    CHECK(lf_get_profile(AWB_LF_COLOR_PROFILE, "awebird-original-cartridge", &profile) ==
          LF_UNSUPPORTED);
    CHECK(lf_get_profile(AWB_LF_COLOR_PROFILE, NULL, &profile) == LF_OK);
    CHECK(profile.video_format == LF_VIDEO_RGB24 && profile.video_bytes_per_pixel == 3);
    CHECK(profile.video_width == WIDTH && profile.video_height == HEIGHT);
    CHECK(profile.min_video_stride_bytes == ROW_BYTES);
    CHECK(profile.max_work_units == 1 && profile.time_unit == LF_TIME_FRAME);
    CHECK(profile.frame_rate_numerator == 4000 && profile.frame_rate_denominator == 53);
    CHECK(profile.max_audio_samples_per_call == AUDIO_SAMPLES);
    uint32_t supported = 0;
    CHECK(lf_get_capability(AWB_LF_COLOR_PROFILE, profile.effective_configuration_id,
                            LF_CAP_SOFTWARE_VIDEO, &supported) == LF_OK && supported);
    CHECK(lf_get_capability(AWB_LF_COLOR_PROFILE, NULL, LF_CAP_IN_MEMORY_MEDIA_COPY,
                            &supported) == LF_UNSUPPORTED && !supported);
    fprintf(stderr, "Installed SPHINX profile build %s\n", profile.build_id);
}

static void check_rejected_advance(lf_instance *instance, const lf_run_request *request,
                                   lf_status expected)
{
    lf_run_result result = {.struct_size = sizeof(result)};
    CHECK(lf_advance(instance, request, &result) == expected);
    CHECK(result.stop_reason == LF_STOP_REJECTED && result.cumulative_units == 4);
    CHECK(!result.actual_units && !result.video_valid && !result.audio_valid);
    for (size_t i = 0; i < EXTENT; ++i) CHECK(request->video_data[i] == GUARD);
    for (size_t i = 0; i < AUDIO_SAMPLES; ++i) CHECK(request->audio_data[i] == -1234);
}

static void step(lf_instance *instance, const lf_run_request *request, uint64_t frame, uint32_t buttons)
{
    const lf_input input = {.struct_size = sizeof(input), .buttons = buttons};
    lf_run_result result = {.struct_size = sizeof(result)};
    CHECK(lf_set_input(instance, &input) == LF_OK);
    CHECK(lf_advance(instance, request, &result) == LF_OK);
    if (result.stop_reason != LF_STOP_BUDGET_REACHED)
        fprintf(stderr, "Frame %llu stopped with reason %d\n",
                (unsigned long long)frame, (int)result.stop_reason);
    CHECK(result.stop_reason == LF_STOP_BUDGET_REACHED);
    CHECK(result.actual_units == 1 && result.cumulative_units == frame);
    CHECK(result.sampled_buttons == buttons && result.time_unit == LF_TIME_FRAME);
    CHECK(result.video_valid && result.video_format == LF_VIDEO_RGB24);
    CHECK(result.video_width == WIDTH && result.video_height == HEIGHT);
    CHECK(result.video_stride_bytes == STRIDE && result.video_extent_bytes == EXTENT);
    CHECK(result.audio_valid && result.audio_produced_samples == AUDIO_SAMPLES);
}

static void check_scene(const uint8_t *video)
{
    static const uint8_t background[] = {0x11, 0x22, 0x33};
    static const uint8_t colors[][3] = {
        {0x22, 0x44, 0x66}, {0xff, 0, 0}, {0, 0xff, 0}, {0, 0, 0xff},
    };
    static const unsigned tile[] = {0, 1, 3, 2};
    for (size_t y = 0; y < HEIGHT; ++y) {
        const uint8_t *row = video + y * STRIDE;
        for (size_t x = 0; x < WIDTH; ++x) {
            const uint8_t *expected = x < 8 && y < 8
                ? colors[tile[x % 4] ^ (y % 2 ? 3 : 0)] : background;
            CHECK(memcmp(row + x * 3, expected, 3) == 0);
        }
        if (y + 1 < HEIGHT) {
            for (size_t x = ROW_BYTES; x < STRIDE; ++x) CHECK(row[x] == GUARD);
        }
    }
    CHECK(video[-1] == GUARD && video[EXTENT] == GUARD);
}

static void diagnostic(lf_instance *instance, lf_run_request request, char **paths)
{
    load_color(instance, paths[0], CART_BYTES, paths[1], "awebird-color-cartridge");
    for (uint64_t frame = 1; frame <= 4; ++frame) step(instance, &request, frame, 0);
    check_scene(request.video_data);
    check_admission(instance, paths[0], paths[1], paths[2], paths[3]);

    memset(request.video_data, GUARD, EXTENT);
    for (size_t i = 0; i < AUDIO_SAMPLES; ++i) request.audio_data[i] = -1234;
    lf_run_request bad = request;
    bad.video_capacity_bytes = EXTENT - 1;
    check_rejected_advance(instance, &bad, LF_BUFFER_TOO_SMALL);
    bad = request;
    bad.video_stride_bytes = ROW_BYTES - 1;
    check_rejected_advance(instance, &bad, LF_INVALID_ARGUMENT);
    bad.video_stride_bytes = SIZE_MAX;
    check_rejected_advance(instance, &bad, LF_LIMIT_EXCEEDED);
    step(instance, &request, 5, 0);
    check_scene(request.video_data);
}

static void replay(lf_instance *instance, const lf_run_request *request,
                   const char *cart, const char *sphinx)
{
    load_color(instance, cart, 512 * 1024, sphinx, "awebird-color-cartridge");
    // The harness supplies one guest button mask and capture flag per frame.
    unsigned buttons, capture;
    int fields;
    uint64_t frame = 0;
    while ((fields = scanf("%u %u", &buttons, &capture)) == 2) {
        step(instance, request, ++frame, buttons);
        if (capture) {
            for (size_t y = 0; y < HEIGHT; ++y) {
                CHECK(fwrite(request->video_data + y * STRIDE, 1, ROW_BYTES, stdout) == ROW_BYTES);
            }
        }
    }
    CHECK(fields == EOF && !ferror(stdin) && frame > 0);
    CHECK(fflush(stdout) == 0);
}

static const uint8_t empty_marker[] = {0xff, 0, 0};
static const uint8_t restored_marker[] = {0, 0xff, 0};

/* The marker covers the whole frame; padding and both ends stay untouched. */
static void check_marker(const uint8_t *video, const uint8_t expected[3])
{
    for (size_t y = 0; y < HEIGHT; ++y) {
        const uint8_t *row = video + y * STRIDE;
        for (size_t x = 0; x < WIDTH; ++x) CHECK(memcmp(row + x * 3, expected, 3) == 0);
        if (y + 1 < HEIGHT) {
            for (size_t x = ROW_BYTES; x < STRIDE; ++x) CHECK(row[x] == GUARD);
        }
    }
    CHECK(video[-1] == GUARD && video[EXTENT] == GUARD);
}

static lf_media_info check_sram(lf_instance *instance, const uint8_t expected[SRAM_BYTES],
                                uint64_t generation)
{
    uint8_t bytes[SRAM_BYTES];
    lf_media_info media = {.struct_size = sizeof(media)};
    CHECK(lf_copy_media(instance, bytes, sizeof(bytes), &media) == LF_OK);
    CHECK(media.identity && strcmp(media.identity, AWB_LF_CARTRIDGE_SRAM) == 0);
    CHECK(media.extent_bytes == SRAM_BYTES && media.guest_generation == generation);
    CHECK(memcmp(bytes, expected, SRAM_BYTES) == 0);
    return media;
}

static void fill_progress(uint8_t sram[SRAM_BYTES])
{
    memset(sram, 0, SRAM_BYTES);
    sram[6] = 0x5A;
    sram[SRAM_BYTES - 1] = 0xA5;
}

enum sram_mode { SRAM_WRITE, SRAM_READ, SRAM_EMPTY };

/* One fresh process per session. Frames 1-3 show firmware output, so the
 * marker is compared from frame 4. The writer holds A on frame 5 only. */
static void sram_session(lf_instance *instance, const lf_run_request *request,
                         enum sram_mode mode, char **paths)
{
    lf_profile profile = {.struct_size = sizeof(profile)};
    CHECK(lf_get_profile(AWB_LF_COLOR_SRAM_PROFILE, NULL, &profile) == LF_OK);
    uint32_t supported = 0;
    CHECK(lf_get_capability(AWB_LF_COLOR_SRAM_PROFILE, "awebird-color-sram-cartridge",
                            LF_CAP_IN_MEMORY_MEDIA_COPY, &supported) == LF_OK && supported);
    load_color(instance, paths[0], CART_BYTES, paths[1], "awebird-color-sram-cartridge");

    uint8_t expected[SRAM_BYTES] = {0};
    if (mode == SRAM_READ) {
        uint8_t *saved = read_file(paths[2], SRAM_BYTES);
        fill_progress(expected);
        CHECK(lf_import_media(instance, AWB_LF_CARTRIDGE_SRAM, saved, SRAM_BYTES) == LF_OK);
        free(saved);
    }
    check_sram(instance, expected, 0);

    for (uint64_t frame = 1; frame <= SRAM_FRAMES; ++frame) {
        step(instance, request, frame,
             mode == SRAM_WRITE && frame == 5 ? UINT32_C(1) << 10 : 0);
        if (mode == SRAM_WRITE && frame == 4) check_marker(request->video_data, empty_marker);
    }
    check_marker(request->video_data, mode == SRAM_EMPTY ? empty_marker : restored_marker);

    if (mode == SRAM_WRITE) fill_progress(expected);
    const lf_media_info media = check_sram(instance, expected, mode == SRAM_WRITE ? 2 : 0);
    if (mode == SRAM_WRITE) {
        uint8_t exported[SRAM_BYTES];
        lf_media_info info = {.struct_size = sizeof(info)};
        CHECK(lf_copy_media(instance, exported, sizeof(exported), &info) == LF_OK);
        write_file(paths[2], exported, sizeof(exported));
    }
    printf("profile_id=%s\nconfiguration_id=%s\nmedia_kind=%s\nextent=%zu\nguest_generation=%llu\n",
           profile.profile_id, profile.effective_configuration_id, media.identity,
           media.extent_bytes, (unsigned long long)media.guest_generation);
    CHECK(fflush(stdout) == 0);
}

int main(int argc, char **argv)
{
    check_profile();
    lf_instance *instance = NULL;
    const char *profile = argc > 1 && strncmp(argv[1], "sram-", 5) == 0
        ? AWB_LF_COLOR_SRAM_PROFILE : AWB_LF_COLOR_PROFILE;
    CHECK(lf_create(profile, NULL, &instance) == LF_OK);

    uint8_t video[EXTENT + 2];
    int16_t audio[AUDIO_SAMPLES];
    memset(video, GUARD, sizeof(video));
    const lf_run_request request = {
        sizeof(request), 1, video + 1, EXTENT, STRIDE, audio, AUDIO_SAMPLES,
    };
    if (argc == 6 && strcmp(argv[1], "diagnostic") == 0) {
        diagnostic(instance, request, argv + 2);
    } else if (argc == 4 && strcmp(argv[1], "replay") == 0) {
        replay(instance, &request, argv[2], argv[3]);
    } else if (argc == 5 && strcmp(argv[1], "sram-write") == 0) {
        sram_session(instance, &request, SRAM_WRITE, argv + 2);
    } else if (argc == 5 && strcmp(argv[1], "sram-read") == 0) {
        sram_session(instance, &request, SRAM_READ, argv + 2);
    } else if (argc == 4 && strcmp(argv[1], "sram-empty") == 0) {
        sram_session(instance, &request, SRAM_EMPTY, argv + 2);
    } else {
        fprintf(stderr,
                "Usage: %s diagnostic CART SPHINX ASWAN SRAM_CART | replay ROM SPHINX |\n"
                "       sram-write CART SPHINX SAVE_OUT | sram-read CART SPHINX SAVE_IN |\n"
                "       sram-empty CART SPHINX\n", argv[0]);
        return EXIT_FAILURE;
    }
    CHECK(lf_destroy(&instance) == LF_OK);
    return EXIT_SUCCESS;
}
