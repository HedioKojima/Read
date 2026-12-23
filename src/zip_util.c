#include "zip_util.h"
#include <string.h>

bool zip_open_mem(ZipArchive *z, uint8_t *data, size_t len) {
    memset(z, 0, sizeof(*z));
    if (!data || len < 22 || len > 0x7FFFFFF0u) return false;
    if (!mz_zip_reader_init_mem(&z->zip, data, (size_t)len, 0)) return false;
    z->open = true;
    return true;
}

void zip_close(ZipArchive *z) {
    if (z && z->open) {
        mz_zip_reader_end(&z->zip);
        z->open = false;
    }
}

int zip_count(ZipArchive *z) {
    if (!z || !z->open) return 0;
    return (int)mz_zip_reader_get_num_files(&z->zip);
}

char *zip_name_at(ZipArchive *z, int idx) {
    if (!z || !z->open) return NULL;
    mz_uint need = mz_zip_reader_get_filename(&z->zip, (mz_uint)idx, NULL, 0);
    if (need == 0) return NULL;
    char *buf = xmalloc(need + 1);
    mz_zip_reader_get_filename(&z->zip, (mz_uint)idx, buf, need);
    buf[need] = 0;
    return buf;
}

static int locate_ci(ZipArchive *z, const char *name) {
    int n = zip_count(z);
    for (int i = 0; i < n; i++) {
        char *en = zip_name_at(z, i);
        if (!en) continue;
        bool eq = str_ieqd(en, name);
        free(en);
        if (eq) return i;
    }
    return -1;
}

uint8_t *zip_read(ZipArchive *z, const char *name, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!z || !z->open || !name) return NULL;
    /* normalise requested name */
    char *norm = u8_path_normalize(name);
    int idx = (int)mz_zip_reader_locate_file(&z->zip, norm, NULL, 0);
    if (idx < 0) idx = (int)mz_zip_reader_locate_file(&z->zip, name, NULL, 0);
    if (idx < 0) idx = locate_ci(z, norm);
    if (idx < 0) idx = locate_ci(z, name);
    if (idx < 0) {
        /* try without leading directory variations and URL decode */
        char *dec = u8_url_decode(name);
        idx = (int)mz_zip_reader_locate_file(&z->zip, dec, NULL, 0);
        if (idx < 0) idx = locate_ci(z, dec);
        free(dec);
    }
    free(norm);
    if (idx < 0) return NULL;
    size_t size = 0;
    void *p = mz_zip_reader_extract_to_heap(&z->zip, (mz_uint)idx, &size, 0);
    if (!p) return NULL;
    uint8_t *out = xmalloc(size + 1);
    memcpy(out, p, size);
    out[size] = 0;
    mz_free(p);
    if (out_len) *out_len = size;
    return out;
}

bool zip_has(ZipArchive *z, const char *name) {
    if (!z || !z->open || !name) return false;
    char *norm = u8_path_normalize(name);
    int idx = (int)mz_zip_reader_locate_file(&z->zip, norm, NULL, 0);
    if (idx < 0) idx = locate_ci(z, norm);
    free(norm);
    return idx >= 0;
}