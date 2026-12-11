#ifndef AWEBIRD_LIBFUTURO_PROFILE_H
#define AWEBIRD_LIBFUTURO_PROFILE_H

#include <awebird/machine.h>
#include <libfuturo/libfuturo.h>

typedef struct {
    awb_machine *machine;
    uint64_t frames;
    uint32_t buttons;
    bool loaded;
} lf_awebird;

bool lf_awebird_matches(const char *profile_id);
lf_status lf_awebird_profile(const char *configuration_id, lf_profile *out);
lf_status lf_awebird_capability(const char *configuration_id, lf_capability capability,
                                uint32_t *supported);
lf_status lf_awebird_input(lf_awebird *state, const lf_input *input);
lf_status lf_awebird_load(lf_awebird *state, const lf_load_request *request,
                          lf_load_result *out);
lf_status lf_awebird_advance(lf_awebird *state, const lf_run_request *request,
                             lf_run_result *out);

#endif
