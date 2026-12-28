#include "lfs_check.h"
#include <string.h>

// LittleFS v1 on-disk layout, as written by the Adafruit core's littlefs 1.6:
// a metadata block is [rev u32][size u32, bit 31 = the directory continues in tail][tail pair 2 x u32], its
// entries, then a CRC32 that makes the CRC over the first `size` bytes come out 0. Each entry is
// [type][entry len][attr len][name len] then those bytes. The superblock pair is blocks 0 and 1. The tails thread
// every directory block on the image into one list, which the library walks before it hands out a block.
// A file is a list of blocks from the last to the first: block i starts with ctz(i) + 1 pointers, of which
// pointer k names block i - 2^k. Block 0 has none.
#define LFSC_HDR 16u
#define LFSC_TYPE_REG 0x11u
#define LFSC_TYPE_DIR 0x22u
#define LFSC_TYPE_SUPERBLOCK 0x2eu
#define LFSC_CONTINUES 0x80000000u
#define LFSC_NULL 0xFFFFFFFFu
#define LFSC_MAX_BLOCKS 1024u

struct LfscImage {
	const uint8_t *data;
	uint32_t blockSize, blockCount;
	const uint8_t *block(uint32_t i) const
	{
		return data + (size_t)i * blockSize;
	}
};

static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> (8 * i));
}

static uint32_t crc32Raw(const uint8_t *p, uint32_t n)
{
	uint32_t c = 0xFFFFFFFFu;
	for (uint32_t i = 0; i < n; i++) {
		c ^= p[i];
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ ((c & 1u) ? 0xEDB88320u : 0u);
	}
	return c;
}

// Of a metadata pair, the block with a valid CRC and the newer revision (the second one on a tie, as the library
// has it), or -1.
static int32_t pickBlock(const LfscImage &im, const uint32_t pair[2])
{
	int32_t best = -1;
	uint32_t bestRev = 0;
	if (pair[0] >= im.blockCount || pair[1] >= im.blockCount ||
	    pair[0] == pair[1])
		return -1;
	for (int i = 0; i < 2; i++) {
		const uint8_t *b = im.block(pair[i]);
		const uint32_t rev = rd32(b),
			       size = rd32(b + 4) & ~LFSC_CONTINUES;
		if (size < LFSC_HDR + 4u || size > im.blockSize ||
		    crc32Raw(b, size) != 0)
			continue;
		if (best < 0 || (int32_t)(rev - bestRev) >= 0) {
			best = (int32_t)pair[i];
			bestRev = rev;
		}
	}
	return best;
}

static uint32_t popCount(uint32_t v)
{
	uint32_t n = 0;
	for (; v; v &= v - 1u)
		n++;
	return n;
}

// Every pointer of every block of the file is in range (blocks 0 and 1 are the superblock's) and agrees with the
// chain. LittleFS writes pointer k of a block as a copy of pointer k - 1 of the block its pointer k - 1 names, so
// that is what each one is held against. An erased block reads as pointers far out of range.
static bool chainOk(const LfscImage &im, uint32_t head, uint32_t size)
{
	if (!size)
		return true;
	if (size > im.blockCount * im.blockSize)
		return false;
	const uint32_t payload = im.blockSize - 8u;
	uint32_t index = (size - 1u) / payload;
	if (index)
		index = (size - 1u - 4u * (popCount(index - 1u) + 2u)) /
			payload;
	if (index >= im.blockCount || head < 2u || head >= im.blockCount)
		return false;
	for (uint32_t cur = head; index; index--) {
		const uint8_t *b = im.block(cur);
		uint32_t prev = 0;
		for (uint32_t k = 0; k == 0 || !(index & ((1u << k) - 1u));
		     k++) {
			const uint32_t p = rd32(b + 4u * k);
			if (p < 2u || p >= im.blockCount)
				return false;
			if (k && rd32(im.block(prev) + 4u * (k - 1u)) != p)
				return false;
			prev = p;
		}
		cur = rd32(b);
	}
	return true;
}

static LfsCheckResult entryCheck(const LfscImage &im, const uint8_t *entry)
{
	const uint8_t type = entry[0] & 0x7Fu;
	if (type == LFSC_TYPE_REG)
		return entry[1] >= 8u && chainOk(im, rd32(entry + 4),
						 rd32(entry + 8)) ?
			       LFS_CHECK_OK :
			       LFS_CHECK_BAD_FILE;
	if (type == LFSC_TYPE_DIR && entry[1] >= 8u) {
		const uint32_t pair[2] = { rd32(entry + 4), rd32(entry + 8) };
		if (pickBlock(im, pair) >= 0)
			return LFS_CHECK_OK;
	}
	return LFS_CHECK_BAD_DIR;
}

