/*
 * ESP-IDF has a FatFs of its own, for the SD card and without exFAT. This one
 * is for USB sticks, and gets other names so that both can be linked.
 */
#ifndef STICK_NAMES_H
#define STICK_NAMES_H

#define disk_initialize stick_disk_initialize
#define disk_ioctl stick_disk_ioctl
#define disk_read stick_disk_read
#define disk_status stick_disk_status
#define disk_write stick_disk_write
#define f_chdir stick_f_chdir
#define f_chdrive stick_f_chdrive
#define f_chmod stick_f_chmod
#define f_close stick_f_close
#define f_closedir stick_f_closedir
#define f_expand stick_f_expand
#define f_fdisk stick_f_fdisk
#define f_findfirst stick_f_findfirst
#define f_findnext stick_f_findnext
#define f_forward stick_f_forward
#define f_getcwd stick_f_getcwd
#define f_getfree stick_f_getfree
#define f_getlabel stick_f_getlabel
#define f_gets stick_f_gets
#define f_lseek stick_f_lseek
#define f_mkdir stick_f_mkdir
#define f_mkfs stick_f_mkfs
#define f_mount stick_f_mount
#define f_open stick_f_open
#define f_opendir stick_f_opendir
#define f_printf stick_f_printf
#define f_putc stick_f_putc
#define f_puts stick_f_puts
#define f_read stick_f_read
#define f_readdir stick_f_readdir
#define f_rename stick_f_rename
#define f_setcp stick_f_setcp
#define f_setlabel stick_f_setlabel
#define f_stat stick_f_stat
#define f_sync stick_f_sync
#define f_truncate stick_f_truncate
#define f_unlink stick_f_unlink
#define f_utime stick_f_utime
#define f_write stick_f_write
#define ff_memalloc stick_ff_memalloc
#define ff_memfree stick_ff_memfree
#define ff_mutex_create stick_ff_mutex_create
#define ff_mutex_delete stick_ff_mutex_delete
#define ff_mutex_give stick_ff_mutex_give
#define ff_mutex_take stick_ff_mutex_take
#define ff_oem2uni stick_ff_oem2uni
#define ff_uni2oem stick_ff_uni2oem
#define ff_wtoupper stick_ff_wtoupper
#define get_fattime stick_get_fattime

#endif // STICK_NAMES_H
