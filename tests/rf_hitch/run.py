# tests/rf_hitch/run.py -- host test for the hitch-aware channel policy (PR #332 port).
#
# Compiles the real firmware sources -- hitch_policy.cpp and link_stats.cpp as-is, plus the
# sole-controller feeding gate sliced out of rf_link.cpp -- and checks:
#   - the 40 ms hitch threshold (36 ms is not a hitch, 40 ms is),
#   - the Poisson bounds: a mildly hitchy channel is NOT "clearly half of" a clean one (no
#     move), a clearly bad one is (move to the clean channel),
#   - weak signal (-82 dBm average) leaves the channel alone,
#   - the ripps recovery-channel mask: hop targets stay inside the user-selected set,
#   - the sole-controller feeding gate sliced out of rf_link.cpp (two controllers => suspended;
#     another slot's retry poll never feeds; a handoff/group move in flight suspends),
#   - an external move that evicts a judged move arms the failed-move back-off, so the
#     departed channel is not re-picked (audit #2 finding 7(c)),
#   - the link_stats quality frame: stutters/freezes/worst gap/move log, golden digest.
from pathlib import Path
import subprocess, tempfile

r = Path(__file__).resolve().parents[2]
rf = (r/'OpenPuck/rf_link.cpp').read_text()

def cut(s, a, b):
	i = s.index(a)
	return s[i:s.index(b, i)]

# The rf_link.cpp hitch block up to hitchTask(): the policy instance + the two helpers the poll
# path calls. Everything else they touch is declared by the harness below.
slice_ = cut(rf, '// ---- hitch-aware channel moves', 'static void hitchTask()')

