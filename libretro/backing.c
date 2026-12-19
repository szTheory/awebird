#include "backing.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

enum { KIND_SIZE = 8, ID_OFFSET = 12, DIGEST_OFFSET = 44, HEADER_SIZE = 76 };
/* Bytes 8-11 carry the declared extent big-endian; only the kind tag is fixed,
 * so a 32 KiB backing header (00 00 80 00) is the same format as 8 KiB. */
static const uint8_t kind[KIND_SIZE] = {'A','W','B','S','R','A','M','1'};

static char *with_suffix(const char *path, const char *suffix)
{
    size_t a = strlen(path), b = strlen(suffix);
    if (a > SIZE_MAX - b - 1) return NULL;
    char *joined = malloc(a + b + 1);
    if (joined) {
        memcpy(joined, path, a);
        memcpy(joined + a, suffix, b + 1);
    }
    return joined;
}

void awb_backing_close(awb_backing *store)
{
    if (store->lock >= 0) close(store->lock);
    free(store->path);
    store->path = NULL;
    store->lock = -1;
}

static const char *read_backing(const awb_backing *store, uint8_t *payload, size_t capacity,
                                size_t expected_extent, bool *found)
{
    *found = false;
    if (expected_extent > capacity) return "cartridge backing has the wrong extent";
    int fd = open(store->path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT ? NULL : "could not open cartridge backing";
    struct stat info;
    if (fstat(fd, &info) < 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        return "cartridge backing must be a regular file";
    }
    FILE *file = fdopen(fd, "rb");
    if (!file) {
        close(fd);
        return "could not read cartridge backing";
    }
    uint8_t header[HEADER_SIZE];
    if (fread(header, 1, sizeof(header), file) != sizeof(header)) {
        fclose(file);
        return "could not read exact cartridge backing";
    }
    if (info.st_size != (off_t)(HEADER_SIZE + expected_extent)) {
        fclose(file);
        return "cartridge backing has the wrong extent";
    }
    uint32_t declared = ((uint32_t)header[8] << 24) | ((uint32_t)header[9] << 16) |
                        ((uint32_t)header[10] << 8) | header[11];
    if (memcmp(header, kind, sizeof(kind)) || declared != expected_extent) {
        fclose(file);
        return "wrong cartridge backing kind or extent";
    }
    bool okay = fread(payload, 1, expected_extent, file) == expected_extent &&
                fgetc(file) == EOF && !ferror(file);
    if (fclose(file) != 0 || !okay) return "could not read exact cartridge backing";
    if (memcmp(header + ID_OFFSET, store->identity, SHA256_BYTES))
        return "backing belongs to a different cartridge";
    uint8_t digest[SHA256_BYTES];
    awb_sha256(payload, expected_extent, digest);
    if (memcmp(header + DIGEST_OFFSET, digest, sizeof(digest)))
        return "cartridge backing checksum failed";
    *found = true;
    return NULL;
}

const char *awb_backing_open(awb_backing *store, awb_machine *machine, const char *directory,
                             const void *rom, size_t size)
{
    if (!directory || !*directory) return "frontend did not provide a save directory";
    awb_sha256(rom, size, store->identity);
    static const char hex[] = "0123456789abcdef";
    char suffix[1 + 2 * SHA256_BYTES + sizeof(".awb")];
    suffix[0] = '/';
    for (unsigned i = 0; i < SHA256_BYTES; ++i) {
        suffix[1 + i * 2] = hex[store->identity[i] >> 4];
        suffix[2 + i * 2] = hex[store->identity[i] & 15];
    }
    memcpy(suffix + 1 + 2 * SHA256_BYTES, ".awb", sizeof(".awb"));
    store->path = with_suffix(directory, suffix);
    if (!store->path) return "could not allocate cartridge backing path";
    /* Match tools/sram-save.py's per-backing lock name. */
    suffix[0] = '.';
    char *dir_prefix = with_suffix(directory, "/");
    char *dot_path = dir_prefix ? with_suffix(dir_prefix, suffix) : NULL;
    char *lock_path = dot_path ? with_suffix(dot_path, ".lock") : NULL;
    free(dir_prefix);
    free(dot_path);
    if (!lock_path) return "could not allocate cartridge lock path";
    store->lock = open(lock_path, O_CREAT | O_RDWR | O_NONBLOCK, 0600);
    free(lock_path);
    if (store->lock < 0 || flock(store->lock, LOCK_EX | LOCK_NB) != 0)
        return "could not lock cartridge backing";
    bool found;
    size_t expected_extent = awb_sram_size(machine);
    const char *error = read_backing(store, store->previous, sizeof(store->previous),
                                     expected_extent, &found);
    if (error) return error;
    if (found && awb_import_sram(machine, store->previous, expected_extent) != AWB_OK)
        return "machine refused cartridge backing";
    return NULL;
}

const char *awb_backing_save(awb_backing *store, const awb_machine *machine)
{
    if (!store->path) return NULL;
    size_t extent = awb_sram_size(machine);
    uint8_t payload[AWB_SRAM_MAX_BYTES];
    if (awb_copy_sram(machine, payload, extent) != AWB_OK) return "could not copy SRAM";
    if (memcmp(store->previous, payload, extent) == 0) return NULL;
    char *stage = with_suffix(store->path, ".stage.XXXXXX");
    if (!stage) return "could not allocate staging path";
    const char *error = "could not stage cartridge backing";
    int fd = mkstemp(stage);
    if (fd >= 0) {
        FILE *file = fdopen(fd, "wb");
        if (file) {
            uint8_t header[HEADER_SIZE];
            memcpy(header, kind, sizeof(kind));
            header[8] = (uint8_t)(extent >> 24);
            header[9] = (uint8_t)(extent >> 16);
            header[10] = (uint8_t)(extent >> 8);
            header[11] = (uint8_t)extent;
            memcpy(header + ID_OFFSET, store->identity, SHA256_BYTES);
            awb_sha256(payload, extent, header + DIGEST_OFFSET);
            bool written = fwrite(header, 1, sizeof(header), file) == sizeof(header) &&
                           fwrite(payload, 1, extent, file) == extent &&
                           fflush(file) == 0 && fsync(fd) == 0;
            if (fclose(file) == 0 && written && rename(stage, store->path) == 0) {
                uint8_t restored[AWB_SRAM_MAX_BYTES];
                bool found;
                error = read_backing(store, restored, sizeof(restored), extent, &found);
                if (!error && (!found || memcmp(restored, payload, extent)))
                    error = "reopened cartridge backing differs from staged bytes";
                if (!error) memcpy(store->previous, payload, extent);
            }
        } else {
            close(fd);
        }
        unlink(stage);
    }
    free(stage);
    return error;
}
