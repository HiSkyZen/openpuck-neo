/*
 * SPDX-License-Identifier: MIT
 * OpenPuck-Neo local addition to libjoycon2 (NOTICE.md).
 *
 * jc2_profile -- which Switch 2 controller this stack presents. The Joy-Con 2
 * pair is libjoycon2's own; the Pro Controller 2 (057E:2069) and the NSO
 * GameCube controller (057E:2073) are single-link devices on the same link
 * layer, ATT server and pairing, and differ only in:
 *   - the advertised product ID and GAP name,
 *   - the UUIDs of four characteristics (handles 0x000E native input,
 *     0x0012 vibration, 0x0016 vibration + command, 0x001E command
 *     response #2; every other handle and UUID is shared),
 *   - the GATT cache key at 0x0007 (a different device must not reuse a
 *     Joy-Con's cached table),
 *   - the native report (0x09 / 0x0A instead of 0x07 / 0x08) and the command
 *     answers, both of which the application supplies (jc2_ext_cbs_t).
 * Source: ndeadly/switch2_controller_research bluetooth_interface.md
 * (facts only), the same table in linux-switch2 PROTOCOL.md.
 */
#ifndef JC2_PROFILE_H
#define JC2_PROFILE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	JC2_PROFILE_JOYCON = 0,
	JC2_PROFILE_PRO2 = 1,
	JC2_PROFILE_NSO_GC = 2
} jc2_profile_t;

/* Set before jc2_start() (jc2_init does it from jc2_config_t.profile). */
void jc2_profile_set(jc2_profile_t p);
jc2_profile_t jc2_profile_get(void);

/* The advertised / USB product ID of a side under the current profile. */
uint16_t jc2_profile_pid(uint8_t side);
/* GAP device name (0x2A00). */
const char *jc2_profile_name(uint8_t side);
/* GAP appearance (0x2A01); 0 for the Joy-Con pair, as before. */
uint16_t jc2_profile_appearance(void);
/* The 8-byte 0x0007 GATT cache key the profile serves, or NULL for the derived one. */
const uint8_t *jc2_profile_cache_key(void);
/*
 * The 128-bit UUID (little-endian) the profile puts on handle, or NULL when
 * the handle keeps libjoycon2's Joy-Con UUID.
 */
const uint8_t *jc2_profile_uuid(uint16_t handle);

#ifdef __cplusplus
}
#endif

#endif /* JC2_PROFILE_H */
