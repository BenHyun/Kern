# Firmware builds

Firmware built from this fork of Kern, newest first. The source is on [`Guition_7`](https://github.com/BenHyun/Kern/tree/Guition_7), or for the newest on [`Guition_7_USB`](https://github.com/BenHyun/Kern/tree/Guition_7_USB), and [the main page](https://github.com/BenHyun/Kern#what-this-fork-adds) explains every commit.

**Newest: [kern-guition_7_v3-with-goldfish-25a82c0.zip](https://github.com/BenHyun/Kern/raw/firmware/2027-01-02_0913_25a82c0/kern-guition_7_v3-with-goldfish-25a82c0.zip)**, built 2027-01-02 09:20 KST from [`25a82c0`](https://github.com/BenHyun/Kern/commit/25a82c098f22479e85e5cadd2fac9489d33938cc)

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

### Reading USB sticks, also locked with BitLocker

- **Commit**: [`25a82c0`](https://github.com/BenHyun/Kern/commit/25a82c098f22479e85e5cadd2fac9489d33938cc) on `Guition_7_USB`
- **What it contains**: Kern and Goldfish in one ZIP. Load Mnemonic > From USB Stick opens a FAT32 or exFAT stick, also one locked with BitLocker, shows text files and Excel workbooks sheet by sheet and loads a seed from them. Back Up > Save to USB Stick writes an encrypted backup with a name you type and the wallet's fingerprint inside. With [Goldfish e06100d](https://github.com/BenHyun/goldfish/commit/e06100da4286366f640c8442be7d9e0ae85c9910). Has everything from the builds below.
- **Checked**: reading a USB stick locked with BitLocker works on the 7-inch board. Saving a backup to a stick is not reported yet, and the smart card is not tried with a real card yet
- **Build log**: [run 53221375624](https://github.com/BenHyun/Kern/actions/runs/53221375624), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3-with-goldfish` | 2027-01-02 09:20 | 4.1 MB | [kern-guition_7_v3-with-goldfish-25a82c0.zip](https://github.com/BenHyun/Kern/raw/firmware/2027-01-02_0913_25a82c0/kern-guition_7_v3-with-goldfish-25a82c0.zip) |

### Goldfish forgets a seed it was shown twice

- **Commit**: [`ee302b4`](https://github.com/BenHyun/Kern/commit/ee302b46733d688e6d9d43dc36263491b60d1718) on `Guition_7_SmartCard`
- **What it contains**: Kern and Goldfish in one ZIP. A SeedQR shown to Goldfish's Scan QR while a seed was loaded stayed in memory after Forget seed; now it doesn't. With [Goldfish e06100d](https://github.com/BenHyun/goldfish/commit/e06100da4286366f640c8442be7d9e0ae85c9910). Kern is the same as in `0c12a3a`.
- **Checked**: with Goldfish on the 7-inch board, the seed check finds nothing after Forget seed. The smart card is not tried with a real card yet
- **Build log**: [run 52503068808](https://github.com/BenHyun/Kern/actions/runs/52503068808), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3-with-goldfish` | 2026-12-29 19:48 | 3.9 MB | [kern-guition_7_v3-with-goldfish-ee302b4.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-29_1940_ee302b4/kern-guition_7_v3-with-goldfish-ee302b4.zip) |

### Kern and Goldfish on one board

- **Commit**: [`0c12a3a`](https://github.com/BenHyun/Kern/commit/0c12a3add52be0338774305636561f68e4ad4804) on `Guition_7_SmartCard`
- **What it contains**: both in one ZIP: Kern starts first and asks which of the two to use. Each has a menu entry that switches to the other. With [Goldfish 89ce354](https://github.com/BenHyun/goldfish/commit/89ce35420f8360f7b7cb93f8b744d7fd1199b32a). Kern has everything from the builds below.
- **Checked**: starting both and switching between them works on the 7-inch board. The smart card is not tried with a real card yet
- **Build log**: [run 52476038383](https://github.com/BenHyun/Kern/actions/runs/52476038383), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3-with-goldfish` | 2026-12-29 16:55 | 3.9 MB | [kern-guition_7_v3-with-goldfish-0c12a3a.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-29_1655_0c12a3a/kern-guition_7_v3-with-goldfish-0c12a3a.zip) |

### Same features as `91a9fce`

- **Commit**: [`664bbeb`](https://github.com/BenHyun/Kern/commit/664bbeb8a1dff9b6bfcbd5724086d1de43be765f) on `Guition_7_Dual`
- **What it contains**: Kern alone, from the source that can also be built to share the board with Goldfish. Nothing differs from `91a9fce` in use. Has everything from the builds below.
- **Checked**: works on the 7-inch board. The smart card is not tried with a real card yet
- **Build log**: [run 52472643560](https://github.com/BenHyun/Kern/actions/runs/52472643560), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-29 16:31 | 1.8 MB | [kern-guition_7_v3-664bbeb.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-29_1631_664bbeb/kern-guition_7_v3-664bbeb.zip) |

### QR codes punched as dents in metal

- **Commit**: [`91a9fce`](https://github.com/BenHyun/Kern/commit/91a9fce217d85d789c252bc2b0d5e75765886dbe) on `Guition_7_SmartCard`
- **What it contains**: reads a SeedQR punched as dents in a steel plate, not only one drawn as dark dots. Has everything from the builds below.
- **Checked**: reading a punched 21x21 QR code works on the 7-inch board. Punched codes of 25x25 and 29x29 are only tried with drawn pictures. The smart card and the calculator are not tried on a board yet
- **Build log**: [run 52446981592](https://github.com/BenHyun/Kern/actions/runs/52446981592), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-29 13:17 | 3.6 MB | [kern-guition_7_v3-91a9fce.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-29_1317_91a9fce/kern-guition_7_v3-91a9fce.zip) |

### Same features as `f6ecff1`

- **Commit**: [`f120a93`](https://github.com/BenHyun/Kern/commit/f120a93c234ef9661a84115eb60efbbcf2a9d2dd) on `Guition_7_SmartCard`
- **What it contains**: reading punched and scratched blank plates, corrected on the photo. A button that showed where to get the punch template was tried after `f6ecff1` and is taken out again here. Has everything from the builds below.
- **Checked**: its features work on the 7-inch board, tried with the build just before this one, which only had the extra button. The smart card and the calculator are not tried on a board yet
- **Build log**: [run 52439975530](https://github.com/BenHyun/Kern/actions/runs/52439975530), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-29 12:23 | 3.6 MB | [kern-guition_7_v3-f120a93.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-29_1223_f120a93/kern-guition_7_v3-f120a93.zip) |

### Punched and scratched blank plates, corrected on the photo

- **Commit**: [`f6ecff1`](https://github.com/BenHyun/Kern/commit/f6ecff1d00938d67db32df8e395047a71af9b78e) on `Guition_7_SmartCard`
- **What it contains**: reads really punched blank plates, also with scratches, and shows the photo with a ring around every dot read, where a tap adds or removes one. Also has mnemonics on a smart card in a USB reader, the calculator that hides the device (off by default) and no crash output of RAM. Has everything from the builds below.
- **Checked**: reading punched plates works on the 7-inch board, unless the shadows are strong. The smart card and the calculator are not tried on a board yet
- **Build log**: [run 52435373501](https://github.com/BenHyun/Kern/actions/runs/52435373501), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-29 11:48 | 3.6 MB | [kern-guition_7_v3-f6ecff1.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-29_1149_f6ecff1/kern-guition_7_v3-f6ecff1.zip) |

### Guide pages before the camera

- **Commit**: [`b3ea075`](https://github.com/BenHyun/Kern/commit/b3ea075e6b34b41b693ecdf8ada2b17d53baa2dc) on `Guition_7`
- **What it contains**: the dice scan, **From Metal Plate** and **From Blank Plate** first show a picture of what they read and how to prepare it. A tap goes on to the camera. Has everything from the builds below.
- **Checked**: works on the 7-inch board
- **Build log**: [run 51704027527](https://github.com/BenHyun/Kern/actions/runs/51704027527), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-25 10:49 | 3.4 MB | [kern-guition_7_v3-b3ea075.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-25_1049_b3ea075/kern-guition_7_v3-b3ea075.zip) |

### Reading blank plates with the camera

- **Commit**: [`1cb2aee`](https://github.com/BenHyun/Kern/commit/1cb2aee2cd35c5b04e8c05a6b55fca09a7eec1f9) on `Guition_7`
- **What it contains**: adds **Load Mnemonic > From Blank Plate**, which reads a plate without squares by its 25 guide dots. 24 words are read off two plates. Has everything from the builds below.
- **Checked**: works on the 7-inch board
- **Build log**: [run 51697532636](https://github.com/BenHyun/Kern/actions/runs/51697532636), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-25 09:59 | 2.8 MB | [kern-guition_7_v3-1cb2aee.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-25_0959_1cb2aee/kern-guition_7_v3-1cb2aee.zip) |

### Waveshare boards, same features as `f49ea51`

- **Commit**: [`d78bbb0`](https://github.com/BenHyun/Kern/commit/d78bbb0585d93aff01d329dc5dbfa7980e61c0e6) on `check-guition-43 (deleted)`
- **What it contains**: dice scan with one-by-one check, dotted QR codes, metal plates and the blank plate backup page, for the Waveshare boards.
- **Checked**: builds, and the simulator at each board's screen size. Not on a real board
- **Build log**: [run 51592571861](https://github.com/BenHyun/Kern/actions/runs/51592571861), ESP-IDF v6.1.1
- **Note**: The app is the same as in `f49ea51`. The commit only changed which boards are built, on a temporary branch that has since been deleted.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `p4_pico` | 2026-12-24 22:19 | 2.7 MB | [kern-p4_pico-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-p4_pico-d78bbb0.zip) |
| `p4_pico_v3` | 2026-12-24 22:20 | 2.7 MB | [kern-p4_pico_v3-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-p4_pico_v3-d78bbb0.zip) |
| `wave_35` | 2026-12-24 22:19 | 2.7 MB | [kern-wave_35-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_35-d78bbb0.zip) |
| `wave_35_v3` | 2026-12-24 22:20 | 2.7 MB | [kern-wave_35_v3-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_35_v3-d78bbb0.zip) |
| `wave_43` | 2026-12-24 22:20 | 2.7 MB | [kern-wave_43-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_43-d78bbb0.zip) |
| `wave_43_v3` | 2026-12-24 22:19 | 2.7 MB | [kern-wave_43_v3-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_43_v3-d78bbb0.zip) |
| `wave_4b` | 2026-12-24 22:19 | 2.7 MB | [kern-wave_4b-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_4b-d78bbb0.zip) |
| `wave_4b_v3` | 2026-12-24 22:20 | 2.7 MB | [kern-wave_4b_v3-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_4b_v3-d78bbb0.zip) |
| `wave_5` | 2026-12-24 22:19 | 2.7 MB | [kern-wave_5-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_5-d78bbb0.zip) |
| `wave_5_v3` | 2026-12-24 22:20 | 2.7 MB | [kern-wave_5_v3-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_5_v3-d78bbb0.zip) |
| `wave_7b` | 2026-12-24 22:20 | 2.7 MB | [kern-wave_7b-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_7b-d78bbb0.zip) |
| `wave_7b_v3` | 2026-12-24 22:19 | 2.7 MB | [kern-wave_7b_v3-d78bbb0.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2220_d78bbb0/kern-wave_7b_v3-d78bbb0.zip) |

### 4.3-inch Guition, same features as `f49ea51`

- **Commit**: [`ce4d9d5`](https://github.com/BenHyun/Kern/commit/ce4d9d5c7ed0b0e6028e21d6e13959e2b096d387) on `check-guition-43 (deleted)`
- **What it contains**: dice scan with one-by-one check, dotted QR codes, metal plates and the blank plate backup page, for the 4.3-inch board.
- **Checked**: builds, and the simulator at 480x800. Not on a real board
- **Build log**: [run 51592318526](https://github.com/BenHyun/Kern/actions/runs/51592318526), ESP-IDF v6.1.1
- **Note**: The app is the same as in `f49ea51`. The commit only changed which boards are built, on a temporary branch that has since been deleted.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_43_v3` | 2026-12-24 22:18 | 2.8 MB | [kern-guition_43_v3-ce4d9d5.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2218_ce4d9d5/kern-guition_43_v3-ce4d9d5.zip) |

### Backup page for blank plates

- **Commit**: [`f49ea51`](https://github.com/BenHyun/Kern/commit/f49ea51e9e5c119f49065601a430e7884cda1bef) on `Guition_7`
- **What it contains**: adds **Back Up > Blank Plate**, which shows the dots to punch on a plate without squares.
- **Checked**: only in the simulator and automatic tests
- **Build log**: [run 51585334799](https://github.com/BenHyun/Kern/actions/runs/51585334799), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 21:35 | 2.8 MB | [kern-guition_7_v3-f49ea51.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2135_f49ea51/kern-guition_7_v3-f49ea51.zip) |

### Metal plates with the columns reversed

- **Commit**: [`7c156d4`](https://github.com/BenHyun/Kern/commit/7c156d4a25c4edc1186198176bc9aaf160a74eef) on `Guition_7`
- **What it contains**: also supports metal plates whose columns run from 1 to 2048.
- **Checked**: only in the simulator and automatic tests
- **Build log**: [run 51581863631](https://github.com/BenHyun/Kern/actions/runs/51581863631), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 21:13 | 2.8 MB | [kern-guition_7_v3-7c156d4.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2113_7c156d4/kern-guition_7_v3-7c156d4.zip) |

### Metal seed plates

- **Commit**: [`4d3f682`](https://github.com/BenHyun/Kern/commit/4d3f682c15198700f8de4f4b765b60fec95b105d) on `Guition_7`
- **What it contains**: adds **Back Up > Metal Plate** and **Load Mnemonic > From Metal Plate**.
- **Checked**: only in the simulator and automatic tests
- **Build log**: [run 51580678418](https://github.com/BenHyun/Kern/actions/runs/51580678418), ESP-IDF v6.1.1
- **Note**: Plates whose columns run from 1 to 2048 are read and shown wrong. Use a newer build for those.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 21:06 | 2.8 MB | [kern-guition_7_v3-4d3f682.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_2106_4d3f682/kern-guition_7_v3-4d3f682.zip) |

### QR codes marked by hand as dots

- **Commit**: [`6ec1a48`](https://github.com/BenHyun/Kern/commit/6ec1a48b1d4dd1e50e8444976643dc30b9aadeb3) on `Guition_7`
- **What it contains**: the QR scanner also reads a SeedQR marked as one dot per module.
- **Checked**: only in the simulator and automatic tests
- **Build log**: [run 51555538026](https://github.com/BenHyun/Kern/actions/runs/51555538026), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 18:33 | 2.7 MB | [kern-guition_7_v3-6ec1a48.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1833_6ec1a48/kern-guition_7_v3-6ec1a48.zip) |

### Camera rotation off by default

- **Commit**: [`638f14e`](https://github.com/BenHyun/Kern/commit/638f14ef13e6bf26113f3403dfb987c06d9c75d1) on `Guition_7`
- **What it contains**: shows the camera picture without the 180 degree turn.
- **Checked**: only in the simulator and automatic tests
- **Build log**: [run 51541396844](https://github.com/BenHyun/Kern/actions/runs/51541396844), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 17:08 | 2.7 MB | [kern-guition_7_v3-638f14e.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1708_638f14e/kern-guition_7_v3-638f14e.zip) |

### Checking the dice one by one

- **Commit**: [`7671d67`](https://github.com/BenHyun/Kern/commit/7671d6702d51ba8139ef77b18e28912568c45de6) on `Guition_7`
- **What it contains**: shows each die enlarged beside the number that was read, to confirm or correct it.
- **Checked**: only in the simulator and automatic tests
- **Build log**: [run 51531198876](https://github.com/BenHyun/Kern/actions/runs/51531198876), ESP-IDF v6.1.1
- **Note**: The camera picture is turned by 180 degrees, which was the wrong way round on the test board.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 16:02 | 2.7 MB | [kern-guition_7_v3-7671d67.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1602_7671d67/kern-guition_7_v3-7671d67.zip) |

### Dice scan on the 7-inch board

- **Commit**: [`da18635`](https://github.com/BenHyun/Kern/commit/da1863500871432b69142989c0c5be35305e9edf) on `Guition_7`
- **What it contains**: adds the dice scan to the 7-inch board and turns the camera picture by 180 degrees.
- **Checked**: the dice scan works on the 7-inch board
- **Build log**: [run 51527873586](https://github.com/BenHyun/Kern/actions/runs/51527873586), ESP-IDF v6.1.1
- **Note**: The camera picture was the wrong way round on the test board.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 15:39 | 2.7 MB | [kern-guition_7_v3-da18635.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1539_da18635/kern-guition_7_v3-da18635.zip) |

### First firmware for the 7-inch board

- **Commit**: [`cefe775`](https://github.com/BenHyun/Kern/commit/cefe7754ac63daff0366c2ee58be5f3dc5dd8fd5) on `Guition_7`
- **What it contains**: plain Kern with support for the JC1060P470C_I_W_Y. No dice scan yet.
- **Checked**: screen, touch and QR scanning work on the 7-inch board
- **Build log**: [run 51522904046](https://github.com/BenHyun/Kern/actions/runs/51522904046), ESP-IDF v6.1.1

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_7_v3` | 2026-12-24 15:07 | 2.7 MB | [kern-guition_7_v3-cefe775.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1507_cefe775/kern-guition_7_v3-cefe775.zip) |

### First version of the 7-inch branch, other boards

- **Commit**: [`cb7fbba`](https://github.com/BenHyun/Kern/commit/cb7fbba788a5be14104e52523aa220a30f9c1404) on `Guition_7`
- **What it contains**: plain Kern from the first version of the 7-inch branch.
- **Checked**: builds only
- **Build log**: [run 51521657458](https://github.com/BenHyun/Kern/actions/runs/51521657458), ESP-IDF v6.1.1
- **Note**: The run was stopped early, so only these boards were finished and there is no 7-inch firmware here.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `crowpanel` | 2026-12-24 14:59 | 2.7 MB | [kern-crowpanel-cb7fbba.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1459_cb7fbba/kern-crowpanel-cb7fbba.zip) |
| `wave_4b` | 2026-12-24 14:58 | 2.6 MB | [kern-wave_4b-cb7fbba.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1459_cb7fbba/kern-wave_4b-cb7fbba.zip) |
| `wave_7b` | 2026-12-24 14:57 | 2.6 MB | [kern-wave_7b-cb7fbba.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1459_cb7fbba/kern-wave_7b-cb7fbba.zip) |

### First dice scan, all boards

- **Commit**: [`a47f837`](https://github.com/BenHyun/Kern/commit/a47f837258974f2afa1bae82064093e07ae9e01f) on `Dice_Claude (deleted)`
- **What it contains**: reads 50 loose dice from one photo to make a mnemonic.
- **Checked**: only in the simulator and automatic tests
- **Build log**: [run 51512762807](https://github.com/BenHyun/Kern/actions/runs/51512762807), ESP-IDF v6.1.1
- **Note**: No support for the 7-inch Guition board.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `crowpanel` | 2026-12-24 14:02 | 2.7 MB | [kern-crowpanel-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-crowpanel-a47f837.zip) |
| `crowpanel_v3` | 2026-12-24 13:59 | 2.7 MB | [kern-crowpanel_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-crowpanel_v3-a47f837.zip) |
| `guition_43` | 2026-12-24 14:03 | 2.8 MB | [kern-guition_43-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-guition_43-a47f837.zip) |
| `guition_43_v3` | 2026-12-24 14:04 | 2.8 MB | [kern-guition_43_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-guition_43_v3-a47f837.zip) |
| `p4_pico` | 2026-12-24 14:02 | 2.7 MB | [kern-p4_pico-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-p4_pico-a47f837.zip) |
| `p4_pico_v3` | 2026-12-24 13:58 | 2.6 MB | [kern-p4_pico_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-p4_pico_v3-a47f837.zip) |
| `wave_35` | 2026-12-24 14:04 | 2.7 MB | [kern-wave_35-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_35-a47f837.zip) |
| `wave_35_v3` | 2026-12-24 13:58 | 2.6 MB | [kern-wave_35_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_35_v3-a47f837.zip) |
| `wave_43` | 2026-12-24 13:58 | 2.7 MB | [kern-wave_43-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_43-a47f837.zip) |
| `wave_43_v3` | 2026-12-24 13:59 | 2.7 MB | [kern-wave_43_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_43_v3-a47f837.zip) |
| `wave_4b` | 2026-12-24 13:58 | 2.6 MB | [kern-wave_4b-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_4b-a47f837.zip) |
| `wave_4b_v3` | 2026-12-24 14:04 | 2.6 MB | [kern-wave_4b_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_4b_v3-a47f837.zip) |
| `wave_5` | 2026-12-24 13:57 | 2.7 MB | [kern-wave_5-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_5-a47f837.zip) |
| `wave_5_v3` | 2026-12-24 14:03 | 2.7 MB | [kern-wave_5_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_5_v3-a47f837.zip) |
| `wave_7b` | 2026-12-24 13:58 | 2.7 MB | [kern-wave_7b-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_7b-a47f837.zip) |
| `wave_7b_v3` | 2026-12-24 14:03 | 2.7 MB | [kern-wave_7b_v3-a47f837.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1404_a47f837/kern-wave_7b_v3-a47f837.zip) |

### Earlier dice scanner, automatic

- **Commit**: [`46dde53`](https://github.com/BenHyun/Kern/commit/46dde5324f609fc28893d563eb3e811f97968131) on `feature/dice-camera-auto (deleted)`
- **What it contains**: an earlier dice scanner, replaced by the one in `a47f837`.
- **Checked**: builds only
- **Build log**: [run 51507562804](https://github.com/BenHyun/Kern/actions/runs/51507562804), ESP-IDF v6.1.1
- **Note**: Needs a dark background and gaps between the dice.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_43_v3` | 2026-12-24 13:21 | 2.7 MB | [kern-guition_43_v3-46dde53.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1321_46dde53/kern-guition_43_v3-46dde53.zip) |

### Earlier dice scanner, first version

- **Commit**: [`567ddce`](https://github.com/BenHyun/Kern/commit/567ddce0d3253caad03e671f7714be03388e09d8) on `feature/dice-camera-scan (deleted)`
- **What it contains**: the first attempt at reading dice with the camera, replaced by the one in `a47f837`.
- **Checked**: builds only
- **Build log**: [run 51501946079](https://github.com/BenHyun/Kern/actions/runs/51501946079), ESP-IDF v6.1.1
- **Note**: The run was stopped early, so only this board was finished.

| Board | Built (KST) | Size | Download |
|---|---|---|---|
| `guition_43_v3` | 2026-12-24 12:58 | 2.7 MB | [kern-guition_43_v3-567ddce.zip](https://github.com/BenHyun/Kern/raw/firmware/2026-12-24_1258_567ddce/kern-guition_43_v3-567ddce.zip) |
