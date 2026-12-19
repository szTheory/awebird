#include <libretro.h>

#include <awebird/machine.h>

#include "backing.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_t audio;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static retro_input_state_t input_state;
static retro_log_printf_t logger;

static struct {
    awb_machine *machine;
    uint8_t *rom;
    size_t rom_size;
    uint8_t firmware[AWB_COLOR_FIRMWARE_BYTES];
    awb_backing backing;
    bool cold_boot, sphinx, faulted, portrait, software_rotation, geometry_ready;
} session = {.backing = {.lock = -1}};

/* 60 Hz presentation: each call submits exactly PACED_FRAMES samples, running
 * as many machine frames as that takes. The buffer holds the remainder. */
enum { PACED_FRAMES = AWB_AUDIO_HZ / 60 };
static struct {
    bool enabled;
    unsigned count;
    int16_t samples[(PACED_FRAMES + AWB_AUDIO_FRAMES) * AWB_AUDIO_CHANNELS];
} paced;

static bool controller_enabled = true;
static uint32_t pixels[AWB_WIDTH * AWB_HEIGHT];

typedef struct { unsigned id; uint32_t button; } input_mapping;
static const input_mapping mapping[] = {
    {RETRO_DEVICE_ID_JOYPAD_UP, AWB_X1}, {RETRO_DEVICE_ID_JOYPAD_RIGHT, AWB_X2},
    {RETRO_DEVICE_ID_JOYPAD_DOWN, AWB_X3}, {RETRO_DEVICE_ID_JOYPAD_LEFT, AWB_X4},
    {RETRO_DEVICE_ID_JOYPAD_X, AWB_Y1}, {RETRO_DEVICE_ID_JOYPAD_A, AWB_Y2},
    {RETRO_DEVICE_ID_JOYPAD_B, AWB_Y3}, {RETRO_DEVICE_ID_JOYPAD_Y, AWB_Y4},
    {RETRO_DEVICE_ID_JOYPAD_START, AWB_START},
    {RETRO_DEVICE_ID_JOYPAD_R, AWB_A}, {RETRO_DEVICE_ID_JOYPAD_L, AWB_B},
};

static void report(const char *message)
{
    if (logger) logger(RETRO_LOG_ERROR, "[AweBird] %s\n", message);
    else fprintf(stderr, "[AweBird] %s\n", message);
    struct retro_message notification = {message, 180};
    if (environment) environment(RETRO_ENVIRONMENT_SET_MESSAGE, &notification);
}

static const char *option(const char *key)
{
    struct retro_variable input = {key, NULL};
    return environment && environment(RETRO_ENVIRONMENT_GET_VARIABLE, &input) ? input.value : NULL;
}

static struct retro_game_geometry geometry(void)
{
    return (struct retro_game_geometry){
        .base_width = session.software_rotation ? AWB_HEIGHT : AWB_WIDTH,
        .base_height = session.software_rotation ? AWB_WIDTH : AWB_HEIGHT,
        .max_width = AWB_WIDTH, .max_height = AWB_WIDTH,
        .aspect_ratio = session.software_rotation ? (float)AWB_HEIGHT / AWB_WIDTH :
                                                   (float)AWB_WIDTH / AWB_HEIGHT,
    };
}

static void update_orientation(void)
{
    const char *value = option("awebird_orientation");
    bool portrait = awb_is_portrait(session.machine);
    if (value && strcmp(value, "landscape") == 0) portrait = false;
    if (value && strcmp(value, "portrait") == 0) portrait = true;
    if (session.geometry_ready && portrait == session.portrait) return;
    unsigned rotation = portrait ? 1 : 0;
    bool had_rotation = session.geometry_ready && session.portrait && !session.software_rotation;
    bool accepted = environment(RETRO_ENVIRONMENT_SET_ROTATION, &rotation);
    if (!accepted && !portrait && had_rotation) {
        report("Frontend could not restore landscape rotation");
        return;
    }
    session.portrait = portrait;
    session.software_rotation = portrait && !accepted;
    session.geometry_ready = true;
    struct retro_game_geometry changed = geometry();
    environment(RETRO_ENVIRONMENT_SET_GEOMETRY, &changed);
}

static bool read_firmware(uint8_t *bytes, size_t size, const char *name)
{
    const char *directory = NULL;
    if (!environment(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &directory) || !directory || !*directory)
        return false;
    size_t length = strlen(directory);
    size_t name_size = strlen(name) + 1;
    if (length > SIZE_MAX - name_size - 1) return false;
    char *path = malloc(length + 1 + name_size);
    if (!path) return false;
    memcpy(path, directory, length);
    path[length] = '/';
    memcpy(path + length + 1, name, name_size);
    FILE *file = fopen(path, "rb");
    free(path);
    if (!file) return false;
    bool valid = fread(bytes, 1, size, file) == size &&
                 fgetc(file) == EOF && !ferror(file);
    return fclose(file) == 0 && valid;
}

