# Settings storage: LittleFS and the settings journal

Settings live in the nRF52 internal LittleFS (`storage.cpp`: write to a temporary file, read back, verify,
rename). That is safe but slow: a LittleFS save writes the core's 4 KB flash cache page back about six times,
each an ~85 ms erase + program with the CPU stopped. A ~700 ms stop during play dropped the controller link
(it showed up as a "usbtx" loop stall). Two pieces fix that.

## The settings journal (`settings_journal.{h,cpp}`)

`cfg.bin`, `profset.bin`, `btnmap.bin`, `binds.bin`, `binds1.bin` and `binds2.bin` are journaled.

- **Where:** two banks of 8 KB (two 4 KB pages each) at `0x88000..0x8BFFF`, between the RF channel journal
  (`0x86000..0x87FFF`) and the WebUSB update staging area. Bank header magic `SRJ2` (journal v2).
- **How:** a save diffs the new file against the last saved copy and appends only the changed bytes as a record
  (`FULL`, `PATCH` or `BASE`), CRC word programmed last so a torn record simply ends the log. Programming words
  into erased flash takes microseconds and needs no erase; a linked save measured under 40 ms on the puck, with
  no link drop.
- **Compaction:** when the active bank fills, the current images are written as `FULL` records into the other
  bank, its header goes in last, and the old bank is erased in the background with 2 ms partial erases paced by
  the loop. A full snapshot is ~6.5 KB at most (each binds blob is 1436 B), checked by a `static_assert`, which
  leaves room for about a hundred edits between compactions.

## When the journal is used (the TRIM-like part)

- **Controller linked:** saves go to the journal, so the controller keeps being polled.
- **No controller linked:** saves go straight to LittleFS (a CPU stop costs nothing then), and the journal is
  written back to LittleFS and its spare bank erased right away. This idle write-back is what keeps LittleFS the
  base copy, so a downgrade to firmware without the journal still finds current settings.
- **Before a firmware update or UF2 entry** (WebUSB ops `0x0B`, `0x0C`, `0x23`): the journal is written back
  and left empty and erased (`sjPrepareUpdate`).
- **Factory erase:** every journal record is dropped (`sjErase`).
- **Upgrade from journal v1** (one page, cfg/profset only): it is replayed into LittleFS and wiped at boot.

Files without a journal record read from LittleFS, so settings from older firmware load unchanged.

## Flash write-back that yields (`flash_yield.cpp`)

Anything still written to LittleFS goes through `flash_nrf5x_write` / `flash_nrf5x_flush`, which the build wraps
(`-Wl,--wrap`, see the Makefile) so the controller poll runs between page write-backs instead of stopping for the
whole save. The loop's stall report names the slowest stage, and a settings save has its own stage ("save"), so a
save-time stall is no longer mistaken for a USB send stall. The configurator logs those save-stage stalls at
info level (see [PANEL.md](PANEL.md)).

Tests: `tests/settings_journal`, `tests/storage`, `tests/loop_tasks`.
