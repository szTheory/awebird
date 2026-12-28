/* SPDX-License-Identifier: Apache-2.0
 * The lf_* interface for the FuturoPlayer web module. It is linked with
 * libfuturo's browser bridge and serves the WonderSwan (ws-v1) and WonderSwan
 * Color (wsc-v1) profiles. Both boot embedded CC0 Metis firmware.
 */
#include <libfuturo/libfuturo.h>

#include <awebird/machine.h>

#include "firmware.h"

#include <stdlib.h>
#include <string.h>

#ifndef LF_BUILD_ID
#define LF_BUILD_ID "unversioned"
#endif

#define MEDIA_IDENTITY "ws-cartridge-sram-v1"
#define VIDEO_STRIDE (AWB_WIDTH * 3u)
#define VIDEO_BYTES ((size_t)VIDEO_STRIDE * AWB_HEIGHT)
#define AUDIO_SAMPLES (AWB_AUDIO_FRAMES * AWB_AUDIO_CHANNELS)

typedef struct {
    const char *profile_id;
    const char *configuration_id;
    bool color;
} config;

static const config configs[] = {
    {"ws-v1", "ws-default", false},
    {"wsc-v1", "wsc-default", true},
};

struct lf_instance {
    const config *config;
    awb_machine *machine;
    lf_allocate_fn allocate;
    lf_deallocate_fn deallocate;
    void *context;
    uint64_t frames;
    uint32_t buttons;
    bool loaded;
};

static const config *find_config(const char *profile_id)
{
    if (!profile_id) return NULL;
    for (size_t i = 0; i < sizeof(configs) / sizeof(configs[0]); ++i)
        if (strcmp(profile_id, configs[i].profile_id) == 0) return &configs[i];
    return NULL;
}

static bool accepts(const config *c, const char *configuration_id)
{
    return !configuration_id || strcmp(configuration_id, c->configuration_id) == 0;
}

lf_status lf_get_profile(const char *profile_id, const char *configuration_id,
                         lf_profile *out)
{
    const config *c = find_config(profile_id);
    if (!out || out->struct_size != sizeof(*out)) return LF_INVALID_ARGUMENT;
    if (!c || !accepts(c, configuration_id)) return LF_UNSUPPORTED;
    *out = (lf_profile){
        .struct_size = sizeof(*out), .profile_id = c->profile_id,
        .core_id = "awebird", .build_id = LF_BUILD_ID,
        .api_revision = 1, .behavior_revision = 1,
        .input_mask = AWB_BUTTON_MASK, .max_work_units = 1,
        .max_guest_units = UINT32_MAX, .atomic_quantum_units = 1,
        .time_unit = LF_TIME_FRAME, .input_sampling = LF_INPUT_AT_ADVANCE_START,
        .video_format = LF_VIDEO_RGB24, .audio_encoding = LF_AUDIO_S16_NATIVE,
        .audio_layout = LF_AUDIO_INTERLEAVED,
        .video_width = AWB_WIDTH, .video_height = AWB_HEIGHT,
        .video_bytes_per_pixel = 3,
        .audio_rate_numerator = AWB_AUDIO_HZ, .audio_rate_denominator = 1,
        .audio_channels = AWB_AUDIO_CHANNELS,
        .min_video_stride_bytes = VIDEO_STRIDE,
        .max_audio_samples_per_call = AUDIO_SAMPLES,
        .max_content_bytes = AWB_MAX_ROM_BYTES,
        .effective_configuration_id = c->configuration_id,
        /* AWB_CLOCK_HZ / AWB_FRAME_CLOCKS, reduced. */
        .frame_rate_numerator = 4000, .frame_rate_denominator = 53,
        .pixel_aspect_numerator = 1, .pixel_aspect_denominator = 1,
    };
    return LF_OK;
}

lf_status lf_get_capability(const char *profile_id, const char *configuration_id,
                            lf_capability capability, uint32_t *supported)
{
    const config *c = find_config(profile_id);
    if (!supported) return LF_INVALID_ARGUMENT;
    if (!c || !accepts(c, configuration_id)) return LF_UNSUPPORTED;
    switch (capability) {
    case LF_CAP_LOGICAL_INPUT: case LF_CAP_BOUNDED_EXECUTION:
    case LF_CAP_SOFTWARE_VIDEO: case LF_CAP_AUDIO:
    case LF_CAP_IN_MEMORY_MEDIA_COPY:
        *supported = 1;
        return LF_OK;
    case LF_CAP_SNAPSHOT: case LF_CAP_HARDWARE_VIDEO: case LF_CAP_CONCURRENT_USE:
        return LF_UNSUPPORTED;
    }
    return LF_INVALID_ARGUMENT;
}