head = r'''#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "hitch_policy.h"
#include "link_stats.h"
#include "bonds.h"

// stand-ins for the rf_link.cpp file-scope state the sliced helpers read
enum { RF_CH_IDLE = 0 };
static uint8_t g_rfChHandoffState = RF_CH_IDLE;
static bool g_rfChGroupActive = false;
Slot g_slot[NSLOT];
unsigned long g_connReplyMs[NSLOT];
volatile uint8_t g_linkRssi[NSLOT] = { 0 };

''' + slice_ + r'''

// ---- golden-digest trace ----
static uint8_t tr_b[1024];
static int tr_n;
static void tr(int v)
{
	tr_b[tr_n++] = (uint8_t)v;
	assert(tr_n < (int)sizeof tr_b);
}
static uint64_t fnv(const uint8_t *p, int n)
{
	uint64_t h = 1469598103934665603ull;
	for (int i = 0; i < n; i++) {
		h ^= p[i];
		h *= 1099511628211ull;
	}
	return h;
}

// ---- policy scenarios ----
static uint32_t g_clk = 0;

// One simulated second at the 250 Hz poll rate; replies every 4 ms except one gap starting at
// gapAt ms into the second whose next fresh report lands gapMs after the last one.
static void feedSecond(HitchPolicy &hp, uint32_t t0, int8_t rssi, int gapAt,
		       int gapMs)
{
	for (int ms = 0; ms < 1000; ms += 4) {
		const bool replied =
			!(gapAt >= 0 && ms > gapAt && ms < gapAt + gapMs);
		hp.notePoll(t0 + (uint32_t)ms, replied,
			    replied ? rssi : (int8_t)0);
	}
}

// Drive `seconds` simulated seconds (tick once per second, like hitchTask); a hitch lands in
// every hitchEveryS-th second (0 = clean). Returns the last move target any tick asked for.
static uint8_t drive(HitchPolicy &hp, int seconds, int hitchEveryS,
		     int8_t rssi)
{
	uint8_t mv = 0;
	for (int s = 0; s < seconds; s++) {
		feedSecond(hp, g_clk, rssi,
			   (hitchEveryS > 0 && s % hitchEveryS == hitchEveryS - 1) ?
				   400 :
				   -1,
			   44);
		g_clk += 1000;
		const uint8_t t = hp.tick(g_clk);
		if (t)
			mv = t;
	}
	return mv;
}

static bool allow18_22(uint8_t ch)
{
	return ch == 18u || ch == 22u;
}
static bool allow18_only(uint8_t ch)
{
	return ch == 18u;
}

// One scripted link per call: hitchy 18, then a stay on clean 22, then back to 18 -- 50 s of
// quiet (to age the RSSI ring past its 60 s span when the signal is weak) and 20 s with fresh
// hitches. firstHitchEveryS shapes how bad 18 is; the mask decides where it may move.
static uint8_t poisson(int firstHitchEveryS, int8_t backRssi,
		       bool (*filter)(uint8_t), bool *weakOut = nullptr)
{
	HitchPolicy hp;
	HitchPolicy::setCandidateFilter(filter);
	hp.begin(18u, g_clk);
	hp.setBackstop(false); // firmware keeps its own total-failure recovery
	drive(hp, 100, firstHitchEveryS, -60);
	hp.externalMove(22u, g_clk);
	drive(hp, 120, 0, -60);
	hp.externalMove(18u, g_clk);
	drive(hp, 50, 0, backRssi);
	const uint8_t mv = drive(hp, 20, 6, backRssi);
	const bool weak = hp.weakSignal();
	if (weakOut)
		*weakOut = weak;
	tr(weak ? 1 : 0);
	HitchPolicy::setCandidateFilter(nullptr);
	return mv;
}

static void policyTests()
{
	// Poisson bounds: 4 hitches/min on 18 -- the clean 22's optimistic bound (2.5/min over
	// 120 s = 1.25) still tops half of 18's pessimistic bound, so no move. The mask leaves
	// no unmeasured channel to explore either.
	const uint8_t mild = poisson(25, -60, allow18_22);
	tr(mild);
	assert(mild == 0);

	// 10 hitches/min on 18: half of 18's pessimistic bound (3.8/min) now covers 22's
	// optimistic bound, so the move is beyond reasonable doubt.
	const uint8_t bad = poisson(10, -60, allow18_22);
	tr(bad);
	assert(bad == 22u);

	// Weak signal (-82 dBm for the whole second stay on 18): hitches follow range/fading,
	// which no channel fixes -- leave it alone even though 22 is known clean.
	bool weakFlag = false;
	const uint8_t weak = poisson(10, -82, allow18_22, &weakFlag);
	assert(weak == 0 && weakFlag);

	// A one-channel recovery set: 22 is known clean but masked out, and no unmeasured
	// channel is in the set, so the policy must stay put.
	const uint8_t masked = poisson(10, -60, allow18_only);
	tr(masked);
	assert(masked == 0);

	// The 40 ms perceptibility line: 36 ms between fresh reports is not a hitch, 40 ms is.
	{
		HitchPolicy hp;
		hp.begin(18u, g_clk);
		hp.setBackstop(false);
		feedSecond(hp, g_clk, -60, 400, 36);
		g_clk += 1000;
		hp.tick(g_clk);
		assert(hp.recentHitches() == 0);
		tr(0);
		feedSecond(hp, g_clk, -60, 400, 40);
		g_clk += 1000;
		hp.tick(g_clk);
		assert(hp.recentHitches() == 1);
		tr(1);
	}
}

// An external move that evicts a judged move must arm the policy's own back-off: without it
// the departed channel is never marked bad, this policy re-picks it ~10 s later, and the
// mover that evicted it cycles forever (audit #2 finding 7(c)).
static void evictedJudgeTest()
{
	HitchPolicy hp;
	HitchPolicy::setCandidateFilter(allow18_22);
	hp.begin(18u, g_clk);
	hp.setBackstop(false);
	drive(hp, 100, 10, -60); // 18 is clearly bad...
	hp.externalMove(22u, g_clk);
	drive(hp, 120, 0, -60); // ...and 22 is known clean
	hp.externalMove(18u, g_clk);
	const uint8_t ask = drive(hp, 20, 6, -60);
	assert(ask == 22u); // so the policy asks for 22
	tr(ask);
	hp.hopped(22u, g_clk, true); // the move lands: judging on 22 begins
	g_clk += 2000; // two quiet seconds on it...
	hp.externalMove(18u, g_clk); // ...then the average-delivery recovery evicts it mid-judging
	// Hitches resume on 18: with the failed-move terms armed, 22 is avoided (HP_FAILED_AVOID_MS)
	// and nothing may move during the cooldown -- the immediate re-pick must be refused, and the
	// mask leaves no other channel to wash the refusal out.
	const uint8_t rePick = drive(hp, 45, 6, -60);
	assert(rePick == 0);
	tr(rePick);
	HitchPolicy::setCandidateFilter(nullptr);
}

// ---- the sole-controller feeding gate (sliced from rf_link.cpp) ----
static void sliceTests()
{
	memset(g_slot, 0, sizeof g_slot);
	memset(g_connReplyMs, 0, sizeof g_connReplyMs);
	for (int i = 0; i < NSLOT; i++)
		g_linkRssi[i] = 0;
	g_hitch.begin(18u, 1000u);
	g_hitchReady = true;

	// nothing connected: a stray retry poll must not feed the policy
	hitchNotePoll(0, true, 2000);
	assert(!g_hitchFeeding);
	tr(0);

	// two live controllers: nobody is sole, the cohort recovery decides alone
	g_slot[0].used = g_slot[1].used = true;
	g_connReplyMs[0] = 1000;
	g_connReplyMs[1] = 1100;
	hitchNotePoll(0, true, 2000);
	assert(!g_hitchFeeding);
	tr(0);

	// one live controller: its polls feed; another slot's retry never does
	g_connReplyMs[0] = 0;
	hitchNotePoll(0, true, 2000);
	assert(!g_hitchFeeding);
	tr(0);
	hitchNotePoll(1, true, 2000);
	assert(g_hitchFeeding);
	tr(1);
	g_linkRssi[1] = 60;
	hitchNotePoll(1, true, 2044); // 44 ms without a fresh report => a hitch
	g_hitch.tick(3000u);
	assert(g_hitch.recentHitches() == 1);
	tr(1);

	// a handoff in flight suspends the policy, so the gap across it is not a hitch
	g_rfChHandoffState = RF_CH_IDLE + 1;
	hitchNotePoll(1, true, 3000);
	assert(!g_hitchFeeding);
	tr(0);
	g_rfChHandoffState = RF_CH_IDLE;
	hitchNotePoll(1, true, 3044);
	g_hitch.tick(4000u);
	assert(g_hitch.recentHitches() == 1);
	tr(1);

	// a cohort (group) move in flight suspends it the same way
	g_rfChGroupActive = true;
	hitchNotePoll(1, true, 4000);
	assert(!g_hitchFeeding);
	tr(0);
	g_rfChGroupActive = false;
	hitchNotePoll(1, true, 4044);
	g_hitch.tick(5000u);
	assert(g_hitch.recentHitches() == 1);
	tr(1);
}

// ---- the connection-quality readout (link_stats.cpp) ----
static void frameTests()
{
	LinkStatsPolicy pol;
	uint8_t f[LS_FRAME_LEN];

	memset(g_slot, 0, sizeof g_slot);
	memset(g_connReplyMs, 0, sizeof g_connReplyMs);
	for (int i = 0; i < NSLOT; i++)
		g_linkRssi[i] = 0;
	g_slot[0].used = true;
	g_connReplyMs[0] = 105000; // "up" at frame time
	g_linkRssi[0] = 60;
	linkStatsReset(1000u);

	// 104 s of 250 Hz polls with one 152 ms freeze at t=3000 (a stutter AND a freeze); the
	// two moves are logged at their real times so before/after keep their meaning
	for (uint32_t t = 1000u; t < 105000u; t += 4u) {
		linkStatsPoll(0, !(t > 3000u && t < 3150u), t);
		if (t == 40000u)
			linkStatsLogMove(18u, 22u, LS_CAUSE_HITCH, true,
					 40000u);
		if (t == 45000u)
			linkStatsLogMove(22u, 26u, LS_CAUSE_OTHER, true,
					 45000u);
		if ((t - 1000u) % 1000u == 996u)
			linkStatsTick(t + 4u);
	}
	assert(linkStatsRecentStutters() == 0); // the freeze left the 60 s window

	pol.channel = 22u;
	pol.flags = LSP_JUDGING | LSP_AUTO;
	pol.futile = 0;
	pol.recentHitches = 0;
	// the frame is refuse-to-build when the cap is too small
	assert(linkStatsBuildFrame(f, LS_FRAME_LEN - 1, 105000u, pol) == 0);
	assert(linkStatsBuildFrame(f, sizeof f, 105000u, pol) == LS_FRAME_LEN);

	assert(f[0] == 1); // version
	// slot 0: used|up, rssi 60, all 60 in-window seconds connected, window clean
	assert(f[9] == 3 && f[10] == 60 && f[11] == 60);
	assert(f[12] == 0 && f[14] == 0 && f[16] == 0); // window stutters/freezes/worst
	assert(f[18] == 0xE8 && f[19] == 0x03); // in-window delivery 1000 permille
	assert(f[20] == 1 && f[24] == 1); // total stutter/freeze count
	assert(f[28] == 104u && f[32] == 152u); // 104 connected seconds, worst gap 152 ms
	assert(f[109] == 2); // two logged moves, newest first
	// newest: 22 -> 26 (LS_CAUSE_OTHER, ok), one stutter in the minute before, none after
	assert(f[112] == 22u && f[113] == 26u && f[114] == (LS_CAUSE_OTHER | 0x80));
	assert(f[115] == 1 && f[117] == 44u); // before=1 over 44 connected seconds
	assert(f[118] == 0 && f[120] == 60u); // after=0 over 60 connected seconds
	// older: 18 -> 22 (LS_CAUSE_HITCH, ok), its after-minute cut short by the newer move
	assert(f[123] == 18u && f[124] == 22u && f[125] == (LS_CAUSE_HITCH | 0x80));
	assert(f[126] == 1 && f[129] == 0xFE && f[130] == 0xFF);
	for (size_t i = 0; i < LS_FRAME_LEN; i++)
		tr(f[i]);

	// the panel's Reset button: counters and the move log zero, liveness kept
	linkStatsReset(105000u);
	g_connReplyMs[0] = 105000; // 5 s stale by frame time => not "up" any more
	linkStatsTick(110000u);
	pol.channel = 18u;
	pol.flags = 0;
	assert(linkStatsBuildFrame(f, sizeof f, 110000u, pol) == LS_FRAME_LEN);
	assert(f[5] == 5); // 5 s since reset
	assert(f[9] == 1); // used, no longer up
	assert(f[109] == 0); // move log emptied
	assert(f[12] == 0 && f[20] == 0 && f[32] == 0); // zeroed counters
	for (size_t i = 0; i < LS_FRAME_LEN; i++)
		tr(f[i]);
}

int main()
{
	policyTests();
	evictedJudgeTest();
	sliceTests();
	frameTests();
	const uint64_t d = fnv(tr_b, tr_n);
	if (d != 0xc550d18677288f26ull) {
		printf("rf_hitch digest %016llx (expected %016llx)\n",
		       (unsigned long long)d, 0xc550d18677288f26ull);
		fflush(stdout);
	}
	assert(d == 0xc550d18677288f26ull);
	return 0;
}
'''

with tempfile.TemporaryDirectory() as td:
	p = Path(td)/'t.cpp'
	p.write_text(head)
	subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
			'-Wno-unused', '-fsanitize=address,undefined',
			str(p), str(r/'OpenPuck/hitch_policy.cpp'),
			str(r/'OpenPuck/link_stats.cpp'),
			'-I', str(r/'OpenPuck'), '-o', td+'/t'], check=True)
	subprocess.run([td+'/t'], check=True,
		       env={'ASAN_OPTIONS': 'detect_leaks=0'})
print('RF hitch: Poisson bounds, 40 ms trigger, sole-controller gate, mask filter, quality frame: passed')
