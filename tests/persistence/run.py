"""Settings persistence across the Nintendo-modes upgrade (plan v2.2 section 4, tests/persistence).

Compiles the REAL profset.cpp and binds.cpp against the real headers and pins:

  - profset.bin: a 7-kind file (the layout before the GameCube kind) loads losslessly into the 8-kind table;
    kind 7 (PS_GC) starts at its defaults; the Switch 2 kind's digital ZL / ZR (PSF_DT_CLICK / PSF_DT_PCT)
    survive; the reserialized file is PROFSET_FILE_BYTES and fits SJ_CAP_PROFSET;
  - binds.bin: v4 (5 tables) and v5 (6 tables) blobs load losslessly into v6 (7 tables, BINDS_GC = 6 empty);
    a GameCube rule round-trips through v6; BINDS_BLOB_BYTES fits SJ_CAP_BINDS;
  - the journal's worst-case full snapshot (every kFiles cap as one FULL record) fits a 16 KiB bank with the
    2 KiB patch margin, computed from settings_journal.cpp / settings_journal.h as they stand;
  - btnmap.bin v7 = 564 bytes <= SJ_CAP_BTNMAP (btnmap.cpp static_asserts it; v1..v6 -> v7 is replayed by
    tests/button_profiles);
  - the panel's 8 language tables carry the Switch 2 / GameCube profile strings.

  python3 tests/persistence/run.py
"""

from pathlib import Path
import json, re, subprocess, tempfile

r = Path(__file__).resolve().parents[2]
O = r / 'OpenPuck'

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "binds.h"
#include "profset.h"
#include "settings_journal.h"

static_assert(PS_KINDS == 8 && PS_GC == 7 && PS_JC2 == 5, "profset kinds");
static_assert(PROFSET_FILE_BYTES <= SJ_CAP_PROFSET, "profset.bin fits its journal slot");
static_assert(BINDS_TYPES == 7 && BINDS_GC == 6 && BINDS_VERSION == 6, "binds tables");
static_assert(BINDS_BLOB_BYTES == 1692 && BINDS_BLOB_BYTES <= SJ_CAP_BINDS && SJ_CAP_BINDS == 1696, "binds.bin size");
static_assert(SJ_CAP_BTNMAP == 640, "btnmap.bin journal slot");

static uint16_t sum16(const uint8_t *b, size_t n){ uint16_t s = 0; for(size_t i = 0; i < n; i++) s = (uint16_t)(s + b[i]); return s; }

static ProfSetRec orig[PS_KINDS][PS_PROFILES], back[PS_KINDS][PS_PROFILES];