static void *default_allocate(void *context, size_t bytes)
{
    (void)context;
    return malloc(bytes);
}

static void default_deallocate(void *context, void *allocation)
{
    (void)context;
    free(allocation);
}

lf_status lf_create(const char *profile_id, const lf_create_options *options,
                    lf_instance **out)
{
    const config *c = find_config(profile_id);
    lf_allocate_fn allocate = default_allocate;
    lf_deallocate_fn deallocate = default_deallocate;
    void *context = NULL;
    if (!out) return LF_INVALID_ARGUMENT;
    *out = NULL;
    if (!c) return LF_UNSUPPORTED;
    if (options) {
        if (options->struct_size != sizeof(*options) ||
            !options->allocate != !options->deallocate) return LF_INVALID_ARGUMENT;
        if (options->allocate) {
            allocate = options->allocate;
            deallocate = options->deallocate;
            context = options->allocator_context;
        }
    }
    lf_instance *instance = allocate(context, sizeof(*instance));
    if (!instance) return LF_RESOURCE_EXHAUSTED;
    const awb_allocator machine_allocator = {allocate, deallocate, context};
    *instance = (lf_instance){
        .config = c, .machine = awb_create(&machine_allocator),
        .allocate = allocate, .deallocate = deallocate, .context = context,
    };
    if (!instance->machine) {
        deallocate(context, instance);
        return LF_RESOURCE_EXHAUSTED;
    }
    /* Games then route all four channels in stereo. */
    awb_set_headphones_connected(instance->machine, true);
    *out = instance;
    return LF_OK;
}

lf_status lf_destroy(lf_instance **owned)
{
    if (!owned || !*owned) return LF_INVALID_ARGUMENT;
    lf_instance *instance = *owned;
    awb_destroy(instance->machine);
    instance->deallocate(instance->context, instance);
    *owned = NULL;
    return LF_OK;
}

lf_status lf_set_input(lf_instance *instance, const lf_input *input)
{
    if (!instance || !input || input->struct_size != sizeof(*input) ||
        (input->buttons & ~AWB_BUTTON_MASK)) return LF_INVALID_ARGUMENT;
    instance->buttons = input->buttons;
    return LF_OK;
}

lf_status lf_load(lf_instance *instance, const lf_load_request *request,
                  lf_load_result *out)
{
    if (!out || out->struct_size != sizeof(*out)) return LF_INVALID_ARGUMENT;
    *out = (lf_load_result){.struct_size = sizeof(*out)};
    if (!instance || !request || request->struct_size != sizeof(*request) ||
        !request->content_data || !request->content_size_bytes)
        return LF_INVALID_ARGUMENT;
    if (!accepts(instance->config, request->configuration_id)) return LF_UNSUPPORTED;
    if (request->content_size_bytes > AWB_MAX_ROM_BYTES) return LF_LIMIT_EXCEEDED;
    awb_status status = instance->config->color
        ? awb_load_color_with_firmware(instance->machine, request->content_data,
              request->content_size_bytes, metis_sphinx, sizeof(metis_sphinx))
        : awb_load_with_firmware(instance->machine, request->content_data,
              request->content_size_bytes, metis_aswan, sizeof(metis_aswan));
    if (status == AWB_RESOURCE_EXHAUSTED) return LF_RESOURCE_EXHAUSTED;
    /* EEPROM saves, other mappers and malformed images are all refused here. */
    if (status != AWB_OK) return LF_UNSUPPORTED;
    instance->loaded = true;
    instance->frames = 0;
    instance->buttons = 0;
    out->loaded = 1;
    out->content_size_bytes = request->content_size_bytes;
    out->effective_configuration_id = instance->config->configuration_id;
    return LF_OK;
}

