/* fs.c: MothFS. See fs.h for the idea; the layout on disk is:

   FS_LBA                          metadata copy 0  (FS_META_SECTORS)
   FS_LBA + FS_META_SECTORS        metadata copy 1
   FS_DATA_LBA + b * BLOCK_SECTORS data block b     (block 0 is unused)

   Metadata: a 64-byte header, FS_FILES 64-byte directory entries, and
   the block map: FS_BLOCKS 16-bit words, 0 = free, 0xFFFF = last block
   of a file, otherwise the number of the file's next block. Integers
   are little-endian. tools/stick.py reads and writes the same format. */
#include "plat.h"
#include "fs.h"

#define BLOCK        4096
#define BLOCK_SECTORS (BLOCK / 512)
#define END          0xFFFF

struct head {
    char magic[8];                  /* "MOTHFS01" */
    u32 seq;                        /* the copy with the higher one wins */
    u32 sum;                        /* FNV-1a of the metadata, sum = 0 */
    u16 files, blocks;
    u8 pad[44];
} __attribute__((packed));

struct entry {
    char name[32];                  /* "" = unused entry */
    u32 size;
    u16 first;                      /* first block, 0 if the file is empty */
    u16 flags;
    u32 date;                       /* yyyymmdd */
    u16 time;                       /* hhmm */
    u8 pad[18];
} __attribute__((packed));

#define META_BYTES (64 + FS_FILES * 64 + FS_BLOCKS * 2)
#define META_SIZE  (FS_META_SECTORS * 512)
typedef char meta_fits[META_BYTES <= META_SIZE ? 1 : -1];

/* live metadata, and a scratch copy that becomes live on commit */
static u8 live_buf[META_SIZE], work_buf[META_SIZE];
static u8 block_buf[BLOCK];
static int damaged;

#define HEAD(m)  ((struct head *)(m))
#define DIR(m)   ((struct entry *)((m) + 64))
#define MAP(m)   ((u16 *)((m) + 64 + FS_FILES * 64))

static const char magic[8] = "MOTHFS01";

static u32 checksum(u8 *m)
{
    u32 h = 2166136261u, saved = HEAD(m)->sum, i;
    HEAD(m)->sum = 0;
    for (i = 0; i < META_BYTES; i++) h = (h ^ m[i]) * 16777619u;
    HEAD(m)->sum = saved;
    return h;
}

static int has_magic(u8 *m)
{
    int i;
    for (i = 0; i < 8; i++) if (HEAD(m)->magic[i] != magic[i]) return 0;
    return 1;
}

static int valid(u8 *m)
{
    return has_magic(m) && HEAD(m)->files == FS_FILES &&
           HEAD(m)->blocks == FS_BLOCKS && HEAD(m)->sum == checksum(m);
}

static void copy(u8 *d, const u8 *s, u32 n) { while (n--) *d++ = *s++; }

int fs_mount(void)
{
    int a, b, i;
    damaged = 0;
    if (plat_disk_read(FS_LBA, FS_META_SECTORS, work_buf)) return FS_IO;
    if (plat_disk_read(FS_LBA + FS_META_SECTORS, FS_META_SECTORS, live_buf)) return FS_IO;
    a = valid(work_buf);
    b = valid(live_buf);
    if (a && (!b || HEAD(work_buf)->seq > HEAD(live_buf)->seq))
        copy(live_buf, work_buf, META_SIZE);
    else if (!b) {
        /* Neither copy is valid. A blank stick is fine: start empty. But
           if metadata was there and is now unreadable, refuse to write,
           so the files can still be rescued with tools/stick.py. */
        if (has_magic(work_buf) || has_magic(live_buf)) damaged = 1;
        for (i = 0; i < META_SIZE; i++) live_buf[i] = 0;
        copy((u8 *)HEAD(live_buf)->magic, (const u8 *)magic, 8);
        HEAD(live_buf)->files = FS_FILES;
        HEAD(live_buf)->blocks = FS_BLOCKS;
        MAP(live_buf)[0] = END;     /* block 0 is never used */
        if (damaged) return FS_DAMAGED;
    }
    return FS_OK;
}

/* ---------- names ---------- */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

int fs_same_name(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) a++, b++;
    return lower(*a) == lower(*b);
}

static int name_before(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) a++, b++;
    return lower(*a) < lower(*b);
}

int fs_valid_name(const char *s)
{
    int n = 0;
    for (; s[n]; n++) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '+'))
            return 0;
    }
    return n >= 1 && n <= FS_NAME_MAX;
}

int fs_find(const char *name)
{
    int i;
    for (i = 0; i < FS_FILES; i++)
        if (DIR(live_buf)[i].name[0] && fs_same_name(DIR(live_buf)[i].name, name)) return i;
    return -1;
}

int fs_list(int *order)
{
    int i, j, n = 0;
    for (i = 0; i < FS_FILES; i++) {
        if (!DIR(live_buf)[i].name[0]) continue;
        for (j = n; j > 0 && name_before(DIR(live_buf)[i].name, DIR(live_buf)[order[j - 1]].name); j--)
            order[j] = order[j - 1];
        order[j] = i;
        n++;
    }
    return n;
}

const char *fs_name(int f) { return DIR(live_buf)[f].name; }
u32 fs_size(int f) { return DIR(live_buf)[f].size; }
u32 fs_date(int f) { return DIR(live_buf)[f].date; }
u32 fs_time(int f) { return DIR(live_buf)[f].time; }