static void profsetTest()
{
	for (uint8_t k = 0; k < PS_KINDS; k++)
		for (uint8_t p = 0; p < PS_PROFILES; p++) {
			profsetDefaults(k, &orig[k][p]);
			orig[k][p].v[PSF_DZ_L] = (uint8_t)(3 + p);
			orig[k][p].v[PSF_DZ_R] = (uint8_t)(4 + k % 3);
			profsetSanitize(k, &orig[k][p]);
		}
	// the Switch 2 kind's digital ZL / ZR, as a user set them
	orig[PS_JC2][1].v[PSF_DT_CLICK] = 0;
	orig[PS_JC2][1].v[PSF_DT_PCT] = 33;
	profsetSanitize(PS_JC2, &orig[PS_JC2][1]);
	assert(orig[PS_JC2][1].v[PSF_DT_PCT] == 33 && orig[PS_JC2][1].v[PSF_DT_CLICK] == 0);

	// the file firmware before the GameCube kind wrote: 7 kinds
	const uint8_t kinds = PS_KINDS - 1;
	static uint8_t old[4 + (PS_KINDS - 1) * PS_PROFILES * PSF_COUNT + 2];
	uint8_t *q = old;
	*q++ = PROFSET_MAGIC; *q++ = PROFSET_VERSION; *q++ = kinds; *q++ = PSF_COUNT;
	for (int k = 0; k < kinds; k++)
		for (int p = 0; p < PS_PROFILES; p++) { memcpy(q, orig[k][p].v, PSF_COUNT); q += PSF_COUNT; }
	const uint16_t s = sum16(old, (size_t)(q - old));
	*q++ = (uint8_t)s; *q++ = (uint8_t)(s >> 8);
	assert((size_t)(q - old) == sizeof old);
	uint8_t fields = 0;
	assert(profsetLoad(back, old, sizeof old, &fields) && fields == PSF_COUNT);
	for (int k = 0; k < kinds; k++)
		for (int p = 0; p < PS_PROFILES; p++)
			assert(memcmp(back[k][p].v, orig[k][p].v, PSF_COUNT) == 0);
	for (int p = 0; p < PS_PROFILES; p++) {
		ProfSetRec d; profsetDefaults(PS_GC, &d); profsetSanitize(PS_GC, &d);
		assert(memcmp(back[PS_GC][p].v, d.v, PSF_COUNT) == 0);
	}
	assert(back[PS_JC2][1].v[PSF_DT_PCT] == 33 && back[PS_JC2][1].v[PSF_DT_CLICK] == 0);
	// written back as the 8-kind file, which reads back the same
	static uint8_t now[PROFSET_FILE_BYTES];
	assert(profsetSerialize(back, now, sizeof now) == PROFSET_FILE_BYTES && now[2] == PS_KINDS);
	static ProfSetRec again[PS_KINDS][PS_PROFILES];
	assert(profsetLoad(again, now, sizeof now, nullptr));
	assert(memcmp(again, back, sizeof back) == 0);
	puts("persistence: profset 7 -> 8 kinds lossless");
}

// a blob of an older version: drop rule tables [from, BINDS_TYPES) of a v6 blob whose dropped tables are empty
static size_t olderBinds(const uint8_t *v6, uint8_t version, int tables, uint8_t *out)
{
	const size_t ruleBytes = BINDS_RULES * BINDS_RULE_BYTES;
	const size_t keep = (size_t)tables * ruleBytes, drop = (size_t)(BINDS_TYPES - tables) * ruleBytes;
	const size_t pay = BINDS_PAYLOAD_BYTES - drop;
	out[0] = BINDS_MAGIC; out[1] = version; out[2] = (uint8_t)pay; out[3] = (uint8_t)(pay >> 8);
	memcpy(out + 4, v6 + 4, keep);
	memcpy(out + 4 + keep, v6 + 4 + keep + drop, BINDS_TAIL_BYTES);
	const uint16_t s = sum16(out + 4, pay);
	out[4 + pay] = (uint8_t)s; out[5 + pay] = (uint8_t)(s >> 8);
	return 4 + pay + 2;
}