// Copies the directory block's sound entries to out (a whole block, or nullptr to only check) and returns the first
// problem found. *len = where the entries end in out.
static LfsCheckResult keepEntries(const LfscImage &im, const uint8_t *b,
				  uint8_t *out, uint32_t *len)
{
	const uint32_t end = (rd32(b + 4) & ~LFSC_CONTINUES) - 4u;
	LfsCheckResult first = LFS_CHECK_OK;
	*len = LFSC_HDR;
	for (uint32_t off = LFSC_HDR; off < end;) {
		const uint32_t n =
			end - off < 4u ?
				end :
				4u + b[off + 1] + b[off + 2] + b[off + 3];
		// where the next entry starts is unknown: the rest of the block goes
		const bool overrun = n > end - off;
		const LfsCheckResult r = overrun ? LFS_CHECK_BAD_DIR :
						   entryCheck(im, b + off);
		if (r == LFS_CHECK_OK) {
			if (out)
				memcpy(out + *len, b + off, n);
			*len += n;
		} else if (first == LFS_CHECK_OK) {
			first = r;
		}
		if (overrun)
			break;
		off += n;
	}
	return first;
}

// Plan the block that replaces the pair's current half: its sound entries, and no tail if what follows is gone.
static void planBlock(const LfscImage &im, const uint32_t pair[2],
		      uint32_t current, bool truncate, LfsRepair *repair)
{
	if (!repair || im.blockSize > sizeof repair->data)
		return;
	const uint8_t *b = im.block(current);
	uint8_t *d = repair->data;
	uint32_t len;
	memset(d, 0xFF, sizeof repair->data);
	(void)keepEntries(im, b, d, &len);
	wr32(d, rd32(b) + 1u);
	wr32(d + 4,
	     (len + 4u) | (truncate ? 0u : rd32(b + 4) & LFSC_CONTINUES));
	if (!truncate)
		memcpy(d + 8, b + 8, 8);
	wr32(d + len, crc32Raw(d, len));
	repair->block = pair[0] == current ? pair[1] : pair[0];
}

static bool superblockOk(const LfscImage &im, const uint8_t *b,
			 uint32_t root[2])
{
	const uint8_t *e = b + LFSC_HDR;
	const uint32_t size = rd32(b + 4) & ~LFSC_CONTINUES;
	if (size < LFSC_HDR + 4u + 20u + 8u + 4u ||
	    e[0] != LFSC_TYPE_SUPERBLOCK || e[1] < 20u || e[3] != 8u ||
	    LFSC_HDR + 4u + e[1] + e[2] + e[3] + 4u > size ||
	    memcmp(e + 4 + e[1] + e[2], "littlefs", 8) != 0 ||
	    rd32(e + 12) != im.blockSize || rd32(e + 16) != im.blockCount)
		return false;
	root[0] = rd32(e + 4);
	root[1] = rd32(e + 8);
	return true;
}

LfsCheckResult lfsCheckImage(const uint8_t *image, uint32_t blockSize,
			     uint32_t blockCount, LfsRepair *repair)
{
	if (repair)
		repair->block = LFS_CHECK_NO_BLOCK;
	// 64: room for the superblock
	if (!image || blockSize < 64u || blockCount < 2u ||
	    blockCount > LFSC_MAX_BLOCKS)
		return LFS_CHECK_NO_SUPERBLOCK;
	const LfscImage im = { image, blockSize, blockCount };
	uint32_t seen[LFSC_MAX_BLOCKS / 32u];
	memset(seen, 0, sizeof seen);

	uint32_t pair[2] = { 0, 1 }, root[2];
	int32_t cur = pickBlock(im, pair);
	if (cur < 0 || !superblockOk(im, im.block((uint32_t)cur), root))
		return LFS_CHECK_NO_SUPERBLOCK;
	if (pickBlock(im, root) < 0)
		return LFS_CHECK_BAD_DIR;
	seen[0] = 3u;
	for (bool superblock = true;; superblock = false) {
		const uint8_t *b = im.block((uint32_t)cur);
		if (!superblock) {
			uint32_t len;
			const LfsCheckResult r =
				keepEntries(im, b, nullptr, &len);
			if (r != LFS_CHECK_OK) {
				planBlock(im, pair, (uint32_t)cur, false,
					  repair);
				return r;
			}
		}
		const uint32_t next[2] = { rd32(b + 8), rd32(b + 12) };
		const bool ends = next[0] == LFSC_NULL || next[1] == LFSC_NULL;
		if (ends && !(rd32(b + 4) & LFSC_CONTINUES))
			break;
		const int32_t pick = ends ? -1 : pickBlock(im, next);
		bool sound = pick >= 0;
		// a pair visited twice is a loop the library would walk forever
		for (int i = 0; sound && i < 2; i++) {
			uint32_t *w = &seen[next[i] >> 5];
			const uint32_t bit = 1u << (next[i] & 31u);
			sound = !(*w & bit);
			*w |= bit;
		}
		if (!sound) {
			// without the superblock's tail there is no root directory to keep
			if (!superblock)
				planBlock(im, pair, (uint32_t)cur, true,
					  repair);
			return LFS_CHECK_BAD_DIR;
		}
		pair[0] = next[0];
		pair[1] = next[1];
		cur = pick;
	}
	// a root directory outside the list would have its blocks handed out as free ones
	if (!((seen[root[0] >> 5] >> (root[0] & 31u)) & 1u) &&
	    !((seen[root[1] >> 5] >> (root[1] & 31u)) & 1u))
		return LFS_CHECK_BAD_DIR;
	return LFS_CHECK_OK;
}
