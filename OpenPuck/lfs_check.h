#pragma once
#include <stddef.h>
#include <stdint.h>

// What a settings filesystem image was found to have wrong (0 = sound).
enum LfsCheckResult : uint8_t {
	LFS_CHECK_OK = 0,
	LFS_CHECK_NO_SUPERBLOCK,
	LFS_CHECK_BAD_DIR,
	LFS_CHECK_BAD_FILE,
};

#define LFS_CHECK_BLOCK_MAX 128u
#define LFS_CHECK_NO_BLOCK 0xFFFFFFFFu

// One step of a repair: a directory block to write so that it no longer names what is damaged.
struct LfsRepair {
	// where to write data: the older half of the directory's block pair. LFS_CHECK_NO_BLOCK = the image cannot
	// be repaired (its superblock or the start of the root directory is gone)
	uint32_t block;
	uint8_t data[LFS_CHECK_BLOCK_MAX];
};

// Walks a LittleFS v1 image read straight from flash, without the library, and reports the first thing on it that
// the library could not walk. LittleFS v1 asserts (on the device: hangs) instead of returning an error on those, so
// this runs before anything opens a file. With repair, it also works out the block that drops only the damaged part;
// write it and check again until the image is sound. Each step removes at least one entry or directory block, so the
// steps end. A file is only ever dropped when its block chain breaks a rule that LittleFS keeps for every file.
LfsCheckResult lfsCheckImage(const uint8_t *image, uint32_t blockSize,
			     uint32_t blockCount, LfsRepair *repair = nullptr);
