#ifndef LEAFREAD_ZIP_UTIL_H
#define LEAFREAD_ZIP_UTIL_H

#include "util.h"
#include "miniz.h"

typedef struct ZipArchive {
    mz_zip_archive zip;
    bool open;
} ZipArchive;

bool zip_open_mem(ZipArchive *z, uint8_t *data, size_t len);
void zip_close(ZipArchive *z);
uint8_t *zip_read(ZipArchive *z, const char *name, size_t *out_len);
bool zip_has(ZipArchive *z, const char *name);
int zip_count(ZipArchive *z);
char *zip_name_at(ZipArchive *z, int idx);

#endif