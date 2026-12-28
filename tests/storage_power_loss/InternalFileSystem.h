// The Adafruit core's InternalFS and File on the real littlefs, over the flash model in test.cpp.
#pragma once
#include "Adafruit_LittleFS.h"
class InternalFileSystem : public Adafruit_LittleFS {
    public:
	bool begin();
};
extern InternalFileSystem InternalFS;