static awb_status load_machine(awb_machine *machine, const uint8_t *rom, size_t size)
{
    if (session.sphinx)
        return awb_load_color_with_firmware(machine, rom, size, session.firmware,
                                            AWB_COLOR_FIRMWARE_BYTES);
    if (session.cold_boot)
        return awb_load_with_firmware(machine, rom, size,
                                      session.firmware, AWB_FIRMWARE_BYTES);
    return awb_load_diagnostic(machine, rom, size);
}

void retro_set_environment(retro_environment_t cb)
{
    environment = cb;
    if (!cb) return;
    static const struct retro_variable options[] = {
        {"awebird_boot", "Boot path (restart required); firmware|direct"},
        {"awebird_model", "Console model (reload content); original|color"},
        {"awebird_headphones", "Virtual headphones (reload content); disconnected|connected"},
        {"awebird_frame_rate", "Frame rate (reload content); native|60 Hz"},
        {"awebird_orientation", "Display orientation; auto|landscape|portrait"},
        {NULL, NULL}
    };
    cb(RETRO_ENVIRONMENT_SET_VARIABLES, (void *)options);
}

void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { audio = cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll = cb; }
void retro_set_input_state(retro_input_state_t cb) { input_state = cb; }

void retro_init(void)
{
    struct retro_log_callback callback = {0};
    if (environment && environment(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &callback))
        logger = callback.log;
}

