#include "profile.h"

#include <string.h>

#define FRAME_LIMIT UINT32_MAX
#define AUDIO_SAMPLES (AWB_AUDIO_FRAMES * AWB_AUDIO_CHANNELS)

struct lf_awebird_config {
    const char *profile_id;
    const char *configuration_id;
    lf_video_format video_format;
    size_t bytes_per_pixel;
    size_t max_content_bytes;
    bool cartridge;
    bool sram;
};

static const lf_awebird_config configurations[] = {
    {"awebird-wonderswan-diagnostic-v1", "awebird-original-diagnostic",
     LF_VIDEO_GRAY8, 1, AWB_ROM_BYTES, false, false},
    {AWB_LF_CARTRIDGE_PROFILE, "awebird-original-cartridge",
     LF_VIDEO_GRAY8, 1, AWB_MAX_ROM_BYTES, true, true},
    {AWB_LF_COLOR_PROFILE, "awebird-color-cartridge",
     LF_VIDEO_RGB24, 3, AWB_MAX_ROM_BYTES, true, false},
    {AWB_LF_COLOR_SRAM_PROFILE, "awebird-color-sram-cartridge",
     LF_VIDEO_RGB24, 3, AWB_MAX_ROM_BYTES, true, true},
};

static bool accepts_configuration(const lf_awebird_config *config, const char *id)
{
    return !id || strcmp(id, config->configuration_id) == 0;
}

const lf_awebird_config *lf_awebird_find_config(const char *id)
{
    if (!id) return NULL;
    for (size_t i = 0; i < sizeof(configurations) / sizeof(configurations[0]); ++i) {
        if (strcmp(id, configurations[i].profile_id) == 0) return &configurations[i];
    }
    return NULL;
}

lf_status lf_awebird_profile(const lf_awebird_config *config, const char *id, lf_profile *out)
{
    if (!accepts_configuration(config, id)) return LF_UNSUPPORTED;
    *out = (lf_profile){
        .struct_size = sizeof(*out), .core_id = "awebird",
        .profile_id = config->profile_id,
        .build_id = LF_BUILD_ID, .api_revision = 1, .behavior_revision = 1,
        .input_mask = AWB_BUTTON_MASK, .max_work_units = 1, .max_guest_units = FRAME_LIMIT,
        .atomic_quantum_units = 1, .time_unit = LF_TIME_FRAME,
        .input_sampling = LF_INPUT_AT_ADVANCE_START, .video_format = config->video_format,
        .audio_encoding = LF_AUDIO_S16_NATIVE, .audio_layout = LF_AUDIO_INTERLEAVED,
        .video_width = AWB_WIDTH, .video_height = AWB_HEIGHT, .video_bytes_per_pixel = config->bytes_per_pixel,
        .audio_rate_numerator = AWB_AUDIO_HZ, .audio_rate_denominator = 1,
        .audio_channels = AWB_AUDIO_CHANNELS, .min_video_stride_bytes = AWB_WIDTH * config->bytes_per_pixel,
        .max_audio_samples_per_call = AUDIO_SAMPLES,
        .max_content_bytes = config->max_content_bytes,
        .effective_configuration_id = config->configuration_id,
        .frame_rate_numerator = 4000, .frame_rate_denominator = 53,
    };
    return LF_OK;
}

lf_status lf_awebird_capability(const lf_awebird_config *config, const char *id,
                                lf_capability capability, uint32_t *supported)
{
    if (!accepts_configuration(config, id)) return LF_UNSUPPORTED;
    switch (capability) {
    case LF_CAP_LOGICAL_INPUT: case LF_CAP_BOUNDED_EXECUTION:
    case LF_CAP_SOFTWARE_VIDEO: case LF_CAP_AUDIO:
        *supported = 1;
        return LF_OK;
    case LF_CAP_IN_MEMORY_MEDIA_COPY:
        if (!config->sram) return LF_UNSUPPORTED;
        *supported = 1;
        return LF_OK;
    case LF_CAP_SNAPSHOT:
    case LF_CAP_HARDWARE_VIDEO: case LF_CAP_CONCURRENT_USE:
        return LF_UNSUPPORTED;
    }
    return LF_INVALID_ARGUMENT;
}

