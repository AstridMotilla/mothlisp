/* Disk layout, shared by the boot sector, the kernel and tools/stick.py.
   LBA 0                  boot sector (boot.S)
   LBA 1 .. KSECT         kernel, loaded at 0x7E00
   LBA SETTINGS_LBA       settings (keyboard layout)
   LBA FS_LBA ..          MothFS: two metadata copies, then data blocks
   Re-flashing only the first 256 sectors updates MOTHLISP without
   touching settings or files. */
#define KSECT           255
#define SETTINGS_LBA    256
#define FS_LBA          264
#define FS_META_SECTORS 24
#define FS_FILES        128
#define FS_BLOCKS       1024        /* of 4 KB: 4 MB of files */
#define FS_DATA_LBA     (FS_LBA + 2 * FS_META_SECTORS)
#define IMAGE_SECTORS   (FS_DATA_LBA + FS_BLOCKS * 8)

/* Keyboard layout until F2 changes it: 1 = Latin American Spanish, 0 = US */
#define KEYMAP_LATAM  1