void retro_set_controller_port_device(unsigned port, unsigned device)
{
    if (!port) controller_enabled = (device & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD;
}

void retro_get_system_info(struct retro_system_info *info)
{
    *info = (struct retro_system_info){
        .library_name = "AweBird", .library_version = "0.1.0-dev", .valid_extensions = "ws|wsc",
        .need_fullpath = false, .block_extract = false,
    };
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
    *info = (struct retro_system_av_info){
        .geometry = geometry(),
        .timing = {.fps = paced.enabled ? 60.0 : (double)AWB_CLOCK_HZ / AWB_FRAME_CLOCKS,
                   .sample_rate = AWB_AUDIO_HZ}
    };
}

bool retro_load_game(const struct retro_game_info *game)
{
    if (!environment || !game || !game->data || session.machine) return false;
    if (game->size < 16 || game->size > AWB_MAX_ROM_BYTES) {
        report("Unsupported WonderSwan cartridge size");
        return false;
    }
    enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
    if (!environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
        report("The frontend did not accept XRGB8888 video");
        return false;
    }
    const char *boot = option("awebird_boot");
    session.cold_boot = !boot || strcmp(boot, "direct") != 0;
    const char *model = option("awebird_model");
    session.sphinx = model && strcmp(model, "color") == 0;
    if (session.sphinx && !session.cold_boot) {
        report("WonderSwan Color requires the firmware boot path");
        return false;
    }
    size_t firmware_size = session.sphinx ? AWB_COLOR_FIRMWARE_BYTES : AWB_FIRMWARE_BYTES;
    const char *firmware_name = session.sphinx ? "awebird-sphinx.bin" : "awebird-aswan.bin";
    if (session.cold_boot && !read_firmware(session.firmware, firmware_size, firmware_name)) {
        char message[128];
        snprintf(message, sizeof(message), "Place the %zu KiB %s firmware in the frontend system directory",
                 firmware_size / 1024, firmware_name);
        report(message);
        return false;
    }

    awb_machine *candidate = awb_create(NULL);
    uint8_t *rom = malloc(game->size);
    const char *error = NULL;
    if (!candidate || !rom) {
        error = "Could not allocate emulator state";
    } else {
        memcpy(rom, game->data, game->size);
        const char *headphones = option("awebird_headphones");
        awb_set_headphones_connected(candidate, headphones && strcmp(headphones, "connected") == 0);
        awb_status status = load_machine(candidate, rom, game->size);
        if (status != AWB_OK) error = awb_status_string(status);
    }
    awb_backing backing = {.lock = -1};
    if (!error && awb_sram_size(candidate)) {
        const char *directory = NULL;
        environment(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &directory);
        error = awb_backing_open(&backing, candidate, directory, rom, game->size);
    }
    if (error) {
        report(error);
        free(rom);
        awb_destroy(candidate);
        awb_backing_close(&backing);
        return false;
    }
    session.rom = rom;
    session.rom_size = game->size;
    session.machine = candidate;
    session.backing = backing;
    session.faulted = false;
    session.geometry_ready = false;
    const char *rate = option("awebird_frame_rate");
    paced.enabled = rate && strcmp(rate, "60 Hz") == 0;
    paced.count = 0;
    update_orientation();
    return true;
}

void retro_unload_game(void)
{
    if (!session.machine) return;
    const char *error = session.faulted ? NULL : awb_backing_save(&session.backing, session.machine);
    if (error) report(error);
    awb_backing_close(&session.backing);
    awb_destroy(session.machine);
    free(session.rom);
    session.machine = NULL;
    session.rom = NULL;
    session.geometry_ready = false;
    session.software_rotation = false;
    session.portrait = false;
    if (environment) {
        unsigned zero = 0;
        environment(RETRO_ENVIRONMENT_SET_ROTATION, &zero);
    }
}

void retro_deinit(void)
{
    retro_unload_game();
    logger = NULL;
    controller_enabled = true;
}

void retro_reset(void)
{
    if (!session.machine) return;
    size_t extent = awb_sram_size(session.machine);
    uint8_t sram[AWB_SRAM_MAX_BYTES];
    bool has_sram = extent != 0;
    if (has_sram && awb_copy_sram(session.machine, sram, extent) != AWB_OK) {
        report("Could not preserve SRAM on reset");
        return;
    }
    awb_status status = load_machine(session.machine, session.rom, session.rom_size);
    if (status == AWB_OK && has_sram) status = awb_import_sram(session.machine, sram, extent);
    if (status != AWB_OK) report(awb_status_string(status));
    session.faulted = status != AWB_OK;
    paced.count = 0;
}

static uint32_t sample_buttons(void)
{
    if (input_poll) input_poll();
    if (!controller_enabled || !input_state) return 0;
    uint32_t buttons = 0;
    for (unsigned i = 0; i < sizeof(mapping) / sizeof(mapping[0]); ++i) {
        if (input_state(0, RETRO_DEVICE_JOYPAD, 0, mapping[i].id)) buttons |= mapping[i].button;
    }
    return buttons;
}

static void publish_video(const awb_frame *frame)
{
    if (!video) return;
    const uint32_t *rgb = awb_color_pixels(session.machine);
    if (rgb && !session.software_rotation) {
        video(rgb, AWB_WIDTH, AWB_HEIGHT, AWB_WIDTH * sizeof(*rgb));
        return;
    }
    for (unsigned y = 0; y < AWB_HEIGHT; ++y) {
        for (unsigned x = 0; x < AWB_WIDTH; ++x) {
            unsigned source = y * AWB_WIDTH + x;
            unsigned target = session.software_rotation ? (AWB_WIDTH - 1 - x) * AWB_HEIGHT + y : source;
            pixels[target] = rgb ? rgb[source] : frame->pixels[source] * UINT32_C(0x010101);
        }
    }
    unsigned width = session.software_rotation ? AWB_HEIGHT : AWB_WIDTH;
    unsigned height = session.software_rotation ? AWB_WIDTH : AWB_HEIGHT;
    video(pixels, width, height, width * sizeof(*pixels));
}

static const awb_frame *run_machine_frame(uint32_t buttons)
{
    const awb_frame *frame;
    awb_status status = awb_run_frame(session.machine, buttons, &frame);
    if (status == AWB_OK) return frame;
    awb_execution execution = awb_get_execution(session.machine);
    char detail[160];
    snprintf(detail, sizeof(detail), "%s at %05x (opcode %02x, guest clock %llu)",
             awb_status_string(status), (unsigned)execution.instruction_address,
             (unsigned)execution.opcode, (unsigned long long)execution.clocks);
    report(detail);
    session.faulted = true;
    return NULL;
}

static void submit_audio(const int16_t *samples, unsigned frames)
{
    if (audio_batch) audio_batch(samples, frames);
    else if (audio) {
        for (unsigned i = 0; i < frames; ++i)
            audio(samples[2 * i], samples[2 * i + 1]);
    }
}

void retro_run(void)
{
    if (!session.machine || session.faulted) return;
    bool changed = false;
    if (environment(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) && changed) update_orientation();
    uint32_t buttons = sample_buttons();
    if (!paced.enabled) {
        const awb_frame *frame = run_machine_frame(buttons);
        if (!frame) return;
        publish_video(frame);
        submit_audio(frame->audio, AWB_AUDIO_FRAMES);
        return;
    }
    /* The remainder is always under one machine frame, so at least one runs. */
    const awb_frame *frame = NULL;
    while (paced.count < PACED_FRAMES) {
        frame = run_machine_frame(buttons);
        if (!frame) return;
        memcpy(paced.samples + paced.count * AWB_AUDIO_CHANNELS, frame->audio, sizeof(frame->audio));
        paced.count += AWB_AUDIO_FRAMES;
    }
    publish_video(frame);
    submit_audio(paced.samples, PACED_FRAMES);
    paced.count -= PACED_FRAMES;
    memmove(paced.samples, paced.samples + PACED_FRAMES * AWB_AUDIO_CHANNELS,
            paced.count * AWB_AUDIO_CHANNELS * sizeof(*paced.samples));
}

unsigned retro_api_version(void) { return RETRO_API_VERSION; }
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
size_t retro_serialize_size(void) { return 0; }
bool retro_serialize(void *data, size_t size) { (void)data; (void)size; return false; }
bool retro_unserialize(const void *data, size_t size) { (void)data; (void)size; return false; }
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned index, bool enabled, const char *code)
{
    (void)index; (void)enabled; (void)code;
}
bool retro_load_game_special(unsigned type, const struct retro_game_info *data, size_t count)
{
    (void)type; (void)data; (void)count;
    return false;
}
void *retro_get_memory_data(unsigned id) { (void)id; return NULL; }
size_t retro_get_memory_size(unsigned id) { (void)id; return 0; }
