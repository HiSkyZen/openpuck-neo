#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
extern "C" {
#include "littlefs/lfs.h"
// lfs_util.h does not compile as C++ (restrict)
void lfs_crc(uint32_t *crc, const void *buffer, size_t size);
}
#define FILE_O_READ 0
#define FILE_O_WRITE 1
class Adafruit_LittleFS {
    public:
	lfs_t lfs;
	bool mounted;
	bool begin();
	bool format();
	bool remove(const char *p)
	{
		return lfs_remove(&lfs, p) == 0;
	}
	bool rename(const char *a, const char *b)
	{
		return lfs_rename(&lfs, a, b) == 0;
	}
};
namespace Adafruit_LittleFS_Namespace
{
class File {
	Adafruit_LittleFS &fs;
	lfs_file_t f;
	bool isOpen;

    public:
	File(Adafruit_LittleFS &fs_)
		: fs(fs_)
		, isOpen(false)
	{
	}
	bool open(const char *p, int mode)
	{
		struct lfs_info info;
		close();
		const int rc = lfs_stat(&fs.lfs, p, &info);
		if (rc != 0 && !(rc == LFS_ERR_NOENT && mode == FILE_O_WRITE))
			return false;
		if (lfs_file_open(&fs.lfs, &f, p,
				  mode == FILE_O_READ ?
					  LFS_O_RDONLY :
					  LFS_O_RDWR | LFS_O_CREAT) != 0)
			return false;
		if (mode == FILE_O_WRITE)
			lfs_file_seek(&fs.lfs, &f, 0, LFS_SEEK_END);
		return isOpen = true;
	}
	size_t write(const uint8_t *p, size_t n)
	{
		const lfs_ssize_t w = lfs_file_write(&fs.lfs, &f, p, n);
		return w < 0 ? 0 : (size_t)w;
	}
	int read(uint8_t *p, uint16_t n)
	{
		return lfs_file_read(&fs.lfs, &f, p, n);
	}
	size_t size()
	{
		return lfs_file_size(&fs.lfs, &f);
	}
	void close()
	{
		if (isOpen)
			lfs_file_close(&fs.lfs, &f);
		isOpen = false;
	}
};
}
