#include <awebird/libfuturo.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    VIDEO_WIDTH = 224,
    VIDEO_HEIGHT = 144,
    VIDEO_EXTENT = VIDEO_WIDTH * VIDEO_HEIGHT,
    AUDIO_SAMPLES = 636 * 2,
    CARTRIDGE_BYTES = 128 * 1024,
    FIRMWARE_BYTES = 4096,
    SRAM_BYTES = 8192,
};

static void require(int condition, const char *expression, const char *file, int line)
{
    if (!condition) {
        fprintf(stderr, "%s:%d: check failed: %s\n", file, line, expression);
        exit(EXIT_FAILURE);
    }
}

#define CHECK(expression) require((expression), #expression, __FILE__, __LINE__)

static uint8_t *read_file(const char *path, size_t expected_bytes)
{
    uint8_t *bytes = malloc(expected_bytes);
    CHECK(bytes != NULL);
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL);
    CHECK(fread(bytes, 1, expected_bytes, file) == expected_bytes);
    CHECK(fgetc(file) == EOF && !ferror(file));
    CHECK(fclose(file) == 0);
    return bytes;
}

static void write_file(const char *path, const uint8_t *bytes, size_t size)
{
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    CHECK(fwrite(bytes, 1, size, file) == size);
    CHECK(fflush(file) == 0);
    CHECK(fclose(file) == 0);
}

static void check_media(lf_instance *instance, const uint8_t expected[SRAM_BYTES],
                        uint64_t expected_generation)
{
    uint8_t media_bytes[SRAM_BYTES];
    lf_media_info media = {.struct_size = sizeof(media)};
    CHECK(lf_copy_media(instance, media_bytes, sizeof(media_bytes), &media) == LF_OK);
    CHECK(media.identity != NULL && strcmp(media.identity, AWB_LF_CARTRIDGE_SRAM) == 0);
    CHECK(media.extent_bytes == SRAM_BYTES);
    CHECK(media.guest_generation == expected_generation);
    CHECK(memcmp(media_bytes, expected, sizeof(media_bytes)) == 0);
}

static void check_rendered_progress(const uint8_t *video, const char *expected)
{
    size_t marker = 40u * VIDEO_WIDTH + 73u;
    size_t anchor = 40u * VIDEO_WIDTH + 80u;
    CHECK(video[marker] == 170);
    CHECK(video[anchor] == 170);
    fprintf(stderr, "Guest progress: %s\n", expected);
}

static void check_bad_loads(lf_instance *instance, const uint8_t *cartridge,
                            const uint8_t *firmware)
{
    awb_lf_cartridge_request_v1 request = {
        sizeof(request), cartridge, CARTRIDGE_BYTES, firmware, FIRMWARE_BYTES,
    };
    lf_load_result result = {.struct_size = sizeof(result)};

    lf_load_request legacy = {sizeof(legacy), cartridge, CARTRIDGE_BYTES, NULL};
    CHECK(lf_load(instance, &legacy, &result) == LF_UNSUPPORTED);
    CHECK(!result.loaded);

    request.firmware_data = NULL;
    request.firmware_size_bytes = 0;
    CHECK(awb_lf_load_cartridge_v1(instance, &request, &result) == LF_INVALID_ARGUMENT);
    CHECK(!result.loaded);

    request.firmware_data = firmware;
    request.firmware_size_bytes = FIRMWARE_BYTES - 1;
    CHECK(awb_lf_load_cartridge_v1(instance, &request, &result) == LF_INVALID_ARGUMENT);
    CHECK(!result.loaded);

    uint8_t blank_firmware[FIRMWARE_BYTES] = {0};
    request.firmware_data = blank_firmware;
    request.firmware_size_bytes = sizeof(blank_firmware);
    CHECK(awb_lf_load_cartridge_v1(instance, &request, &result) == LF_INVALID_ARGUMENT);
    CHECK(!result.loaded);

    uint8_t *bad_cartridge = malloc(CARTRIDGE_BYTES);
    CHECK(bad_cartridge != NULL);
    memcpy(bad_cartridge, cartridge, CARTRIDGE_BYTES);
    bad_cartridge[CARTRIDGE_BYTES - 1] ^= 1;
    request.cartridge_data = bad_cartridge;
    request.cartridge_size_bytes = CARTRIDGE_BYTES;
    request.firmware_data = firmware;
    request.firmware_size_bytes = FIRMWARE_BYTES;
    CHECK(awb_lf_load_cartridge_v1(instance, &request, &result) == LF_UNSUPPORTED);
    CHECK(!result.loaded);
    free(bad_cartridge);
}

