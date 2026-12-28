// ns2_bonds.cpp -- see ns2_bonds.h
#include "ns2_bonds.h"
#include "config.h"
#include "settings_journal.h"
#include "src/libjoycon2/jc2_ll.h"
#include "storage.h"
#include <string.h>

// the record as every build so far wrote it; this one appends a crc32, which older firmware ignores
#define NS2_BOND_LEN 48u
#define NS2_BOND_FILE_LEN (NS2_BOND_LEN + 4u)
static_assert(sizeof(jc2_bond_t) == NS2_BOND_LEN, "bond file layout");
static_assert(NS2_BOND_FILE_LEN == SJ_CAP_NS2BOND, "journal slot");

static const struct {
	const char *path, *tmp;
} FILES[NS2_BOND_KINDS] = {
	{ "/jc2_bonds.bin", "/jc2.tmp" },
	{ "/ns2p_bond.bin", "/ns2p.tmp" },
	{ "/ns2g_bond.bin", "/ns2g.tmp" },
};

// what the files hold, read once: the panel asks in every mode, and the wake chord on every report
enum : uint8_t { UNREAD = 0, NONE, SAVED };
static uint8_t s_state[NS2_BOND_KINDS];
static jc2_bond_t s_bond[NS2_BOND_KINDS];

static uint32_t crc32(const uint8_t *p, size_t n)
{
	uint32_t c = ~0u;
	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
	}
	return ~c;
}

uint8_t ns2BondKindForMode(uint8_t mode)
{
	return mode == MODE_SW_JC2	? NS2_BOND_JOYCON :
	       mode == MODE_SW_PRO2_BLE ? NS2_BOND_PRO2 :
	       mode == MODE_NSO_GC_BLE	? NS2_BOND_GC :
					  NS2_BOND_KINDS;
}

bool ns2BondValid(const jc2_bond_t *b)
{
	return b->magic == JC2_BOND_MAGIC && b->has_host <= 1u &&
	       b->has_ltk[0] <= 1u && b->has_ltk[1] <= 1u;
}

bool ns2BondPaired(const jc2_bond_t *b)
{
	return ns2BondValid(b) && b->has_host &&
	       (b->has_ltk[0] || b->has_ltk[1]);
}

static bool parse(const uint8_t *d, int n, jc2_bond_t *out)
{
	if (n != (int)NS2_BOND_LEN && n != (int)NS2_BOND_FILE_LEN)
		return false;
	if (n == (int)NS2_BOND_FILE_LEN) {
		uint32_t c;
		memcpy(&c, d + NS2_BOND_LEN, 4);
		if (c != crc32(d, NS2_BOND_LEN))
			return false;
	}
	jc2_bond_t b;
	memcpy(&b, d, sizeof b);
	if (!ns2BondValid(&b))
		return false;
	*out = b;
	return true;
}

static bool writeFile(uint8_t kind, const jc2_bond_t *bond)
{
	uint8_t d[NS2_BOND_FILE_LEN];
	memcpy(d, bond, NS2_BOND_LEN);
	const uint32_t c = crc32(d, NS2_BOND_LEN);
	memcpy(d + NS2_BOND_LEN, &c, 4);
	return storageWriteFile(FILES[kind].path, FILES[kind].tmp, d, sizeof d);
}

static bool readFile(uint8_t kind, jc2_bond_t *out)
{
	const char *path = FILES[kind].path;
	uint8_t d[NS2_BOND_FILE_LEN];
	int n = storageReadFile(path, d, sizeof d);
	if (parse(d, n, out)) {
		// a file from before the copies existed gets its copy here
		sjKeepBackup(path, d, (size_t)n);
		return true;
	}
	n = sjReadBackup(path, d, sizeof d);
	if (!parse(d, n, out))
		return false;
	(void)writeFile(kind, out);
	return true;
}

bool ns2BondLoad(uint8_t kind, jc2_bond_t *out)
{
	if (kind >= NS2_BOND_KINDS)
		return false;
	if (s_state[kind] == UNREAD)
		s_state[kind] = readFile(kind, &s_bond[kind]) ? SAVED : NONE;
	if (s_state[kind] != SAVED)
		return false;
	*out = s_bond[kind];
	return true;
}

bool ns2BondSave(uint8_t kind, const jc2_bond_t *bond)
{
	if (kind >= NS2_BOND_KINDS || !ns2BondValid(bond))
		return false;
	if (!writeFile(kind, bond))
		return false;
	s_bond[kind] = *bond;
	s_state[kind] = SAVED;
	return true;
}

void ns2BondForgetCache()
{
	memset(s_state, UNREAD, sizeof s_state);
}

void ns2BondBaseMac(uint8_t kind, uint8_t mac[6])
{
	jc2_ll_read_device_mac(mac);
	// each kind its own address: a console must not take the Pro Controller 2 for the Joy-Con it may also know
	mac[1] ^= (uint8_t)(0x5Au * kind);
	mac[2] ^= (uint8_t)(0x27u * kind);
}