lf_status lf_awebird_input(lf_awebird *state, const lf_input *input)
{
    if (input->struct_size != sizeof(*input) || (input->buttons & ~AWB_BUTTON_MASK))
        return LF_INVALID_ARGUMENT;
    state->buttons = input->buttons;
    return LF_OK;
}

static lf_status finish_load(lf_awebird *state, size_t size, lf_load_result *out)
{
    state->loaded = true;
    state->frames = 0;
    state->buttons = 0;
    out->loaded = 1;
    out->content_size_bytes = size;
    out->effective_configuration_id = state->config->configuration_id;
    return LF_OK;
}

lf_status lf_awebird_load(lf_awebird *state, const lf_load_request *request, lf_load_result *out)
{
    *out = (lf_load_result){.struct_size = sizeof(*out)};
    if (!request || request->struct_size != sizeof(*request) ||
        !request->content_data || !request->content_size_bytes) return LF_INVALID_ARGUMENT;
    if (state->config->cartridge || !accepts_configuration(state->config, request->configuration_id)) return LF_UNSUPPORTED;
    if (request->content_size_bytes > AWB_ROM_BYTES) return LF_LIMIT_EXCEEDED;
    if (awb_load_diagnostic(state->machine, request->content_data,
                            request->content_size_bytes) != AWB_OK) return LF_UNSUPPORTED;
    return finish_load(state, request->content_size_bytes, out);
}

lf_status lf_awebird_load_cartridge(lf_awebird *state, const awb_lf_cartridge_request_v1 *request,
                                   lf_load_result *out)
{
    if (!state->config->cartridge) return LF_UNSUPPORTED;
    if (!request || request->struct_size != sizeof(*request) ||
        !request->cartridge_data || !request->cartridge_size_bytes) return LF_INVALID_ARGUMENT;
    if (request->cartridge_size_bytes > AWB_MAX_ROM_BYTES) return LF_LIMIT_EXCEEDED;
    const void *cart = request->cartridge_data;
    size_t size = request->cartridge_size_bytes;
    const void *firmware = request->firmware_data;
    size_t firmware_size = request->firmware_size_bytes;
    awb_status status;
    if (state->config->video_format == LF_VIDEO_RGB24) {
        /* The fifth byte from the end declares the cartridge's save type. */
        /* A profile with SRAM leaves save-type validation to the machine. */
        if (!state->config->sram && size >= 16 && ((const uint8_t *)cart)[size - 5] != 0)
            return LF_UNSUPPORTED;
        status = awb_load_color_with_firmware(state->machine, cart, size, firmware, firmware_size);
    } else {
        status = awb_load_with_firmware(state->machine, cart, size, firmware, firmware_size);
    }
    switch (status) {
    case AWB_OK: return finish_load(state, request->cartridge_size_bytes, out);
    case AWB_MISSING_FIRMWARE: case AWB_INVALID_FIRMWARE: return LF_INVALID_ARGUMENT;
    case AWB_RESOURCE_EXHAUSTED: return LF_RESOURCE_EXHAUSTED;
    default: return LF_UNSUPPORTED;
    }
}

lf_status lf_awebird_copy_media(const lf_awebird *state, uint8_t *destination,
                                size_t capacity_bytes, lf_media_info *out)
{
    if (!state->config->sram) return LF_UNSUPPORTED;
    if (!state->loaded) return LF_INVALID_ARGUMENT;
    size_t extent = awb_sram_size(state->machine);
    if (!extent) return LF_UNSUPPORTED;
    if (capacity_bytes < extent) return LF_BUFFER_TOO_SMALL;
    if (awb_copy_sram(state->machine, destination, extent) != AWB_OK) return LF_INVALID_ARGUMENT;
    *out = (lf_media_info){
        .struct_size = sizeof(*out), .identity = AWB_LF_CARTRIDGE_SRAM,
        .extent_bytes = extent, .guest_generation = awb_sram_generation(state->machine),
    };
    return LF_OK;
}

