# Firmware builds

Firmware built from this fork of Kern, newest first. The source is on [`Guition_7`](https://github.com/BenHyun/Kern/tree/Guition_7), or for the newest on [`Guition_7_SmartCard`](https://github.com/BenHyun/Kern/tree/Guition_7_SmartCard), and [the main page](https://github.com/BenHyun/Kern#what-this-fork-adds) explains every commit.

{latest}

> This is test firmware, not signed with the official release keys. All of it is based on Kern 0.0.23. Do not use it for wallets that hold real funds.

## Which file to take

| File name contains | Board |
|---|---|
| `guition_7_v3` | Guition JC1060P470C_I_W_Y, 7 inch (the test board) |
| `guition_43_v3` | Guition JC4880P443C_I_W, 4.3 inch |
| `wave_*`, `p4_pico` | Waveshare boards |
| `crowpanel` | Elecrow CrowPanel |

`_v3` is for ESP32-P4 chip revision v3.x. A name without `_v3` is for older chips. The two do not run on each other's chip.

## How to install

1. Download the ZIP of your board. Do not unpack it.
2. Connect the board by USB and open the [Kern web flasher](https://odudex.github.io/Kern/flash/) in Chrome or Edge.
3. Choose **Custom ZIP Bundle**, pick the ZIP and flash it.

The part after the board name is the commit, so files of different builds cannot be mixed up. `SHA256SUMS` lists the checksum of every ZIP. The ZIPs hold what is needed for flashing. The debug files (`.elf`, `.map`) were left out to keep this branch small.

## Builds