static void check_media_rejections(lf_instance *instance,
                                  const uint8_t expected[SRAM_BYTES],
                                  uint64_t generation)
{
    uint8_t bytes[SRAM_BYTES];
    memset(bytes, 0xC3, sizeof(bytes));
    lf_media_info media = {.struct_size = sizeof(media)};
    CHECK(lf_copy_media(instance, bytes, sizeof(bytes) - 1, &media) == LF_BUFFER_TOO_SMALL);
    for (size_t i = 0; i < sizeof(bytes); ++i) CHECK(bytes[i] == 0xC3);

    CHECK(lf_import_media(instance, "wrong-sram-kind", bytes, sizeof(bytes)) == LF_UNSUPPORTED);
    CHECK(lf_import_media(instance, AWB_LF_CARTRIDGE_SRAM, bytes, sizeof(bytes) - 1) ==
          LF_INVALID_ARGUMENT);
    check_media(instance, expected, generation);
}

static void run_frames(lf_instance *instance, uint8_t *video, int16_t *audio, int write)
{
    for (unsigned frame = 0; frame < 4; ++frame) {
        lf_input input = {.struct_size = sizeof(input), .buttons =
            write && frame == 3 ? UINT32_C(1) << 10 : 0};
        CHECK(lf_set_input(instance, &input) == LF_OK);
        lf_run_request request = {
            sizeof(request), 1, video, VIDEO_EXTENT, VIDEO_WIDTH, audio, AUDIO_SAMPLES,
        };
        lf_run_result result = {.struct_size = sizeof(result)};
        CHECK(lf_advance(instance, &request, &result) == LF_OK);
        CHECK(result.actual_units == 1 && result.cumulative_units == frame + 1);
        CHECK(result.video_valid && result.video_extent_bytes == VIDEO_EXTENT);
        CHECK(result.audio_valid && result.audio_produced_samples == AUDIO_SAMPLES);
        CHECK(result.sampled_buttons == input.buttons);
    }
}

