/*
 * FatFs for USB sticks: FAT and exFAT, names in UTF-8, one volume that is open
 * at a time. What is not listed in the comments is not used.
 */
#ifndef STICK_FFCONF_H
#define STICK_FFCONF_H

#include "stick_names.h"
#include <stddef.h>

#define FFCONF_DEF 80386 /* Revision ID */

#define FF_FS_READONLY 0
#define FF_FS_MINIMIZE 0
#define FF_USE_FIND 0
#ifndef FF_USE_MKFS
#define FF_USE_MKFS 0 /* The tests format their pretend sticks with it */
#endif
#define FF_USE_FASTSEEK 0
#define FF_USE_EXPAND 0
#define FF_USE_CHMOD 0
#define FF_USE_LABEL 0
#define FF_USE_FORWARD 0
#define FF_USE_STRFUNC 0
#define FF_PRINT_LLI 0
#define FF_PRINT_FLOAT 0
#define FF_STRF_ENCODE 3

/* Short names in Hangul, which Windows writes in this code page. The tables
 * also read text files in it. */
#define FF_CODE_PAGE 949
#define FF_USE_LFN 3 /* On the heap */
#define FF_MAX_LFN 255
#define FF_LFN_UNICODE 2 /* UTF-8 */
#define FF_LFN_BUF 765
#define FF_SFN_BUF 12
#define FF_FS_RPATH 0
#define FF_PATH_DEPTH 10

#define FF_VOLUMES 1
#define FF_STR_VOLUME_ID 0
#define FF_MULTI_PARTITION 0
#define FF_MIN_SS 512
#define FF_MAX_SS 4096
#define FF_LBA64 1
#define FF_MIN_GPT 0x10000000
#define FF_USE_TRIM 0

#define FF_FS_TINY 1 /* One sector buffer, to be wiped with the volume */
#define FF_FS_EXFAT 1
#define FF_FS_NORTC 1
#define FF_NORTC_MON 1
#define FF_NORTC_MDAY 1
#define FF_NORTC_YEAR 2026
#define FF_FS_CRTIME 0
#define FF_FS_NOFSINFO 0
#define FF_FS_LOCK 0
#define FF_FS_REENTRANT 0
#define FF_FS_TIMEOUT 1000
#define FF_USE_DYN_BUFFER 0

#endif /* STICK_FFCONF_H */