lf_status lf_advance(lf_instance *instance, const lf_run_request *request,
                     lf_run_result *out)
{
    if (!out || out->struct_size != sizeof(*out)) return LF_INVALID_ARGUMENT;
    *out = (lf_run_result){
        .struct_size = sizeof(*out), .stop_reason = LF_STOP_REJECTED,
        .time_unit = LF_TIME_FRAME, .video_format = LF_VIDEO_RGB24,
        .video_width = AWB_WIDTH, .video_height = AWB_HEIGHT,
        .audio_encoding = LF_AUDIO_S16_NATIVE, .audio_layout = LF_AUDIO_INTERLEAVED,
        .audio_rate_numerator = AWB_AUDIO_HZ, .audio_rate_denominator = 1,
        .audio_channels = AWB_AUDIO_CHANNELS,
    };
    if (!instance || !request || request->struct_size != sizeof(*request))
        return LF_INVALID_ARGUMENT;
    out->requested_units = request->work_units;
    out->cumulative_units = instance->frames;
    out->video_stride_bytes = request->video_stride_bytes;
    if (request->work_units == 0) {
        out->stop_reason = LF_STOP_BUDGET_REACHED;
        return LF_OK;
    }
    if (!instance->loaded) return LF_INVALID_ARGUMENT;
    if (request->work_units > 1 || instance->frames >= UINT32_MAX) return LF_LIMIT_EXCEEDED;
    const size_t stride = request->video_stride_bytes;
    if (!request->video_data || !request->audio_data || stride < VIDEO_STRIDE)
        return LF_INVALID_ARGUMENT;
    if (stride > (SIZE_MAX - VIDEO_STRIDE) / (AWB_HEIGHT - 1)) return LF_LIMIT_EXCEEDED;
    const size_t extent = stride * (AWB_HEIGHT - 1) + VIDEO_STRIDE;
    if (request->video_capacity_bytes < extent ||
        request->audio_capacity_samples < AUDIO_SAMPLES) return LF_BUFFER_TOO_SMALL;

    const awb_frame *frame;
    out->sampled_buttons = instance->buttons;
    if (awb_run_frame(instance->machine, instance->buttons, &frame) != AWB_OK) {
        out->stop_reason = LF_STOP_CORE_HALTED;
        return LF_OK;
    }
    const uint32_t *color = awb_color_pixels(instance->machine);
    for (size_t y = 0; y < AWB_HEIGHT; ++y) {
        uint8_t *row = request->video_data + y * stride;
        for (size_t x = 0; x < AWB_WIDTH; ++x) {
            const size_t at = y * AWB_WIDTH + x;
            const uint32_t pixel = color ? color[at] : frame->pixels[at] * UINT32_C(0x010101);
            *row++ = (uint8_t)(pixel >> 16);
            *row++ = (uint8_t)(pixel >> 8);
            *row++ = (uint8_t)pixel;
        }
    }
    memcpy(request->audio_data, frame->audio, sizeof(frame->audio));
    out->stop_reason = LF_STOP_BUDGET_REACHED;
    out->actual_units = 1;
    out->cumulative_units = ++instance->frames;
    out->video_valid = 1;
    out->audio_valid = 1;
    out->video_extent_bytes = extent;
    out->audio_produced_samples = AUDIO_SAMPLES;
    return LF_OK;
}

lf_status lf_copy_media(lf_instance *instance, uint8_t *destination,
                        size_t capacity_bytes, lf_media_info *out)
{
    if (!instance || !out || out->struct_size != sizeof(*out) || !instance->loaded)
        return LF_INVALID_ARGUMENT;
    const size_t extent = awb_sram_size(instance->machine);
    if (!extent) return LF_UNSUPPORTED;
    if (capacity_bytes < extent) return LF_BUFFER_TOO_SMALL;
    if (!destination || awb_copy_sram(instance->machine, destination, extent) != AWB_OK)
        return LF_INVALID_ARGUMENT;
    *out = (lf_media_info){
        .struct_size = sizeof(*out), .identity = MEDIA_IDENTITY,
        .extent_bytes = extent,
        .guest_generation = awb_sram_generation(instance->machine),
    };
    return LF_OK;
}

lf_status lf_import_media(lf_instance *instance, const char *identity,
                          const uint8_t *source, size_t extent_bytes)
{
    if (!instance || !identity || !source || !instance->loaded || instance->frames)
        return LF_INVALID_ARGUMENT;
    if (!awb_sram_size(instance->machine) || strcmp(identity, MEDIA_IDENTITY) != 0)
        return LF_UNSUPPORTED;
    return awb_import_sram(instance->machine, source, extent_bytes) == AWB_OK
        ? LF_OK : LF_INVALID_ARGUMENT;
}

/* No save states. */
lf_status lf_get_snapshot_size(lf_instance *instance, size_t *required_bytes)
{
    return instance && required_bytes ? LF_UNSUPPORTED : LF_INVALID_ARGUMENT;
}

lf_status lf_capture_snapshot(lf_instance *instance, uint8_t *destination,
                              size_t capacity_bytes)
{
    (void)capacity_bytes;
    return instance && destination ? LF_UNSUPPORTED : LF_INVALID_ARGUMENT;
}

lf_status lf_restore_snapshot(lf_instance *instance, const uint8_t *source,
                              size_t extent_bytes)
{
    (void)extent_bytes;
    return instance && source ? LF_UNSUPPORTED : LF_INVALID_ARGUMENT;
}