static int run_session(const char *mode, const char *cartridge_path,
                       const char *firmware_path, const char *save_path)
{
    CHECK(strcmp(mode, "write") == 0 || strcmp(mode, "read") == 0);
    int writing = strcmp(mode, "write") == 0;
    uint8_t *cartridge = read_file(cartridge_path, CARTRIDGE_BYTES);
    uint8_t *firmware = read_file(firmware_path, FIRMWARE_BYTES);

    lf_profile profile = {.struct_size = sizeof(profile)};
    CHECK(lf_get_profile(AWB_LF_CARTRIDGE_PROFILE, "awebird-original-cartridge", &profile) == LF_OK);
    CHECK(strcmp(profile.effective_configuration_id, "awebird-original-cartridge") == 0);
    CHECK(profile.video_width == VIDEO_WIDTH && profile.video_height == VIDEO_HEIGHT);
    uint32_t supported = 0;
    CHECK(lf_get_capability(AWB_LF_CARTRIDGE_PROFILE, NULL, LF_CAP_IN_MEMORY_MEDIA_COPY,
                            &supported) == LF_OK && supported);
    lf_profile wrong_profile = {.struct_size = sizeof(wrong_profile)};
    CHECK(lf_get_profile(AWB_LF_CARTRIDGE_PROFILE, "not-a-configuration", &wrong_profile) ==
          LF_UNSUPPORTED);

    lf_instance *instance = NULL;
    CHECK(lf_create(AWB_LF_CARTRIDGE_PROFILE, NULL, &instance) == LF_OK && instance != NULL);
    check_bad_loads(instance, cartridge, firmware);

    awb_lf_cartridge_request_v1 cartridge_request = {
        sizeof(cartridge_request), cartridge, CARTRIDGE_BYTES, firmware, FIRMWARE_BYTES,
    };
    lf_load_result loaded = {.struct_size = sizeof(loaded)};
    CHECK(awb_lf_load_cartridge_v1(instance, &cartridge_request, &loaded) == LF_OK);
    CHECK(loaded.loaded && loaded.content_size_bytes == CARTRIDGE_BYTES);
    CHECK(strcmp(loaded.effective_configuration_id, "awebird-original-cartridge") == 0);

    /* A successful load owns both borrowed spans beyond the call. */
    uint8_t expected[SRAM_BYTES] = {0};
    uint64_t generation = 0;
    if (!writing) {
        uint8_t *saved = read_file(save_path, SRAM_BYTES);
        expected[6] = 0x5A;
        expected[SRAM_BYTES - 1] = 0xA5;
        CHECK(memcmp(saved, expected, sizeof(expected)) == 0);
        CHECK(lf_import_media(instance, AWB_LF_CARTRIDGE_SRAM, saved,
                              SRAM_BYTES) == LF_OK);
        free(saved);
        fputs("Imported 8192 SRAM bytes\n", stderr);
    }
    check_media(instance, expected, generation);

    /* A malformed replacement cannot discard media in the loaded session. */
    uint8_t blank_firmware[FIRMWARE_BYTES] = {0};
    awb_lf_cartridge_request_v1 bad_replacement = {
        sizeof(bad_replacement), cartridge, CARTRIDGE_BYTES,
        blank_firmware, sizeof(blank_firmware),
    };
    lf_load_result rejected = {.struct_size = sizeof(rejected)};
    CHECK(awb_lf_load_cartridge_v1(instance, &bad_replacement, &rejected) == LF_INVALID_ARGUMENT);
    CHECK(!rejected.loaded);
    check_media(instance, expected, generation);

    /* The host spans were borrowed only during load. */
    memset(cartridge, 0, CARTRIDGE_BYTES);
    memset(firmware, 0, FIRMWARE_BYTES);
    free(cartridge);
    free(firmware);

    check_media_rejections(instance, expected, generation);

    uint8_t *video = malloc(VIDEO_EXTENT);
    int16_t *audio = malloc(AUDIO_SAMPLES * sizeof(*audio));
    CHECK(video != NULL && audio != NULL);
    run_frames(instance, video, audio, writing);
    check_rendered_progress(video, writing ? "saved" : "restored");
    uint8_t late_import[SRAM_BYTES] = {0};
    CHECK(lf_import_media(instance, AWB_LF_CARTRIDGE_SRAM, late_import,
                          sizeof(late_import)) == LF_INVALID_ARGUMENT);

    if (writing) {
        memset(expected, 0, sizeof(expected));
        expected[6] = 0x5A;
        expected[SRAM_BYTES - 1] = 0xA5;
        lf_media_info media = {.struct_size = sizeof(media)};
        uint8_t exported[SRAM_BYTES];
        CHECK(lf_copy_media(instance, exported, sizeof(exported), &media) == LF_OK);
        CHECK(media.identity != NULL && strcmp(media.identity, AWB_LF_CARTRIDGE_SRAM) == 0);
        CHECK(media.extent_bytes == SRAM_BYTES && media.guest_generation == 2);
        CHECK(memcmp(exported, expected, sizeof(exported)) == 0);
        write_file(save_path, exported, sizeof(exported));
        fputs("Exported exactly 8192 SRAM bytes\n", stderr);
    } else {
        check_media(instance, expected, generation);
    }

    free(audio);
    free(video);
    CHECK(lf_destroy(&instance) == LF_OK && instance == NULL);
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(argc == 5);
    return run_session(argv[1], argv[2], argv[3], argv[4]);
}