u32 fs_free(void)
{
    u32 b, n = 0;
    for (b = 1; b < FS_BLOCKS; b++) if (!MAP(live_buf)[b]) n++;
    return n * BLOCK;
}

/* ---------- reading ---------- */

static u32 block_lba(u32 b) { return FS_DATA_LBA + b * BLOCK_SECTORS; }

int fs_read(int f, char *buf, u32 max)
{
    struct entry *e = &DIR(live_buf)[f];
    u32 b = e->first, done = 0, guard = 0;
    if (e->size > max) return -1;
    while (done < e->size) {
        u32 n = e->size - done < BLOCK ? e->size - done : BLOCK;
        if (b == 0 || b >= FS_BLOCKS || guard++ > FS_BLOCKS) return -1;
        if (n == BLOCK) {
            if (plat_disk_read(block_lba(b), BLOCK_SECTORS, (u8 *)buf + done)) return -1;
        } else {
            if (plat_disk_read(block_lba(b), BLOCK_SECTORS, block_buf)) return -1;
            copy((u8 *)buf + done, block_buf, n);
        }
        done += n;
        b = MAP(live_buf)[b];
    }
    return (int)e->size;
}

/* ---------- changing things ---------- */

/* Write the scratch metadata into the older copy, then make it live. */
static int commit(void)
{
    struct head *h = HEAD(work_buf);
    h->seq = HEAD(live_buf)->seq + 1;
    h->sum = checksum(work_buf);
    if (plat_disk_write(FS_LBA + (h->seq & 1) * FS_META_SECTORS, FS_META_SECTORS, work_buf))
        return FS_IO;
    copy(live_buf, work_buf, META_SIZE);
    return FS_OK;
}

static void free_chain(u8 *m, u32 b)
{
    u32 guard = 0;
    while (b && b < FS_BLOCKS && guard++ < FS_BLOCKS) {
        u32 next = MAP(m)[b];
        MAP(m)[b] = 0;
        b = next == END ? 0 : next;
    }
}

static void set_name(struct entry *e, const char *name)
{
    int i;
    for (i = 0; i < 32; i++) e->name[i] = 0;
    for (i = 0; name[i] && i < FS_NAME_MAX; i++) e->name[i] = name[i];
}

static void stamp(struct entry *e)
{
    int t = plat_time();
    e->date = plat_date();
    e->time = t < 0 ? 0 : (u16)t;
}

int fs_write(const char *name, const char *data, u32 len)
{
    u32 need = (len + BLOCK - 1) / BLOCK, got = 0, b, prev = 0, first = 0;
    int f, i;
    struct entry *e;
    if (damaged) return FS_DAMAGED;
    if (!fs_valid_name(name)) return FS_BAD_NAME;
    f = fs_find(name);
    if (f < 0)
        for (i = 0; i < FS_FILES && f < 0; i++) if (!DIR(live_buf)[i].name[0]) f = i;
    if (f < 0) return FS_TOO_MANY;
    if (need > fs_free() / BLOCK) return FS_FULL;

    /* New blocks come from those free in the live map, so the old
       contents stay untouched until the commit. */
    copy(work_buf, live_buf, META_SIZE);
    e = &DIR(work_buf)[f];
    free_chain(work_buf, e->first);
    for (b = 1; b < FS_BLOCKS && got < need; b++) {
        u32 off = got * BLOCK, n = len - off < BLOCK ? len - off : BLOCK, j;
        const u8 *src = (const u8 *)data + off;
        if (MAP(live_buf)[b]) continue;
        if (n < BLOCK) {
            for (j = 0; j < BLOCK; j++) block_buf[j] = j < n ? src[j] : 0;
            src = block_buf;
        }
        if (plat_disk_write(block_lba(b), BLOCK_SECTORS, src)) return FS_IO;
        MAP(work_buf)[b] = END;
        if (prev) MAP(work_buf)[prev] = b; else first = b;
        prev = b;
        got++;
    }
    if (!e->name[0]) set_name(e, name);     /* new file (a replaced one keeps its name) */
    e->size = len;
    e->first = first;
    stamp(e);
    return commit();
}

int fs_delete(const char *name)
{
    int f = fs_find(name);
    if (damaged) return FS_DAMAGED;
    if (f < 0) return FS_NOT_FOUND;
    copy(work_buf, live_buf, META_SIZE);
    free_chain(work_buf, DIR(work_buf)[f].first);
    set_name(&DIR(work_buf)[f], "");
    DIR(work_buf)[f].size = 0;
    DIR(work_buf)[f].first = 0;
    return commit();
}

int fs_rename(const char *from, const char *to)
{
    int f = fs_find(from), g = fs_find(to);
    if (damaged) return FS_DAMAGED;
    if (f < 0) return FS_NOT_FOUND;
    if (!fs_valid_name(to)) return FS_BAD_NAME;
    if (g >= 0 && g != f) return FS_EXISTS;
    copy(work_buf, live_buf, META_SIZE);
    set_name(&DIR(work_buf)[f], to);
    return commit();
}

const char *fs_error(int err)
{
    switch (err) {
    case FS_OK:        return "ok";
    case FS_FULL:      return "the stick is full";
    case FS_TOO_MANY:  return "too many files";
    case FS_BAD_NAME:  return "bad file name (use letters, digits, . _ - +)";
    case FS_IO:        return "disk error";
    case FS_DAMAGED:   return "file system damaged: rescue files with stick.py";
    case FS_NOT_FOUND: return "no such file";
    case FS_EXISTS:    return "a file with that name exists";
    case FS_TOO_BIG:   return "file too big";
    }
    return "?";
}
