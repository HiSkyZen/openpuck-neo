# Settings storage: LittleFS and the settings journal

Settings live in the nRF52 internal LittleFS (`storage.cpp`: write to a temporary file, read back, verify,
rename). That is safe but slow: a LittleFS save writes the core's 4 KB flash cache page back about six times,
each an ~85 ms erase + program with the CPU stopped. A ~700 ms stop during play dropped the controller link
(it showed up as a "usbtx" loop stall). Two pieces fix that.

## The settings journal (`settings_journal.{h,cpp}`)

Every file the puck rewrites during play is journaled:

- the panel settings: `cfg.bin` (its append-only tail includes `persistGuard`, recording why the lockout guard last turned "Remember last mode" off), `profset.bin`, `btnmap.bin`, `binds.bin`, `binds1.bin`, `binds2.bin`, `imptone.bin` (the impulse trigger tones), the
  Lizard maps `lizard_map.bin`, `lizard_map2.bin`, `lizard_map3.bin`, and `swprocfg.bin`;
- the pairings `bonds.bin` (Steam's pairing, the panel's USB pairing and slot moves), the Switch 2 Bluetooth
  pairings `jc2_bonds.bin`, `ns2p_bond.bin`, `ns2g_bond.bin`, and the detected host `host.bin`;
- what a console writes: the Switch's motion calibration `swimucal0..3.bin`, the Elite Series 2 on-controller
  profiles `elite2.bin` (Xbox Accessories app), and the PS5 auth capture `p5cap.bin` (mode 13).

Every loader reads them through `storageReadFile` and every writer goes through `storageWriteFile`;
`tests/settings_journal` fails on any source that opens LittleFS itself (outside `storage.cpp` and the recovery
build's boot-time reset tag).

- **Where:** two banks of 16 KB (four 4 KB pages each) at `0x88000..0x8FFFF`, between the RF channel journal
  (`0x86000..0x87FFF`) and the WebUSB update staging area, which starts at `0x90000` (the staged-image cap is
  368 KB, `FWUP_MAX_IMG`; the application stays below the RF journal). Bank header magic `SRJ3` (journal v3).
- **How:** a save diffs the new file against the last saved copy and appends only the changed bytes as a record
  (`FULL`, `PATCH` or `BASE`), CRC word programmed last so a torn record simply ends the log. Programming words
  into erased flash takes microseconds and needs no erase; a linked save measured under 40 ms on the puck, with
  no link drop.
- **Compaction:** when the active bank fills, the current images are written as `FULL` records into the other
  bank, its header goes in last, and the old bank is erased in the background with 2 ms partial erases paced by
  the loop. A full snapshot is ~11.5 KB at most (each binds blob is 1436 B, each Lizard map 771 B), checked by a
  `static_assert`, which leaves room for a few hundred edits between compactions. Each writer asserts its file
  fits its journal slot (`SJ_CAP_*`).

## When the journal is used (the TRIM-like part)

- **Controller linked:** saves go to the journal, so the controller keeps being polled.
- **No controller linked:** saves go straight to LittleFS (a CPU stop costs nothing then), and the journal is
  written back to LittleFS and its spare bank erased right away. This idle write-back is what keeps LittleFS the
  base copy, so a downgrade to firmware without the journal still finds current settings.
- **Before a firmware update or UF2 entry** (WebUSB ops `0x0B`, `0x0C`, `0x23`): the journal is written back
  and left empty except for the kept copy of the pairings below (`sjPrepareUpdate`).
- **Factory erase:** every journal record is dropped (`sjErase`), before LittleFS is reformatted, so power lost
  in between never leaves old records to replay over a fresh filesystem.
- **Upgrade from journal v2** (`SRJ2`, two banks of two pages, the first six files) or **v1** (one page,
  cfg/profset only): it is replayed into LittleFS and wiped at boot.
- **Downgrade:** the update prep above leaves LittleFS holding everything, so older firmware (which does not
  know `SRJ3`) finds current settings; it erases the window's first half as an unknown journal.

Files without a journal record read from LittleFS, so settings from older firmware load unchanged.

## A damaged filesystem (`lfs_check.{h,cpp}`, `storageBegin`)

The core erases and reprograms a whole 4 KB flash page for every LittleFS flush. Power lost in the middle blanks up to
32 blocks (128 B each) at once, in files and directories that had nothing to do with the save. LittleFS v1 asserts on
such an image, which on the board is a hang, so `storageBegin` walks it before anything mounts it:

- **What is checked:** the superblock, every directory block (CRC, tail thread, entries) and every pointer in each
  file's block chain. A sound image costs a few milliseconds of reading and no write.
- **Repair:** one directory block is rewritten per step, without the entries whose file cannot be walked (or cutting
  the directory off before a pair that cannot be read). The new block goes into the older half of its pair, so
  power lost during the repair leaves the previous state and the next boot starts again. At most 16 steps
  (~130 ms each) run per boot.
- **Not repairable:** without a superblock or root directory nothing can be found any more. Only then is the filesystem
  erased and initialized (`storageState` 4). If the flash does not take a repair, the puck boots on defaults
  with storage unavailable (`storageState` 0): USB, the panel and the bootloader command still work.
- **Not detected:** blanked bytes in a file's data. LittleFS has no checksum for them; they cannot hang it, and each
  loader validates what it reads.

A dropped file costs what it held, unless the journal has a newer record of it:

| File | After it is lost |
|---|---|
| `bonds.bin`, `jc2_bonds.bin`, `ns2p_bond.bin`, `ns2g_bond.bin` | restored from the kept copy (below) |
| `cfg.bin` | panel settings and mode back to defaults |
| `btnmap.bin` | rebuilt from the older fields in `cfg.bin` |
| `binds1.bin`, `binds2.bin` | copied from profile 1 |
| `binds.bin`, `profset.bin`, `imptone.bin`, `lizard_map*.bin`, `swprocfg.bin` | defaults |
| `host.bin`, `swimucal*.bin`, `elite2.bin`, `p5cap.bin` | defaults until the host writes or is detected again |

**The kept copy of the pairings:** each `bonds.bin`, `jc2_bonds.bin`, `ns2p_bond.bin`, and `ns2g_bond.bin` that reaches
LittleFS is also left in the journal, as a `FULL` record followed by a `BASE` record. Firmware that does not know the
copy reads that as "LittleFS holds this file" and ignores it. `loadBonds` and `ns2BondLoad` use it when the file is
missing, empty, torn, fails its CRC (`ns2_bonds.cpp`), or is not a valid pairing file, or when storage is unavailable,
and save it back. A factory erase drops it with the rest of the journal.

## Flash write-back that yields (`flash_yield.cpp`)

Anything still written to LittleFS goes through `flash_nrf5x_write` / `flash_nrf5x_flush`, which the build wraps
(`-Wl,--wrap`, see the Makefile) so the controller poll runs between page write-backs instead of stopping for the
whole save. The loop's stall report names the slowest stage, and a settings save has its own stage ("save"), so a
save-time stall is no longer mistaken for a USB send stall. The configurator logs those save-stage stalls at
info level (see [PANEL.md](PANEL.md)).

Tests: `tests/settings_journal`, `tests/storage`, `tests/lfs_check`, `tests/loop_tasks`, and `tests/storage_power_loss`,
which runs the real LittleFS on a model of the flash and cuts power at every step of a save and of a repair.
