// gc_octagon_fw.h -- the GameCube modes' virtual octagonal gate on the live input (gc_octagon.h is the logic).
//
// gcInputFromSlot (nintendo_input.cpp), the one builder modes 19 / 26 / 27 share, calls gcOctApply for the sticks
// instead of slotSticks' per-axis pad blend. The settings are the running GameCube profile's (profset.h PSF_GO_M /
// PSF_GO_C); profsetApplyLive hands them over with gcOctConfigure. No other mode reaches this file.
#pragma once
#include <stdint.h>
#include "gc_octagon.h"

// the running GameCube profile's two setting blocks (Main, C); recomputes the geometry and starts every slot over
void gcOctConfigure(const uint8_t *mainBlock, const uint8_t *cBlock);
// slot's sticks for a GameCube report: the physical sticks (stick deadzones applied), the trackpad assigned to a
// stick taking it over while touched, both through the gate; plays the notch / edge ticks on the trackpads
void gcOctApply(uint8_t slot, int16_t *lx, int16_t *ly, int16_t *rx,
		int16_t *ry);
