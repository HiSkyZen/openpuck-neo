"""Power loss while the settings are written, against the core's own littlefs (littlefs/, version 1.6 as shipped with
the Adafruit nRF52 core 1.7.0, BSD-3-Clause, unmodified).

storage.cpp, lfs_check.cpp, settings_journal.cpp and bonds.cpp run on a model of the flash and of the core's one-page
write cache. Covered: every state a finished page write leaves (nothing may be repaired), every block and every page
suffix erased, power lost at each step of a save and of the repairing boot, random damage, and flash that takes no
write. LittleFS asserts are live, so a boot or save that would hang the board aborts the test.
"""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import os, subprocess, tempfile

r = Path(__file__).resolve().parents[2]
here = Path(__file__).resolve().parent
src = r / 'OpenPuck'
flags = ['-O2', '-fsanitize=address,undefined', '-I' + str(here)]
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    # the flash window becomes the model's array; addresses are host pointers
    storage = (src / 'storage.cpp').read_text()
    assert storage.count('0xED000') == 1
    busy = 'static volatile bool s_writing;'
    assert storage.count(busy) == 1
    (td / 'storage.cpp').write_text(storage.replace('0xED000', '(uintptr_t)testFlash').replace(busy, busy[7:]))
    (td / 'flash').mkdir()
    (td / 'flash/flash_nrf5x.h').write_text('''#pragma once
#include <stdint.h>
extern uint32_t testFlash[];
bool flash_nrf5x_erase(uintptr_t at);
int flash_nrf5x_write(uintptr_t at, const void *src, uint32_t len);
void flash_nrf5x_flush();
''')
    (td / 'fault_diag.h').write_text('''#pragma once
inline void uartPrintf(const char *, ...) {}
inline void faultDiagFlashProgress() {}
''')
    objs = []
    # -fexceptions: a simulated power loss unwinds through the library
    for c in ('lfs.c', 'lfs_util.c'):
        objs.append(str(td / (c + '.o')))
        subprocess.run(['gcc', '-std=gnu99', '-fexceptions', '-c', *flags, str(here / 'littlefs' / c), '-o', objs[-1]],
                       check=True)
    subprocess.run(['g++', '-std=c++14', '-Wall', '-Wextra', '-Werror', '-Wno-class-memaccess', '-DSJ_HOST_TEST',
                    '-I' + str(td), *flags, '-I' + str(src), str(here / 'test.cpp'), str(td / 'storage.cpp'),
                    *[str(src / f) for f in ('lfs_check.cpp', 'settings_journal.cpp', 'bonds.cpp')], *objs,
                    '-o', str(td / 't')], check=True)
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        # the parts are independent: 0 sound states, 1 blanked blocks and pages, 2 the rest, 3.. one cut save each
        out = list(pool.map(lambda n: subprocess.run([str(td / 't'), str(n)], check=True, stdout=subprocess.PIPE, text=True,
                                                     env={'ASAN_OPTIONS': 'detect_leaks=0'}).stdout, range(15)))
print('Settings power loss: ' + ', '.join(out[:3]) + ', ' + str(len(out) - 3) + ' saves cut at every step passed')
