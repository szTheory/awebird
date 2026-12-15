#ifndef AWEBIRD_LIBFUTURO_PROFILE_H
#define AWEBIRD_LIBFUTURO_PROFILE_H

#include <awebird/machine.h>
#include <awebird/libfuturo.h>

typedef struct lf_awebird_config lf_awebird_config;

typedef struct {
    awb_machine *machine;
    uint64_t frames;
    uint32_t buttons;
    bool loaded;
    const lf_awebird_config *config;
} lf_awebird;

const lf_awebird_config *lf_awebird_find_config(const char *profile_id);
lf_status lf_awebird_profile(const lf_awebird_config *config, const char *configuration_id, lf_profile *out);
lf_status lf_awebird_capability(const lf_awebird_config *config, const char *configuration_id,
                                lf_capability capability, uint32_t *supported);
lf_status lf_awebird_input(lf_awebird *state, const lf_input *input);
lf_status lf_awebird_load(lf_awebird *state, const lf_load_request *request,
                          lf_load_result *out);
lf_status lf_awebird_load_cartridge(lf_awebird *state, const awb_lf_cartridge_request_v1 *request,
                                   lf_load_result *out);
lf_status lf_awebird_copy_media(const lf_awebird *state, uint8_t *destination,
                                size_t capacity_bytes, lf_media_info *out);
lf_status lf_awebird_import_media(lf_awebird *state, const char *identity,
                                  const uint8_t *source, size_t extent_bytes);
lf_status lf_awebird_advance(lf_awebird *state, const lf_run_request *request,
                             lf_run_result *out);

#endif
