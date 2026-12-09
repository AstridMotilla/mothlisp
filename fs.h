/* fs.c: MothFS, the file system on the stick.

   Files have names up to 31 characters (letters, digits, . _ - +),
   compared without regard to case. Data lives in 4 KB blocks chained
   through a block map. The directory and the map ("metadata") exist in
   two copies, each with a sequence number and a checksum.

   Saving is crash-safe: new contents go into free blocks first, and
   only then is the metadata written, into the older of the two copies.
   If the power fails before that write completes, that copy's checksum
   is wrong, so the next boot uses the other copy, where the file still
   has its old contents. */

#define FS_NAME_MAX 31

enum { FS_OK, FS_FULL, FS_TOO_MANY, FS_BAD_NAME, FS_IO, FS_DAMAGED,
       FS_NOT_FOUND, FS_EXISTS, FS_TOO_BIG };

int  fs_mount(void);               /* FS_OK, FS_IO or FS_DAMAGED */
int  fs_list(int *order);          /* files sorted by name; returns how many */
int  fs_find(const char *name);    /* file number, or -1 */
const char *fs_name(int f);
u32  fs_size(int f);
u32  fs_date(int f);               /* yyyymmdd, 0 if unknown */
u32  fs_time(int f);               /* hhmm */
int  fs_read(int f, char *buf, u32 max);    /* returns the size, or -1 */
int  fs_write(const char *name, const char *data, u32 len);
int  fs_delete(const char *name);
int  fs_rename(const char *from, const char *to);
int  fs_valid_name(const char *name);
u32  fs_free(void);                /* bytes free */
const char *fs_error(int err);     /* a message for an error code */
int  fs_same_name(const char *a, const char *b);