static void bindsTest()
{
	static BindsCfg c, d;
	bindsInitDefaults(c);
	for (uint8_t t = 0; t < BINDS_GC; t++) {
		assert(bindsSetAction(c, t, RS_L4, BA_KEY, (uint8_t)(0x04 + t), 0));
		assert(bindsSetAction(c, t, RS_R5, BA_COMBO, 0, TB_A | TB_B));
	}
	MacroStep st[2] = {{TB_A, 40}, {TB_B, 60}};
	assert(bindsSetMacro(c, 1, st, 2));
	static uint8_t v6[BINDS_BLOB_BYTES], old[BINDS_BLOB_BYTES];
	assert(bindsSerialize(c, v6, sizeof v6) == BINDS_BLOB_BYTES && v6[1] == BINDS_VERSION);

	// v5: the Xbox Series X table, no GameCube one
	size_t n = olderBinds(v6, BINDS_VERSION_V5, BINDS_GC, old);
	assert(n == BINDS_BLOB_BYTES_V5);
	bindsInitDefaults(d);
	assert(bindsDeserialize(d, old, n));
	static uint8_t re[BINDS_BLOB_BYTES];
	assert(bindsSerialize(d, re, sizeof re) == BINDS_BLOB_BYTES && memcmp(re, v6, sizeof v6) == 0);

	// v4: neither (its Xbox Series X table must be empty in the source)
	static BindsCfg c4; c4 = c;
	for (int k = 0; k < BINDS_RULES; k++) c4.rule[BINDS_GC - 1][k] = c.rule[BINDS_GC][k];
	static uint8_t v6b[BINDS_BLOB_BYTES];
	assert(bindsSerialize(c4, v6b, sizeof v6b) == BINDS_BLOB_BYTES);
	n = olderBinds(v6b, BINDS_VERSION_V4, BINDS_GC - 1, old);
	assert(n == BINDS_BLOB_BYTES_V4);
	bindsInitDefaults(d);
	assert(bindsDeserialize(d, old, n));
	assert(bindsSerialize(d, re, sizeof re) == BINDS_BLOB_BYTES && memcmp(re, v6b, sizeof v6b) == 0);

	// the GameCube table round-trips in v6
	assert(bindsSetAction(c, BINDS_GC, RS_QAM, BA_COMBO, 0, TB_X));
	assert(bindsSerialize(c, v6, sizeof v6) == BINDS_BLOB_BYTES);
	bindsInitDefaults(d);
	assert(bindsDeserialize(d, v6, sizeof v6));
	const BindRule *g = bindsFind(d, BINDS_GC, RS_QAM);
	assert(g && g->act.type == BA_COMBO);
	puts("persistence: binds v4 / v5 -> v6 lossless, GameCube table round-trips");
}

int main()
{
	profsetTest();
	bindsTest();
	return 0;
}
'''


def journal():
    h = (O / 'settings_journal.h').read_text()
    cap = {m.group(1): int(m.group(2)) for m in re.finditer(r'#define (SJ_CAP_\w+) (\d+)u?', h)}
    src = (O / 'settings_journal.cpp').read_text()
    files = re.findall(r'\{ "(/[\w.]+)", (SJ_CAP_\w+) \}', src)
    snap = sum(3 * 4 + (cap[c] + 3) // 4 * 4 for _, c in files)
    bank = 16 * 1024
    assert cap['SJ_CAP_BTNMAP'] == 640 and cap['SJ_CAP_BINDS'] == 1696 and cap['SJ_CAP_PROFSET'] == 1792, cap
    assert snap <= bank - 2048, (snap, bank)
    print(f'persistence: journal worst-case snapshot {snap} B <= {bank - 2048} B ({len(files)} files)')
    bm = (O / 'btnmap.cpp').read_text()
    assert re.search(r'static_assert\(BM_LEN_V6 == 485 && BM_LEN == 564', bm)
    assert re.search(r'static_assert\(BM_LEN <= SJ_CAP_BTNMAP', bm)


def panel():
    keys = ['Switch 2', 'GameCube', 'Pro Controller 2', 'Native GL / GR', 'USB audio', 'L / R click at']
    for lang in ('en', 'ko', 'ja', 'zh-Hans', 'es', 'de', 'fr', 'pt-BR'):
        s = (r / 'panel' / f'i18n-{lang}.js').read_text(encoding='utf-8')
        table = json.loads(re.fullmatch(r'\s*export const \w+ = (\{.*\});\s*', s, re.S).group(1))
        missing = [k for k in keys if not table.get(k)]
        assert not missing, (lang, missing)
    print('persistence: 8 panel languages carry the Switch 2 / GameCube profile strings')


def main():
    journal()
    panel()
    with tempfile.TemporaryDirectory() as td:
        p = Path(td) / 'test.cpp'
        p.write_text(test)
        subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Wno-unused', '-fsanitize=address,undefined',
                        '-I' + str(O), str(p), str(O / 'profset.cpp'), str(O / 'binds.cpp'),
                        str(O / 'host_detect.cpp'), str(O / 'pressure.cpp'), str(O / 'remap.cpp'),
                        '-o', td + '/test'], check=True)
        subprocess.run([td + '/test'], check=True, env={'ASAN_OPTIONS': 'detect_leaks=0'})


if __name__ == '__main__':
    main()
