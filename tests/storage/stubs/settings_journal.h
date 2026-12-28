// Host-test stand-in for OpenPuck/settings_journal.h: no journal, every file lives in LittleFS.
#pragma once
#include "../../../OpenPuck/settings_journal.h" // the caps and declarations
inline bool sjWrite(const char *, const uint8_t *, size_t) { return false; }
inline int sjRead(const char *, uint8_t *, size_t) { return -1; }
inline void sjKeepBackup(const char *, const uint8_t *, size_t) {}
