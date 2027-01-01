# stick_fat

FAT and exFAT on USB sticks, for `main/usb_stick`. `fatfs/` is
[FatFs](http://elm-chan.org/fsw/ff/) R0.16 by ChaN, as it comes with ESP-IDF
v6.1.1, under its own licence (see `fatfs/ff.c`). It is a second copy because
the one of ESP-IDF, which the SD card uses, is built without exFAT and has no
setting for it. Changes: `ffconf.h` is ours, `stick_names.h` renames what both
copies export, and `ffunicode.c` has the tables of code page 949 only.