lf_status lf_awebird_import_media(lf_awebird *state, const char *identity,
                                  const uint8_t *source, size_t extent_bytes)
{
    if (!state->config->sram) return LF_UNSUPPORTED;
    if (!state->loaded) return LF_INVALID_ARGUMENT;
    if (!awb_sram_size(state->machine) || strcmp(identity, AWB_LF_CARTRIDGE_SRAM) != 0)
        return LF_UNSUPPORTED;
    return awb_import_sram(state->machine, source, extent_bytes) == AWB_OK ? LF_OK : LF_INVALID_ARGUMENT;
}

lf_status lf_awebird_advance(lf_awebird *state, const lf_run_request *request, lf_run_result *out)
{
    const lf_awebird_config *config = state->config;
    size_t row_bytes = AWB_WIDTH * config->bytes_per_pixel;
    *out = (lf_run_result){
        .struct_size = sizeof(*out), .stop_reason = LF_STOP_REJECTED,
        .cumulative_units = state->frames, .time_unit = LF_TIME_FRAME,
        .video_format = config->video_format, .video_width = AWB_WIDTH, .video_height = AWB_HEIGHT,
        .audio_encoding = LF_AUDIO_S16_NATIVE, .audio_layout = LF_AUDIO_INTERLEAVED,
        .audio_rate_numerator = AWB_AUDIO_HZ, .audio_rate_denominator = 1,
        .audio_channels = AWB_AUDIO_CHANNELS,
    };
    if (!request || request->struct_size != sizeof(*request)) return LF_INVALID_ARGUMENT;
    out->requested_units = request->work_units;
    out->video_stride_bytes = request->video_stride_bytes;
    if (request->work_units == 0) {
        out->stop_reason = LF_STOP_BUDGET_REACHED;
        return LF_OK;
    }
    if (!state->loaded) return LF_INVALID_ARGUMENT;
    if (request->work_units > 1 || state->frames >= FRAME_LIMIT) return LF_LIMIT_EXCEEDED;

    size_t stride = request->video_stride_bytes;
    if (!request->video_data || !request->audio_data || stride < row_bytes)
        return LF_INVALID_ARGUMENT;
    if (stride > (SIZE_MAX - row_bytes) / (AWB_HEIGHT - 1)) return LF_LIMIT_EXCEEDED;
    size_t extent = stride * (AWB_HEIGHT - 1) + row_bytes;
    if (request->video_capacity_bytes < extent || request->audio_capacity_samples < AUDIO_SAMPLES)
        return LF_BUFFER_TOO_SMALL;

    const awb_frame *frame;
    out->sampled_buttons = state->buttons;
    if (awb_run_frame(state->machine, state->buttons, &frame) != AWB_OK) {
        out->stop_reason = LF_STOP_CORE_HALTED;
        return LF_OK;
    }
    if (config->video_format == LF_VIDEO_RGB24) {
        const uint32_t *pixels = awb_color_pixels(state->machine);
        for (size_t y = 0; y < AWB_HEIGHT; ++y) {
            uint8_t *row = request->video_data + y * stride;
            for (size_t x = 0; x < AWB_WIDTH; ++x) {
                uint32_t pixel = *pixels++;
                *row++ = (uint8_t)(pixel >> 16);
                *row++ = (uint8_t)(pixel >> 8);
                *row++ = (uint8_t)pixel;
            }
        }
    } else {
        for (size_t y = 0; y < AWB_HEIGHT; ++y)
            memcpy(request->video_data + y * stride, frame->pixels + y * AWB_WIDTH, row_bytes);
    }
    memcpy(request->audio_data, frame->audio, sizeof(frame->audio));

    out->stop_reason = LF_STOP_BUDGET_REACHED;
    out->actual_units = 1;
    out->cumulative_units = ++state->frames;
    out->video_valid = 1;
    out->audio_valid = 1;
    out->video_extent_bytes = extent;
    out->audio_produced_samples = AUDIO_SAMPLES;
    return LF_OK;
}
