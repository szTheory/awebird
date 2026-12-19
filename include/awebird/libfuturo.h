#ifndef AWEBIRD_LIBFUTURO_H
#define AWEBIRD_LIBFUTURO_H

#include <libfuturo/libfuturo.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AWB_LF_CARTRIDGE_PROFILE "awebird-wonderswan-cartridge-v1"
#define AWB_LF_COLOR_PROFILE "awebird-wonderswan-color-cartridge-v1"
#define AWB_LF_COLOR_SRAM_PROFILE "awebird-wonderswan-color-sram-cartridge-v1"
#define AWB_LF_CARTRIDGE_SRAM "awebird-cartridge-sram-v1"

typedef struct awb_lf_cartridge_request_v1 {
    size_t struct_size;
    const void *cartridge_data;
    size_t cartridge_size_bytes;
    const void *firmware_data;
    size_t firmware_size_bytes;
} awb_lf_cartridge_request_v1;

/* Create AWB_LF_CARTRIDGE_PROFILE with lf_create for 4 KiB ASWAN firmware
 * and Gray8, AWB_LF_COLOR_PROFILE for 8 KiB SPHINX firmware and RGB24, or
 * AWB_LF_COLOR_SRAM_PROFILE for 8 KiB SPHINX firmware and RGB24.
 * The Color profile accepts battery-free cartridges and exposes no media.
 * The Color SRAM profile accepts battery-free, 8 KiB type-1 and 32 KiB
 * type-2 SRAM cartridges.
 * Both inputs are borrowed for this call. Serialize calls
 * on the instance, and keep the result disjoint from the request and inputs.
 * Success starts a new cold boot with fresh SRAM. Failure preserves the
 * current session and clears the load result except for its size, if valid.
 * Success reports the cartridge extent. Invalid arguments or firmware
 * return LF_INVALID_ARGUMENT. A cartridge beyond the profile limit returns
 * LF_LIMIT_EXCEEDED. Incompatible profiles or cartridge images return
 * LF_UNSUPPORTED. Allocation failure returns LF_RESOURCE_EXHAUSTED.
 *
 * For a type-1 or type-2 SRAM cart on the ASWAN or Color SRAM profile,
 * lf_copy_media returns AWB_LF_CARTRIDGE_SRAM and reports the declared
 * extent, up to AWB_SRAM_MAX_BYTES.
 * The SRAM token starts at zero on load and advances for each guest byte
 * write that changes SRAM. Import before guest execution does not change the
 * token. The host associates saved bytes with the cartridge and configuration. */
lf_status awb_lf_load_cartridge_v1(lf_instance *instance,
                                  const awb_lf_cartridge_request_v1 *request,
                                  lf_load_result *out);

#ifdef __cplusplus
}
#endif

#endif
