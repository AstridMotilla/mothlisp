/* fs_test.c: hammer MothFS with random operations and power cuts.

     gcc -O2 -I. -o build/fs_test tools/fs_test.c fs.c && build/fs_test
     build/fs_test 3000 7 3

   Optional arguments: steps, random seed, file size scale (try 3 to
   fill the disk). The "disk" is in memory. Before each operation a power cut may be
   scheduled after a random number of writes; the write it hits lands
   only partly (a torn sector run), later writes are lost, and then the
   file system is mounted again as after a reboot. A model of what the
   files should contain is kept alongside, and after every step every
   file is compared with it: the file the interrupted operation touched
   must be entirely old or entirely new, all others untouched. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"
#include "fs.h"

#define DISK_SECTORS IMAGE_SECTORS
static u8 disk[DISK_SECTORS * 512];
static long writes_left = -1;       /* -1: no power cut scheduled */
static int power_cut;

int plat_disk_read(u32 lba, u32 n, u8 *buf)
{
    if (lba + n > DISK_SECTORS) return 1;
    memcpy(buf, disk + lba * 512, n * 512);
    return 0;
}

int plat_disk_write(u32 lba, u32 n, const u8 *buf)
{
    if (lba + n > DISK_SECTORS) return 1;
    if (power_cut) return 1;
    if (writes_left == 0) {
        u32 part = rand() % (n * 512 + 1);   /* torn: some bytes land */
        memcpy(disk + lba * 512, buf, part);
        power_cut = 1;
        return 1;
    }
    if (writes_left > 0) writes_left--;
    memcpy(disk + lba * 512, buf, n * 512);
    return 0;
}

int plat_time(void) { return 1234; }
u32 plat_date(void) { return 20261209; }

/* ---- the model ---- */
#define MAXF 200
static struct { char name[32]; char *data; u32 len; } model[MAXF];
static int nmodel;

static int mfind(const char *n)
{
    int i;
    for (i = 0; i < nmodel; i++) if (fs_same_name(model[i].name, n)) return i;
    return -1;
}

static char readbuf[1 << 20];

static int same(int f, const char *data, u32 len)
{
    int n = fs_read(f, readbuf, sizeof readbuf);
    return n == (int)len && !memcmp(readbuf, data, len);
}

static void fail(const char *why, int step)
{
    printf("FAILED at step %d: %s\n", step, why);
    exit(1);
}

/* Every model file must be on disk with the right contents, except
   `skip`, which the caller checks itself; no extra files may exist. */
static void check_all(int step, int skip)
{
    int order[FS_FILES], n = fs_list(order), i, extra = 0;
    for (i = 0; i < nmodel; i++) {
        int f;
        if (i == skip) continue;
        f = fs_find(model[i].name);
        if (f < 0) fail("file missing", step);
        if (!same(f, model[i].data, model[i].len)) fail("contents differ", step);
    }
    for (i = 0; i < n; i++) if (mfind(fs_name(order[i])) < 0) extra++;
    if (extra > (skip == -2 ? 1 : 0)) fail("unexpected file", step);
}

int main(int argc, char **argv)
{
    int step, steps = argc > 1 ? atoi(argv[1]) : 3000, cuts = 0, full = 0;
    int scale = argc > 3 ? atoi(argv[3]) : 1;    /* bigger files: the disk fills */
    static char data[1 << 20];
    srand(argc > 2 ? atoi(argv[2]) : 1);
    if (fs_mount() != FS_OK) fail("mount of a blank disk", 0);

    for (step = 1; step <= steps; step++) {
        int op = rand() % 10, err, m, f;
        char name[32];
        sprintf(name, "file%d.txt", rand() % 40);
        m = mfind(name);
        power_cut = 0;
        writes_left = rand() % 4 == 0 ? rand() % 12 : -1;

        if (op < 6) {                                    /* write */
            u32 len = rand() % 3 == 0 ? rand() % 100000 * scale : rand() % 6000, i;
            for (i = 0; i < len; i++) data[i] = 'a' + (step + i * 7) % 26;
            err = fs_write(name, data, len);
            if (power_cut || err == FS_IO) {
                fs_mount(); cuts++;
                f = fs_find(name);
                if (m >= 0) {                            /* old or new, nothing else */
                    if (f < 0) fail("overwritten file vanished", step);
                    if (same(f, data, len)) {
                        free(model[m].data);
                        model[m].data = malloc(len + 1); memcpy(model[m].data, data, len); model[m].len = len;
                    } else if (!same(f, model[m].data, model[m].len)) fail("torn overwrite", step);
                } else if (f >= 0) {                     /* new file: absent or complete */
                    if (!same(f, data, len)) fail("torn new file", step);
                    strcpy(model[nmodel].name, name);
                    model[nmodel].data = malloc(len + 1); memcpy(model[nmodel].data, data, len);
                    model[nmodel++].len = len;
                }
            } else if (err == FS_FULL || err == FS_TOO_MANY) {
                full++;
            } else if (err) {
                fail(fs_error(err), step);
            } else if (m >= 0) {
                free(model[m].data);
                model[m].data = malloc(len + 1); memcpy(model[m].data, data, len); model[m].len = len;
            } else {
                strcpy(model[nmodel].name, name);
                model[nmodel].data = malloc(len + 1); memcpy(model[nmodel].data, data, len);
                model[nmodel++].len = len;
            }
        } else if (op < 8) {                             /* delete */
            err = fs_delete(name);
            if (power_cut || err == FS_IO) {
                fs_mount(); cuts++;
                if (m >= 0 && fs_find(name) < 0) { free(model[m].data); model[m] = model[--nmodel]; }
            } else if (m >= 0) {
                if (err) fail("delete failed", step);
                free(model[m].data); model[m] = model[--nmodel];
            } else if (err != FS_NOT_FOUND) fail("deleted a missing file", step);
        } else {                                         /* rename */
            char to[32];
            int t;
            sprintf(to, "file%d.txt", rand() % 40);
            t = mfind(to);
            err = fs_rename(name, to);
            if (power_cut || err == FS_IO) {
                fs_mount(); cuts++;
                if (m >= 0 && fs_find(name) < 0) strcpy(model[m].name, to);
            } else if (m < 0) {
                if (err != FS_NOT_FOUND) fail("renamed a missing file", step);
            } else if (t >= 0 && t != m) {
                if (err != FS_EXISTS) fail("rename over an existing file", step);
            } else if (err) fail("rename failed", step);
            else strcpy(model[m].name, to);
        }
        check_all(step, -1);
        if (step % 50 == 0) {                            /* a plain reboot now and then */
            if (fs_mount() != FS_OK) fail("remount", step);
            check_all(step, -1);
        }
    }
    printf("ok: %d steps, %d power cuts, %d 'disk full' refusals, %d files at the end, %u KB free\n",
           steps, cuts, full, nmodel, fs_free() / 1024);
    return 0;
}
