/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Braden Mund
 *
 * libjoycon2 -- Portable C99 Joy-Con 2 BLE 5.0 peripheral & optical mouse stack.
 */

#ifndef JOYCON2_H
#define JOYCON2_H

#include "jc2_types.h"
#include "jc2_proto.h"
#include "jc2_ll.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Power-of-two callback event ring depth for thread-safe jc2_poll() draining. */
#define JC2_CB_EVT_Q_DEPTH 16u
#define JC2_RUMBLE_MAX_LEN 64u
/* OpenPuck-Neo local patch: how long pairing anew keeps the old bond */
#define JC2_PAIR_KEEP_MS 120000u

#define JC2_CB_EVT_CONNECTED 1u
#define JC2_CB_EVT_DISCONNECTED 2u
#define JC2_CB_EVT_PLAYER_LED 3u

typedef struct {
	uint8_t kind;
	uint8_t side;
	uint8_t aux;
	uint8_t peer_addr[6];
} jc2_cb_evt_t;

typedef struct {
	volatile bool pending;
	uint16_t len;
	uint8_t data[JC2_RUMBLE_MAX_LEN];
} jc2_rumble_slot_t;

/*
 * Caller-allocated Joy-Con 2 dual-link device state (zero dynamic allocation).
 */
typedef struct {
	jc2_config_t cfg;
	jc2_proto_state_t proto;
	jc2_input_t input;
	int32_t accum_mouse_dx;
	int32_t accum_mouse_dy;
	/* OpenPuck-Neo local patch: the left Joy-Con's own mouse accumulates too */
	int32_t accum_mouse_l_dx;
	int32_t accum_mouse_l_dy;
	bool started;
	bool game_ready;
	bool both_ready_fired;
	bool fresh_sync_pair;
	volatile bool bond_dirty;
	/* OpenPuck-Neo local patches (NOTICE.md) from here to adv_use_reconnect */
	uint32_t bond_dirty_ms;
	/*
	 * Pairing anew: the bond it replaces, until a console has paired with
	 * the new address. Without one within JC2_PAIR_KEEP_MS it comes back.
	 */
	jc2_bond_t kept_bond;
	bool have_kept;
	uint32_t pair_start_ms;
	/* 0x81 in every advertisement: asks a sleeping console to wake */
	bool wake_pending;
	/* no advertising any more; jc2_poll only drains events */
	bool halted;
	bool adv_use_reconnect[JC2_MAX_LINKS];
	uint32_t adv_switch_ms;
	uint32_t conn_ms[JC2_MAX_LINKS];
	uint32_t ready_ms[JC2_MAX_LINKS];
	uint32_t cccd08_ms[JC2_MAX_LINKS];
	uint32_t last_cmd_ms[JC2_MAX_LINKS];
	uint32_t game_ready_ms;
	uint32_t grip_pulse_start_ms;
	uint32_t grip_pulse_end_ms;
	uint32_t last_poll_ms;
	uint8_t peer_addr[JC2_MAX_LINKS][6];
	uint8_t peer_addr_type[JC2_MAX_LINKS];
	volatile uint8_t cb_evt_head;
	volatile uint8_t cb_evt_tail;
	jc2_cb_evt_t cb_evt_q[JC2_CB_EVT_Q_DEPTH];
	jc2_rumble_slot_t rumble_mb[JC2_MAX_LINKS];
} jc2_device_t;

/* Populate a jc2_config_t with factory device MAC and authentic Joy-Con 2 defaults. */
void jc2_config_default(jc2_config_t *cfg);

/* Initialize a caller-allocated jc2_device_t (loads saved bond via callback if set). */
void jc2_init(jc2_device_t *dev, const jc2_config_t *cfg);

/* Start BLE Link Layer and begin advertising/reconnecting enabled side(s). */
void jc2_start(jc2_device_t *dev, uint32_t now_ms);

/*
 * Disconnect active links, optionally rotate MAC epoch & wipe bonds, and advertise.
 * OpenPuck-Neo local patch: the wiped bond is not saved as such; the old one
 * stays stored until the new pairing is made, and returns if none is.
 */
void jc2_start_pairing(jc2_device_t *dev, bool clear_bonds, uint32_t now_ms);

/* OpenPuck-Neo local patches: */

/* Give up pairing anew: back to the bond it was to replace. False = none. */
bool jc2_cancel_pairing(jc2_device_t *dev, uint32_t now_ms);

/* Delete the bond for good and advertise for pairing under a new address. */
void jc2_forget(jc2_device_t *dev, uint32_t now_ms);

/* A bond change is not saved yet: hand it to save_bond now (before a reset). */
void jc2_save_now(jc2_device_t *dev);

/*
 * Arm (or take off) the wake byte in the advertisement, also in one already
 * on the air. For a moment only: with it standing, the console would wake
 * again as soon as it sleeps. Ignored without a bond.
 */
void jc2_request_wake(jc2_device_t *dev, bool on, uint32_t now_ms);

/*
 * Stop advertising and drop the links, for good until jc2_init(): the radio
 * can go back to another protocol once nothing is connected.
 */
void jc2_halt(jc2_device_t *dev);

/*
 * Pulse virtual grip registration buttons for Switch 2 "Change Grip/Order"
 * (L+R in JC2_MODE_PAIR_LR, or SL+SR in JC2_MODE_RIGHT_ONLY / JC2_MODE_LEFT_ONLY).
 */
void jc2_pulse_grip_lr(jc2_device_t *dev, uint32_t now_ms,
		       uint32_t duration_ms);

/*
 * Update live L+R input state; mouse_dx / mouse_dy are accumulated losslessly
 * until consumed by the next scheduled Right Joy-Con 2 BLE notification.
 */
void jc2_set_input(jc2_device_t *dev, const jc2_input_t *in);

/* Drive BLE polling, advertising/reconnect FSM, callbacks, and deferred bond saves. */
void jc2_poll(jc2_device_t *dev, uint32_t now_ms);

/* True once all enabled Joy-Con 2 side(s) are actively streaming at steady state. */
bool jc2_is_ready(const jc2_device_t *dev);

/* True if the BLE peripheral stack has been started. */
bool jc2_is_started(const jc2_device_t *dev);

/* Populate a read-only diagnostic snapshot of both links and protocol state. */
void jc2_get_status(const jc2_device_t *dev, jc2_status_t *out);

#ifdef __cplusplus
}
#endif

#endif /* JOYCON2_H */
