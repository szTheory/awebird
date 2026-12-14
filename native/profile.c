#include "profile.h"

#include <string.h>

#define FRAME_LIMIT UINT32_MAX
#define AUDIO_SAMPLES (AWB_AUDIO_FRAMES * AWB_AUDIO_CHANNELS)

static const char diagnostic_profile[] = "awebird-wonderswan-diagnostic-v1";
static const char diagnostic_configuration[] = "awebird-original-diagnostic";
static const char cartridge_configuration[] = "awebird-original-cartridge";

static bool accepts_configuration(bool cartridge, const char *id)
{
    return !id || strcmp(id, cartridge ? cartridge_configuration : diagnostic_configuration) == 0;
}

bool lf_awebird_is_cartridge(const char *id)
{
    return id && strcmp(id, AWB_LF_CARTRIDGE_PROFILE) == 0;
}

bool lf_awebird_matches(const char *id)
{
    return id && (strcmp(id, diagnostic_profile) == 0 || lf_awebird_is_cartridge(id));
}

lf_status lf_awebird_profile(bool cartridge, const char *id, lf_profile *out)
{
    if (!accepts_configuration(cartridge, id)) return LF_UNSUPPORTED;
    *out = (lf_profile){
        .struct_size = sizeof(*out), .core_id = "awebird",
        .profile_id = cartridge ? AWB_LF_CARTRIDGE_PROFILE : diagnostic_profile,
        .build_id = LF_BUILD_ID, .api_revision = 1, .behavior_revision = 1,
        .input_mask = AWB_BUTTON_MASK, .max_work_units = 1, .max_guest_units = FRAME_LIMIT,
        .atomic_quantum_units = 1, .time_unit = LF_TIME_FRAME,
        .input_sampling = LF_INPUT_AT_ADVANCE_START, .video_format = LF_VIDEO_GRAY8,
        .audio_encoding = LF_AUDIO_S16_NATIVE, .audio_layout = LF_AUDIO_INTERLEAVED,
        .video_width = AWB_WIDTH, .video_height = AWB_HEIGHT, .video_bytes_per_pixel = 1,
        .audio_rate_numerator = AWB_AUDIO_HZ, .audio_rate_denominator = 1,
        .audio_channels = AWB_AUDIO_CHANNELS, .min_video_stride_bytes = AWB_WIDTH,
        .max_audio_samples_per_call = AUDIO_SAMPLES,
        .max_content_bytes = cartridge ? AWB_MAX_ROM_BYTES : AWB_ROM_BYTES,
        .effective_configuration_id = cartridge ? cartridge_configuration : diagnostic_configuration,
        .frame_rate_numerator = 4000, .frame_rate_denominator = 53,
    };
    return LF_OK;
}

lf_status lf_awebird_capability(bool cartridge, const char *id, lf_capability capability,
                               uint32_t *supported)
{
    if (!accepts_configuration(cartridge, id)) return LF_UNSUPPORTED;
    switch (capability) {
    case LF_CAP_LOGICAL_INPUT: case LF_CAP_BOUNDED_EXECUTION:
    case LF_CAP_SOFTWARE_VIDEO: case LF_CAP_AUDIO:
        *supported = 1;
        return LF_OK;
    case LF_CAP_IN_MEMORY_MEDIA_COPY:
        if (!cartridge) return LF_UNSUPPORTED;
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
    out->effective_configuration_id = state->cartridge ? cartridge_configuration : diagnostic_configuration;
    return LF_OK;
}

lf_status lf_awebird_load(lf_awebird *state, const lf_load_request *request, lf_load_result *out)
{
    *out = (lf_load_result){.struct_size = sizeof(*out)};
    if (!request || request->struct_size != sizeof(*request) ||
        !request->content_data || !request->content_size_bytes) return LF_INVALID_ARGUMENT;
    if (state->cartridge || !accepts_configuration(false, request->configuration_id)) return LF_UNSUPPORTED;
    if (request->content_size_bytes > AWB_ROM_BYTES) return LF_LIMIT_EXCEEDED;
    if (awb_load_diagnostic(state->machine, request->content_data,
                            request->content_size_bytes) != AWB_OK) return LF_UNSUPPORTED;
    return finish_load(state, request->content_size_bytes, out);
}

lf_status lf_awebird_load_cartridge(lf_awebird *state, const awb_lf_cartridge_request_v1 *request,
                                   lf_load_result *out)
{
    if (!state->cartridge) return LF_UNSUPPORTED;
    if (!request || request->struct_size != sizeof(*request) ||
        !request->cartridge_data || !request->cartridge_size_bytes) return LF_INVALID_ARGUMENT;
    if (request->cartridge_size_bytes > AWB_MAX_ROM_BYTES) return LF_LIMIT_EXCEEDED;
    awb_status status = awb_load_with_firmware(state->machine,
        request->cartridge_data, request->cartridge_size_bytes,
        request->firmware_data, request->firmware_size_bytes);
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
    if (!state->cartridge) return LF_UNSUPPORTED;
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
    if (!state->cartridge) return LF_UNSUPPORTED;
    if (!state->loaded) return LF_INVALID_ARGUMENT;
    if (!awb_sram_size(state->machine) || strcmp(identity, AWB_LF_CARTRIDGE_SRAM) != 0)
        return LF_UNSUPPORTED;
    return awb_import_sram(state->machine, source, extent_bytes) == AWB_OK ? LF_OK : LF_INVALID_ARGUMENT;
}

lf_status lf_awebird_advance(lf_awebird *state, const lf_run_request *request, lf_run_result *out)
{
    *out = (lf_run_result){
        .struct_size = sizeof(*out), .stop_reason = LF_STOP_REJECTED,
        .cumulative_units = state->frames, .time_unit = LF_TIME_FRAME,
        .video_format = LF_VIDEO_GRAY8, .video_width = AWB_WIDTH, .video_height = AWB_HEIGHT,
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
    if (!request->video_data || !request->audio_data || stride < AWB_WIDTH)
        return LF_INVALID_ARGUMENT;
    if (stride > (SIZE_MAX - AWB_WIDTH) / (AWB_HEIGHT - 1)) return LF_LIMIT_EXCEEDED;
    size_t extent = stride * (AWB_HEIGHT - 1) + AWB_WIDTH;
    if (request->video_capacity_bytes < extent || request->audio_capacity_samples < AUDIO_SAMPLES)
        return LF_BUFFER_TOO_SMALL;

    const awb_frame *frame;
    out->sampled_buttons = state->buttons;
    if (awb_run_frame(state->machine, state->buttons, &frame) != AWB_OK) {
        out->stop_reason = LF_STOP_CORE_HALTED;
        return LF_OK;
    }
    for (size_t y = 0; y < AWB_HEIGHT; ++y)
        memcpy(request->video_data + y * stride, frame->pixels + y * AWB_WIDTH, AWB_WIDTH);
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
