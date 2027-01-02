<p align="center">
  <img src="branding/kern_logo_with_text_dark_bg.png" alt="Kern" width="400">
</p>

<p align="center">
  <a href="https://odudex.github.io/Kern/"><b>Website</b></a> ·
  <a href="https://odudex.github.io/Kern/flash/"><b>Web Flasher</b></a> ·
  <a href="https://t.me/kern_custody"><b>Telegram</b></a> ·
  <a href="ROADMAP.md"><b>Roadmap</b></a>
</p>

## What this fork adds

This fork adds the features below to the original [odudex/Kern](https://github.com/odudex/Kern). **Unless noted otherwise, the code is on the [`Guition_7`](https://github.com/BenHyun/Kern/tree/Guition_7) branch ([PR 3](https://github.com/BenHyun/Kern/pull/3)) and has not been merged into `master` yet.** The test board is the 7-inch Guition JC1060P470C_I_W_Y, built as `guition_7_v3`.

| Feature | Checked |
|---|---|
| 7-inch board: screen, touch, QR scanning | On the board |
| Reading 50 dice from one photo | On the board |
| Reading blank plates with the camera | On the board with example pictures; a really punched plate is read since commit 21; scratched ones since commit 22, unless the shadows are strong |
| Guide pages before the camera | On the board |
| QR codes punched as dents in metal, or marked as dots | On the board with a punched 21x21 code; 25x25 and 29x29 only in automatic tests |
| One-by-one dice check, metal plates, blank plate backup | Only in the simulator and automatic tests |
| Mnemonics on a USB smart card ([`Guition_7_SmartCard`](https://github.com/BenHyun/Kern/tree/Guition_7_SmartCard) branch) | Only with simulated readers and cards |
| Calculator cover ([`Guition_7_SmartCard`](https://github.com/BenHyun/Kern/tree/Guition_7_SmartCard) branch) | Only in the simulator and automatic tests |
| Kern and Goldfish on one board ([`Guition_7_SmartCard`](https://github.com/BenHyun/Kern/tree/Guition_7_SmartCard) branch) | On the board |
| USB sticks, also with BitLocker: reading text and Excel, encrypted backup ([`Guition_7_USB`](https://github.com/BenHyun/Kern/tree/Guition_7_USB) branch) | Reading a stick locked with BitLocker: on the board. Backup to a stick: only with a simulated one |
| Erasing a whole SD card ([`Guition_7_USB`](https://github.com/BenHyun/Kern/tree/Guition_7_USB) branch) | Only in the simulator and with pretend cards |

To build one yourself, open [Build firmware](https://github.com/BenHyun/Kern/actions/workflows/build-firmware.yml), choose **Run workflow** and what to build: Kern, Goldfish, or both in one ZIP. The ZIP is at the bottom of the finished run.

Ready-built firmware of every version, with its commit, build time and description, is on the [`firmware`](https://github.com/BenHyun/Kern/tree/firmware) branch.

> This is test firmware. Do not use it for wallets that hold real funds.

### Commit by commit

Oldest first. Commits 1 to 12 are from 2026-12-24, 13 and 14 from 2026-12-25, 15 to 19 from 2026-12-27, the later ones from 2026-12-28 and 2026-12-29, 34 and 35 from 2027-01-01, 36 from 2027-01-02.

1. **Read 50 dice from one photo to make a mnemonic** ([`a47f837`](https://github.com/BenHyun/Kern/commit/a47f837258974f2afa1bae82064093e07ae9e01f))<br>
   Adds a camera button to the dice page. It reads only the top faces of dice that lie scattered or touch each other, and leaves out the dots on their sides. The numbers are shown on the photo, where each one can be corrected, removed or added; uncertain dice are orange. Rolls are used in the order they lie, never sorted by value, which would lose entropy.<br>
   Main files: `main/utils/dice_detect.c`, `main/pages/new_mnemonic/dice_scan.c`
2. **Support the 7-inch Guition board** ([`c2cfd96`](https://github.com/BenHyun/Kern/commit/c2cfd9698c8ee3a07e5f5b5b73918da1771497ba))<br>
   Adds the JC1060P470C_I_W_Y (1024x600) as the board `guition_7`, with a JD9165 LCD, GT911 touch and an OV02C10 camera. The vendor ships two different LCDs, so `guition_7_old` covers the older one.<br>
   Main files: `components/guition_7`, `boards.json`
3. **Build only `guition_7_v3` (temporary)** ([`cefe775`](https://github.com/BenHyun/Kern/commit/cefe7754ac63daff0366c2ee58be5f3dc5dd8fd5))<br>
   Leaves the other boards out of the automatic builds to get test firmware sooner. To be reverted before merging into `master`.<br>
   Main files: `.github/workflows/test-all-builds.yml`
4. **Turn the 7-inch camera picture by 180 degrees** ([`720f5cf`](https://github.com/BenHyun/Kern/commit/720f5cfbf00b4e74aa86a77d52b990076517db58))<br>
   Rotates the picture shown on the screen. QR codes are still read from the original frame. Commit 638f14e later turned this off by default.<br>
   Main files: `main/utils/camera_pipeline.c`, `main/Kconfig.projbuild`
5. **Merge the dice scan into the 7-inch branch** ([`85844c5`](https://github.com/BenHyun/Kern/commit/85844c5df1ceb28f3e2a42d6ff0492cf6432f9b2))<br>
   Brings the dice reading from the `Dice_Claude` branch into `Guition_7`.
6. **Turn the dice photo the same way as the preview** ([`da18635`](https://github.com/BenHyun/Kern/commit/da1863500871432b69142989c0c5be35305e9edf))<br>
   The photo taken of the dice is now shown the same way up as the live preview.<br>
   Main files: `main/pages/new_mnemonic/dice_scan.c`
7. **Check the dice one by one** ([`7671d67`](https://github.com/BenHyun/Kern/commit/7671d6702d51ba8139ef77b18e28912568c45de6))<br>
   Shows each die enlarged from the photo beside the number that was read, to confirm it or correct it by hand before moving to the next.<br>
   Main files: `main/pages/new_mnemonic/dice_scan.c`
8. **Turn the camera rotation off by default** ([`638f14e`](https://github.com/BenHyun/Kern/commit/638f14ef13e6bf26113f3403dfb987c06d9c75d1))<br>
   The rotated picture was the wrong way round on the board. The rotation remains available as a build option.<br>
   Main files: `main/Kconfig.projbuild`
9. **Read QR codes marked by hand as dots** ([`6ec1a48`](https://github.com/BenHyun/Kern/commit/6ec1a48b1d4dd1e50e8444976643dc30b9aadeb3))<br>
   The gaps between the dots keep a normal decoder from finding the code. The dots are fitted to a grid and drawn again as a clean QR code, which is then decoded. Works with codes of 21, 25 and 29 modules a side.<br>
   Main files: `main/qr/dot_qr.c`
10. **Back up to and read metal seed plates** ([`4d3f682`](https://github.com/BenHyun/Kern/commit/4d3f682c15198700f8de4f4b765b60fec95b105d))<br>
   Supports plates that keep each word as a number from 1 to 2048, marked as binary dots. **Back Up > Metal Plate** shows which dots to mark. **Load Mnemonic > From Metal Plate** reads a plate with the camera and lets each row be compared with the photo and corrected.<br>
   Main files: `main/utils/seed_plate.c`, `main/pages/load_mnemonic/plate_scan.c`, `main/pages/home/backup/mnemonic_plate.c`
11. **Support metal plates with the columns reversed** ([`7c156d4`](https://github.com/BenHyun/Kern/commit/7c156d4a25c4edc1186198176bc9aaf160a74eef))<br>
   Also reads plates whose columns run from 1 to 2048. The order in which the words and checksum make sense is chosen, and the backup page has a button to switch the order.<br>
   Main files: `main/utils/seed_plate.c`
12. **Backup page for blank plates** ([`f49ea51`](https://github.com/BenHyun/Kern/commit/f49ea51e9e5c119f49065601a430e7884cda1bef))<br>
   **Back Up > Blank Plate** shows the dots to punch on a plate without squares. 25 guide dots along the top and left edges take the place of the grid lines. 24 words are split over two plates. The next commit adds reading it with the camera.<br>
   Main files: `main/pages/home/backup/mnemonic_plate.c`, `main/ui/word_grid.c`
13. **Reading blank plates with the camera** ([`1cb2aee`](https://github.com/BenHyun/Kern/commit/1cb2aee2cd35c5b04e8c05a6b55fca09a7eec1f9))<br>
   **Load Mnemonic > From Blank Plate** reads the layout from the previous commit. The 25 guide dots show where every square is, so punches that are slightly off are still read. Holes and dents both work, held any way up. 24 words are read off two plates, and the checksum tells which one comes first. Every row can be compared with the photo and corrected.<br>
   Main files: `main/utils/guide_dots.c`, `main/utils/seed_plate.c`, `main/pages/load_mnemonic/plate_scan.c`
14. **Show what to prepare before the camera starts** ([`b3ea075`](https://github.com/BenHyun/Kern/commit/b3ea075e6b34b41b693ecdf8ada2b17d53baa2dc))<br>
   The dice scan, **From Metal Plate** and **From Blank Plate** first show a picture of what they read and how to prepare it. A tap goes on to the camera. The two plate pages point to each other, because one is easily taken for the other.<br>
   Main files: `main/pages/shared/photo_guide.c`, `tools/guide_photos`
15. **Keep crash output off in every build** ([`47b8f1e`](https://github.com/BenHyun/Kern/commit/47b8f1e6c4d929eb0335af88dceefe8d962f2cf4))<br>
   After a crash, the firmware restarts without printing or storing memory, which could hold a seed. The build stops with an error if that output is ever turned on.<br>
   Main files: `sdkconfig.defaults`, `main/CMakeLists.txt`
16. **Mnemonics on a smart card** ([`10601dc`](https://github.com/BenHyun/Kern/commit/10601dce6b96cb62dad4c705b2e8f5a42a62b9a5), on the `Guition_7_SmartCard` branch)<br>
   **Back Up > Save to Smart Card** and **Load Mnemonic > From Smart Card** write, read and erase mnemonics on a card in a USB reader. The card needs the open source [SeedKeeper](https://github.com/Toporin/Seedkeeper-Applet) program, which protects them with a PIN. What is saved is read back and compared. A passphrase is not saved. Not tested with a real reader and card yet.<br>
   Main files: `main/smartcard`, `main/pages/shared/smartcard_page.c`
17. **Install SeedKeeper on a blank card without a computer** ([`fca9b70`](https://github.com/BenHyun/Kern/commit/fca9b705546c2aa2313c9decd3530a293e9bae33), on the `Guition_7_SmartCard` branch)<br>
   When the card in the reader is blank, Kern offers to install SeedKeeper from its published file, `SeedKeeper-v0.2-0.1.cap`, on the SD card. It takes no other file. A card with other keys than the usual ones is left alone, because repeated wrong attempts can destroy a card. The result was compared with the installer used on computers (GlobalPlatformPro) on a simulated card. Not tested with a real card yet.<br>
   Main files: `main/smartcard/globalplatform.c`, `main/smartcard/seedkeeper_install.c`, `main/pages/shared/smartcard_page.c`
18. **Install with the card seller's keys** ([`2f7c701`](https://github.com/BenHyun/Kern/commit/2f7c701fe0ae142e2e1628caf4c52f8746ff1b0e), on the `Guition_7_SmartCard` branch)<br>
   Some blank cards come with keys of their own. Kern takes them from a file named `card-keys.txt` on the SD card, with one line for the ENC key and one for the MAC key. Without the file, it uses the publicly known keys. Not tested with a real card yet.<br>
   Main files: `main/smartcard/card_keys.c`, `main/smartcard/globalplatform.c`
19. **Show the keys before installing** ([`86ee6d3`](https://github.com/BenHyun/Kern/commit/86ee6d360b4a80ef2d2112d25245326813e3db6a), on the `Guition_7_SmartCard` branch)<br>
   Before SeedKeeper is installed, Kern shows the keys it is about to use, so that they can be compared with the seller's message.<br>
   Main file: `main/pages/shared/smartcard_page.c`
20. **Hide the device behind a calculator** ([`89b3301`](https://github.com/BenHyun/Kern/commit/89b3301c848e25da6d1de80ddf3ad3a3e06bcd85), on the `Guition_7_SmartCard` branch)<br>
    Off by default (Settings > Security > Calculator Cover). A working calculator takes the place of the logo at start, the screensaver and the lock face. A code of 4 to 9 digits chosen by the owner, followed by `=`, opens the device, to its PIN if one is set. It only hides the device; the PIN protects it.<br>
    Main files: `main/pages/cover.c`, `main/pages/login/cover_settings.c`, `main/utils/calc.c`, `main/pages/session_lock.c`
21. **Read really punched blank plates in dull or blurred photos** ([`6605435`](https://github.com/BenHyun/Kern/commit/66054354294a39c5fc3fcbc2ab2f288fae9ff359), on the `Guition_7_SmartCard` branch)<br>
    Punched dents are dark on one side and shining on the other, so they were lost as soon as a photo was a little blurred or dull, or the plate small in it. Kern now looks for whatever stands out from the plate around it, at four sizes, and leaves out scratches and edges. Squares where the sizes disagree are shown as uncertain. Not confirmed on the board yet.<br>
    Main file: `main/utils/seed_plate.c`

22. **Read scratched blank plates and correct the dots on the photo** ([`f6ecff1`](https://github.com/BenHyun/Kern/commit/f6ecff1d00938d67db32df8e395047a71af9b78e), on the `Guition_7_SmartCard` branch)<br>
    Scratches stand out from the plate as punched dents do. Every place is now also compared with what the guide dots of the same photo look like, which scratches do not. The **Photo** button shows the photo straightened, with a green ring around each dot read, orange where Kern is not sure and red where a guide dot is missing. A tap adds or removes a dot. When no plate is found, four rings are dragged to its corners on the photo and it is read from there. Confirmed on the board, unless the shadows are strong.<br>
    Main files: `main/utils/seed_plate.c`, `main/pages/load_mnemonic/plate_photo.c`, `main/pages/load_mnemonic/plate_scan.c`

23. **Template for punching a blank plate** ([`61498aa`](https://github.com/BenHyun/Kern/commit/61498aa31306109058d4256748161258102fb74a))<br>
    [A PDF to print](https://github.com/BenHyun/Kern/raw/Guition_7/docs/blank-plate-template.pdf) with six grids of 50x50 mm to cut out and stick on a plate, so that every punch lands in its square. The second page explains how to use them, in Korean.<br>
    Main file: `docs/blank-plate-template.pdf`

24. **Show where to get the template** ([`1e3008b`](https://github.com/BenHyun/Kern/commit/1e3008b88ce36911d431caad03a97c7e5fd7841f), on the `Guition_7_SmartCard` branch)<br>
    The two **Blank Plate** pages have a **Get template** button that shows the address of the PDF, also as a QR code, and how to print it at its real size. Worked on the board, and removed again in commit 25.<br>
    Main file: `main/pages/shared/plate_template.c`

25. **Remove the template button** ([`f120a93`](https://github.com/BenHyun/Kern/commit/f120a93c234ef9661a84115eb60efbbcf2a9d2dd), on the `Guition_7_SmartCard` branch)<br>
    Takes the **Get template** button of commit 24 out again to keep the two pages simple. The PDF of commit 23 stays where it is.<br>
    Main files: `main/pages/shared/photo_guide.c`, `main/pages/home/backup/mnemonic_plate.c`
26. **Read QR codes punched as dents in metal** ([`91a9fce`](https://github.com/BenHyun/Kern/commit/91a9fce217d85d789c252bc2b0d5e75765886dbe), on the `Guition_7_SmartCard` branch)<br>
    The reader of commit 9 only found dark dots. A dent is half dark and half shining, so a punched steel plate was not read. Dots are now also found by how much they stand out from the metal, and each one is compared with the fixed patterns of the same QR code, which leaves out scratches. The plate should fill most of the picture. Compare the words afterwards: a compact SeedQR has no checksum of its own.<br>
    Main files: `main/qr/dot_qr.c`, `main/utils/blob_grid.c`
27. **Share the board with Goldfish** ([`664bbeb`](https://github.com/BenHyun/Kern/commit/664bbeb8a1dff9b6bfcbd5724086d1de43be765f), on the `Guition_7_SmartCard` branch)<br>
    An optional build that has Kern and the 7-inch port of [Goldfish](https://github.com/BenHyun/goldfish) in one flash. Kern always starts first; after the calculator and the PIN it asks which of the two to use, and starts Goldfish for one start only. Unplugging the board leads back to Kern. Settings and stored files stay where they were, and updates from the SD card leave Goldfish alone. Without `sdkconfig.dual` the firmware is the same as before.<br>
    Main files: `main/core/dual_boot.c`, `main/pages/firmware_choice.c`, `partitions_dual.csv`, `scripts/bundle_dual.sh`
28. **Let the update tests build without a project configuration** ([`9e5e82b`](https://github.com/BenHyun/Kern/commit/9e5e82b428923ae46a5226e2880af13cb0b974b9), on the `Guition_7_SmartCard` branch)<br>
    The automatic tests of the update code stopped compiling with commit 27. Only the tests change, the firmware is the same.<br>
    Main file: `main/core/test/stubs/sdkconfig.h`
29. **Offer Goldfish on the first menu too** ([`0c12a3a`](https://github.com/BenHyun/Kern/commit/0c12a3add52be0338774305636561f68e4ad4804), on the `Guition_7_SmartCard` branch)<br>
    Adds **Switch to Goldfish** to Kern's first menu, the counterpart of **Switch to Kern** in Goldfish. It asks, then restarts. Neither is shown in the builds that have only one of the two.<br>
    Main files: `main/pages/login/login.c`, `main/pages/firmware_choice.c`
30. **Check on a PC whether an erased seed is gone** ([`0dced78`](https://github.com/BenHyun/Kern/commit/0dced788a94095e2bd6f900be88cf5e64e2f92e9), on the `Guition_7_SmartCard` branch)<br>
    A Windows program that makes a random test seed, and looks for it in the RAM of the running board before and after erasing. Works with Kern and Goldfish; the firmware is the same. It works on the 7" board.<br>
    Main files: `tools/seed_check/`, `.github/workflows/seed-check.yml`
31. **Explain the seed check step by step** ([`c2fe366`](https://github.com/BenHyun/Kern/commit/c2fe366fdb525a06fe34e0a6e95c155b77c1aebc), on the `Guition_7_SmartCard` branch)<br>
    A manual in Korean with pictures: getting the program, loading the test seed, both checks, and what to do when the board doesn't connect.<br>
    Main file: `tools/seed_check/MANUAL.ko.md`
32. **Make the long seed check easier to follow** ([`f44a501`](https://github.com/BenHyun/Kern/commit/f44a50178ae2f8e1acc3cc8a9b584ce332e57300), on the `Guition_7_SmartCard` branch)<br>
    The program is in English, says in red that a check takes more than 10 minutes, shows the time left, and has a **Stop** button that lets the board run on.<br>
    Main files: `tools/seed_check/page.html`, `tools/seed_check/seed_check.py`
33. **Show what the seed check found** ([`ee302b4`](https://github.com/BenHyun/Kern/commit/ee302b46733d688e6d9d43dc36263491b60d1718), on the `Guition_7_SmartCard` branch)<br>
    Each place in memory is listed with the value found there and the words it stands for, instead of addresses only.<br>
    Main files: `tools/seed_check/seeds.py`, `tools/seed_check/page.html`
34. **Read USB sticks, also locked with BitLocker, and back up to them** ([`f65c042`](https://github.com/BenHyun/Kern/commit/f65c0421057a8ee62a94a585e37262e3b3775c35), on the [`Guition_7_USB`](https://github.com/BenHyun/Kern/tree/Guition_7_USB) branch)<br>
   **Load Mnemonic > From USB Stick** opens a stick with FAT32 or exFAT. One locked with BitLocker asks for its password on Kern and is only read, never written to. Text files and Excel workbooks (`.xlsx`) are shown, a workbook one sheet at a time, and a mnemonic in them can be loaded after its fingerprint is compared with the one in the file. What is read stays in RAM and is overwritten when it is closed, the stick is pulled out or the session locks. **Back Up > Save to USB Stick** writes an encrypted backup to a plain stick. NTFS and `.xls` are not supported. Commit [`638020c`](https://github.com/BenHyun/Kern/commit/638020caff51e21f39d60b3d699def75237fe8af) only lets its tests build with mbedTLS 3. Not tried on the board yet.<br>
   Main files: `main/usb_stick`, `main/pages/shared/usb_stick_page.c`, `components/stick_fat`
35. **USB backups: a typed file name, and the fingerprint inside** ([`25a82c0`](https://github.com/BenHyun/Kern/commit/25a82c098f22479e85e5cadd2fac9489d33938cc), on the `Guition_7_USB` branch)<br>
   **Save to USB Stick** always asks for the name of the file. The wallet's master fingerprint is saved with the words, inside the encryption, and is compared when they are loaded; with a passphrase it is that wallet's fingerprint. Files without one still load. Older Kern versions and other programs for the same encryption format do not read the words of the new files.<br>
   Main files: `main/qr/seedqr.c`, `main/pages/shared/usb_stick_page.c`, `main/pages/shared/kef_encrypt_page.c`
36. **Erase a whole SD card** ([`7c39cb4`](https://github.com/BenHyun/Kern/commit/7c39cb4970a4c1aec2470e53312e9619b2a5b80f), on the `Guition_7_USB` branch)<br>
   **Settings > Erase SD Card** clears everything on the card in the slot, whatever it is formatted with, after a blinking warning. The card's own erase command is used, and places all over the card are read back to see that they are blank. If they are not, the whole card is overwritten, which can take hours on a large card and can be stopped. The card is then formatted with FAT32. Flash cards keep spare areas that no device can reach, so only destroying a card is certain.<br>
   Main files: `components/sd_card/src/sd_erase.c`, `components/sd_card/src/sd_card.c`, `main/pages/settings/erase_sd_page.c`

---

Kern is a research and development project exploring what new hardware can do for Bitcoin self-custody. It takes the form of an air-gapped signing device on the ESP32-P4: the chip has no radio, so keys are generated and used on hardware that physically cannot reach a network. Transactions cross the air gap as QR codes or over an SD card.

The goal is to raise the bar for what a self-custody signer can be: in reliability, security and user experience. Kern explores new silicon, new interfaces, and new backup and signing workflows, implements them, tests them and documents them in the open, so that what works here can be picked up by any project. Kern is a research platform and intends to stay one; it is not on a path to becoming a product.

It signs PSBTs for single-sig, multisig and miniscript policies on both native segwit and taproot, built on [libwally](https://github.com/ElementsProject/libwally-core/), the same core library used by Blockstream Jade.

<p align="center">
  <a href="https://odudex.github.io/Kern/#screens"><img src="https://odudex.github.io/Kern/screens/wave_5/psbt-review.png" alt="Transaction review on the 5-inch board: a flow diagram from inputs to outputs, then the self-transfer, change, spends and fee" width="300"></a>
  <br>
  <sub>A testnet transaction under review, rendered by the simulator from the current <code>master</code>. <a href="https://odudex.github.io/Kern/#screens">More screenshots</a></sub>
</p>

> **Warning:** Kern is a research and development project, built for experimentation and testnet use. It has not been audited and secure boot is not enabled by default; builds are unvetted development snapshots. Any mainnet use is entirely at your own risk. The project makes no security guarantees.

## Hardware

Kern supports five Waveshare ESP32-P4 boards, one Elecrow CrowPanel board, one Guition board, and the display-less Waveshare ESP32-P4-Pico paired with a Waveshare DSI display:

| Board | Display | Touch | Camera |
|-------|---------|-------|--------|
| [ESP32-P4-WiFi6-Touch-LCD-4B](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-4b.htm) (`wave_4b`) | 720x720 MIPI DSI | GT911 | sold separately, OV5647 with autofocus recommended |
| [ESP32-P4-WiFi6-Touch-LCD-3.5](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-3.5.htm) (`wave_35`) | 320x480 SPI | FT5x06 | OV5647, included |
| [ESP32-P4-WiFi6-Touch-LCD-5](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-5.htm) (`wave_5`) | 720x1280 MIPI DSI | GT911 | OV5647, included |
| [ESP32-P4-WiFi6-Touch-LCD-4.3](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-4.3.htm) (`wave_43`) | 480x800 MIPI DSI | GT911 | OV5647, included |
| [ESP32-P4-WiFi6-Touch-LCD-7B](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-7b.htm) (`wave_7b`) | 1024x600 MIPI DSI | GT911 | OV5647, sold separately |
| [CrowPanel Advanced 10.1" ESP32-P4](https://github.com/Elecrow-RD/CrowPanel-Advanced-10.1inch-ESP32-P4-HMI-AI-Display-1024x600-IPS-Touch-Screen) and 7" siblings (`crowpanel`) | 1024x600 MIPI DSI | GT911 | SC2336, included |
| [ESP32-P4-Pico](https://www.waveshare.com/esp32-p4-pico.htm) (`p4_pico`) with a [5-DSI-TOUCH-A](https://www.waveshare.com/wiki/5-DSI-TOUCH-A) | 720x1280 MIPI DSI, sold separately | GT911, on the display | sold separately, OV5647 |
| [Guition JC4880P443C_I_W](https://github.com/guitionofficial/P4-series) (`guition_43`) | 480x800 MIPI DSI | GT911 | OV02C10, included |

ESP32-P4 does not contain radio (WiFi, BLE), but the Touch-LCD, CrowPanel and Guition boards have a radio in a secondary chip (ESP32-C6 mini). The ESP32-P4-Pico has no radio chip at all; it is the first radio-less target. It drives Waveshare's 5-DSI-TOUCH-A, the same HX8394 panel as the ESP32-P4-WiFi6-Touch-LCD-5, over the 22-pin cable included with the display; the display also needs 5 V from the Pico's header.

A MIPI CSI camera module is required for all boards. Kern ships drivers for the OV5647 and SC2336 sensors and probes for whichever one is attached at boot, so either sensor works on any board. The 4B is the one board sold without a camera: pair it with an OV5647 module carrying a DW9714 voice coil motor, which is the only combination that gets autofocus. The Guition board is the exception to the shared drivers: its OV02C10 has a driver of its own, and its image carries only that one. Its camera ships facing the front and has to be turned to face the back; Kern flips the picture to match.

### Enclosures

3D-printable enclosures for several of these boards live in their own repository, [P4Enclosures](https://github.com/odudex/P4Enclosures), with one folder per board named after its Kern target. The FreeCAD designs that used to be in this repository's `enclosures/` folder are kept there under `FreeCAD_legacy/`.

## Prerequisites

Kern targets [ESP-IDF v6.1.1](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32p4/get-started/index.html). Install it for the `esp32p4` target:

```bash
git clone --depth 1 --recurse-submodules --shallow-submodules -b v6.1.1 https://github.com/espressif/esp-idf.git ~/esp/esp-idf
~/esp/esp-idf/install.sh esp32p4
. ~/esp/esp-idf/export.sh
```

For formatting, host tests, and the desktop simulator, Nix users can enter the development shell:

```bash
nix develop
```

The Nix shell intentionally provides host tools only. Firmware builds still require the separate ESP-IDF v6.1.1 installation above; `just build` uses an existing `IDF_PATH` or falls back to `~/esp/esp-idf`.

## Build

### Cloning the Repository

This project uses git submodules. You have two options:

#### Option 1: Clone with submodules (Recommended)

When cloning the project for the first time, make sure to clone it recursively to include all submodules:

```bash
git clone --recursive https://github.com/odudex/Kern.git
```

#### Option 2: Initialize submodules after cloning

If you've already cloned the repository without the `--recursive` flag, you can initialize and update the submodules with:

```bash
git submodule update --init --recursive
```

### Building the Project

Build with [just](https://github.com/casey/just) (recommended) or `idf.py` directly. All `just` commands accept a board parameter, one of `wave_4b` (default), `wave_35`, `wave_5`, `wave_43`, `crowpanel`, `wave_7b`, `p4_pico`, or `guition_43`:

```bash
just build              # Build for wave_4b (default)
just build wave_35      # Build for wave_35
just build wave_5       # Build for wave_5
just build wave_43      # Build for wave_43
just build p4_pico      # Build for the ESP32-P4-Pico + 5-DSI-TOUCH-A
just build guition_43   # Build for the Guition JC4880P443C_I_W
just build crowpanel    # Build for CrowPanel 7" / 10.1"
just build wave_7b      # Build for wave_7b
just flash wave_5       # Flash for wave_5
just monitor            # Serial monitor
just clean              # Wipe all build_<board> dirs + sdkconfig
```

ESP32-P4 chip revision v3.x needs its own image: ESP-IDF builds for either v0.x/v1.x or v3.x silicon, never both. Append `_v3` to any board (`just build wave_43_v3`, `just flash wave_43_v3`) to build with the `sdkconfig.rev3` overlay into `build_<board>_v3/`. The web flasher reads the chip revision on connect and picks the matching build.

Published releases are built by `scripts/release.sh`, which runs `just build-secure <board>` for every board, into `build_secure_<board>/`. That adds two overlays: `sdkconfig.release` (WARN-level logs, a silent reboot on panic instead of a register and stack dump, silent assertions) and `sdkconfig.secure` (a bootloader that verifies the app, the Secure Boot menu, anti-rollback). The release zip carries the frozen bootloader from `kern_secure_boot/bootloaders/`, not the one that build produces. `just build-release <board>` applies only the release overlay and keeps a plain bootloader, to reproduce release logging and panic behaviour on a development board; `just build` is the development configuration.

Or using `idf.py` directly:

```bash
# wave_4b
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.wave_4b' build

# wave_35
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.wave_35' build

# wave_5
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.wave_5' build

# wave_43
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.wave_43' build

# p4_pico
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.p4_pico' build

# guition_43
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.guition_43' build

# crowpanel (7" / 10.1")
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.crowpanel' build

# wave_7b
idf.py -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.wave_7b' build
```

> **Note:** `just` builds each board into its own `build_<board>/` directory, so switching boards needs no clean. The raw `idf.py` commands above share the default `build/` directory and `sdkconfig`: run `idf.py fullclean && rm sdkconfig` when switching boards that way.

> **Note:** The first build auto-generates `dev_signing_key.pem` (gitignored) and every build is signed with it. This is required to boot: the firmware refuses to run unsigned images. This key is a per-clone development key that carries no trust and never leaves your machine. Official releases are signed offline with the project's release key instead, so a self-built device only accepts SD-card updates built from the same clone; flash releases over USB.

### Desktop Simulator

The simulator renders the full LVGL UI in an SDL2 window, matching each board's resolution:

```bash
just sim                # Run simulator as wave_4b (720x720) with webcam (V4L2)
just sim wave_35        # Run simulator as wave_35 (320x480)
just sim wave_5         # Run simulator as wave_5 (720x1280)
just sim wave_43        # Run simulator as wave_43 (480x800)
just sim p4_pico        # Run simulator as p4_pico (720x1280)
just sim guition_43     # Run simulator as guition_43 (480x800)
just sim crowpanel      # Run simulator as crowpanel (1024x600)
just sim wave_7b        # Run simulator as wave_7b (1024x600)
just sim-build wave_35  # Build only
just sim-clean          # Remove simulator build artifacts
just sim-reset          # Wipe simulator data (factory reset)
just sim-qr IMG         # Run with a QR image
just sim-no-cam         # Run without camera
just sim-screenshots    # Render UI screenshots into site/screens
```

Switching simulator boards also requires `just sim-clean` first. See [simulator/README.md](simulator/README.md) for details.

### Full Clean

After updating ESP-IDF or switching branches with significant build changes, do a full clean to avoid stale artifacts:

```bash
idf.py fullclean
rm sdkconfig
idf.py set-target esp32p4
idf.py build
```

### Build Options

#### Enable/disable Auto-focus

To enable camera auto-focus, enable camera focus motor on menuconfig:

```
CONFIG_CAM_MOTOR_DW9714=y
CONFIG_CAMERA_OV5647_ENABLE_MOTOR_BY_GPIO0=y
```

## Web Flasher

The easiest way to flash Kern is the browser-based flasher, which requires no local toolchain. It works in **Google Chrome** or **Microsoft Edge** (version 89+) via the Web Serial API.

**Live flasher:** https://odudex.github.io/Kern/flash/

The flasher offers two modes:
- **Latest CI Build**: fetches firmware built by the most recent `master` push directly from the site and flashes it to the selected board.
- **Custom ZIP Bundle**: accepts a `firmware-<board>.zip` artifact downloaded from the [Actions tab](../../actions) to flash any PR or older build.

> **Warning:** CI builds are unvetted development snapshots from a research project. Secure boot is not enabled. Flash them for experimentation and testnet use; any mainnet use is entirely at your own risk.

> **Note:** The project site and flasher are deployed automatically on every successful push to `master`, from `site/` in this repository. To enable it for your fork, go to **Settings → Pages** and set the source to **GitHub Actions**. To preview the site locally, run `just site` and open http://localhost:8000. Web Serial works on localhost, so you can flash a real board from the local copy.

## Flashing CI Build Artifacts

Every pull request and push to `master` produces a firmware artifact for each supported board via the **Test All Builds** workflow. These builds are useful for testing unreleased changes without setting up a local toolchain.

### Requirements

- Python 3
- USB cable connected to the board

### Steps

1. Open the **Actions** tab of the repository on GitHub and select the workflow run you want.

2. Scroll to the **Artifacts** section at the bottom of the run summary and download the zip for your board (e.g. `firmware-wave_4b`).

3. Unzip the package:

   ```bash
   unzip firmware-wave_4b.zip -d firmware-wave_4b
   cd firmware-wave_4b
   ```

   The zip contains, among other files:
   - `bootloader.bin`: bootloader
   - `partition-table.bin`: partition table
   - `ota_data_initial.bin`: OTA data partition
   - `kern.bin`: application firmware
   - `flasher_args.json` / `flash_args`: pre-computed flash offsets

4. Create a Python virtual environment and install esptool:

   ```bash
   python3 -m venv venv
   source venv/bin/activate
   pip install esptool
   ```

5. Flash using the pre-computed offsets from `flash_args`:

   ```bash
   esptool --chip esp32p4 --baud 460800 write-flash $(cat flash_args)
   ```

   > **Note:** Artifacts built before September 2026 ship a `flash_args` that still points at the `bootloader/` and `partition_table/` build subdirectories, which the flat zip does not contain. For those, pass the offsets explicitly:
   >
   > ```bash
   > esptool --chip esp32p4 --baud 460800 write-flash --flash-mode dio --flash-freq 80m --flash-size keep 0x2000 bootloader.bin 0x10000 partition-table.bin 0x1e000 ota_data_initial.bin 0x20000 kern.bin
   > ```

## Flashing Pre-releases

Pre-release firmware is provided **for research and testing purposes only**. Any mainnet use is entirely at your own risk.

### Supported Devices

| Device | Board | Display |
|--------|-------|---------|
| `wave_4b` | Waveshare ESP32-P4-WiFi6-Touch-LCD-4B | 720x720 MIPI DSI |
| `wave_35` | Waveshare ESP32-P4-WiFi6-Touch-LCD-3.5 | 320x480 SPI |
| `wave_5` | Waveshare ESP32-P4-WiFi6-Touch-LCD-5 | 720x1280 MIPI DSI |
| `wave_43` | Waveshare ESP32-P4-WiFi6-Touch-LCD-4.3 | 480x800 MIPI DSI |
| `crowpanel` | CrowPanel Advanced 7" / 10.1" ESP32-P4 | 1024x600 MIPI DSI |
| `wave_7b` | Waveshare ESP32-P4-WiFi6-Touch-LCD-7B | 1024x600 MIPI DSI |
| `p4_pico` | Waveshare ESP32-P4-Pico + 5-DSI-TOUCH-A | 720x1280 MIPI DSI |
| `guition_43` | Guition JC4880P443C_I_W | 480x800 MIPI DSI |

### Requirements

- Python 3
- USB cable connected to the board

### Steps

1. Download the zip for your device from the [Releases](https://github.com/odudex/Kern/releases) page (e.g. `kern-wave_4b-v0.0.3.zip`). Boards with ESP32-P4 chip revision v3.x need the `_v3` zip (e.g. `kern-wave_4b_v3-v0.0.3.zip`); esptool prints the revision when it connects, as in `Chip type: ESP32-P4 (revision v3.2)`. Download `SHA256SUMS` and its signature from the same release and [verify the zip](#verifying-a-release) before flashing.

2. Unzip the package:

```bash
unzip kern-wave_4b-v0.0.3.zip
```

The zip contains:
- `bootloader.bin`: bootloader
- `partition-table.bin`: partition table
- `firmware-signed.bin`: application firmware (signed; also the file for SD-card updates)
- `kern-v0.0.3.hex`: single-file image (all of the above, Intel HEX)

3. Create a Python virtual environment and install esptool:

```bash
python3 -m venv venv
source venv/bin/activate
pip install esptool
```

4. Flash the single-file image:

```bash
esptool --chip esp32p4 --baud 460800 write-flash 0x0 kern-v0.0.3.hex
```

> **Note:** The `.hex` image is sparse: it writes only the regions it contains, so the NVS partition (PIN, settings) and stored data survive reflashing. For a factory-clean install, erase everything first: `esptool --chip esp32p4 erase-flash`, then flash the image.

### Verifying a Release

Each release carries `SHA256SUMS`, the checksums of its zips, and `SHA256SUMS.asc`, a GPG signature over that file (`SHA256SUMS.sig` in releases up to v0.0.21). The signing key is published at https://github.com/odudex.gpg, with the fingerprint:

```
CD48 298A 386C E34F 3A9F  EE3E B9AA 47C3 E81D D14C
```

Next to the zip and the two checksum files, run:

```bash
curl -fsSL https://github.com/odudex.gpg | gpg --import
gpg --verify SHA256SUMS.asc SHA256SUMS
sha256sum --ignore-missing -c SHA256SUMS
```

`gpg --verify` must report a good signature and print the fingerprint above; its warning that the key is not certified is expected for a key you have not signed yourself. `sha256sum` must report `OK` for the zip you downloaded. The same key signs `kern_secure_boot/SHA256SUMS`, which covers the secure boot public keys and the frozen bootloaders.

### Updating via SD card

A device already running signed firmware updates without any computer: copy `firmware-signed.bin` from the zip (the `_v3` zip on v3.x chips) onto a SD card, insert it, and go to **Settings → Firmware Update**. The device verifies the signature and the chip revision before installing and keeps the previous firmware as an automatic fallback.

## Community

Development chat, testing reports and questions happen in the Telegram group: [t.me/kern_custody](https://t.me/kern_custody).

Bug reports and pull requests are welcome on [GitHub](https://github.com/odudex/Kern/issues).

## References

Kern is strongly inspired by [Krux](https://github.com/selfcustody/krux), sharing similar but simplified UI elements and flow.

[Blockstream Jade](https://github.com/Blockstream/Jade) was a strong inspiration for the decision to use C language for efficient use of the hardware. Additionally, Kern uses the same core library Jade does, [libwally](https://github.com/ElementsProject/libwally-core/), is shared with Jade.

The simplicity and UI polish of [SeedSigner](https://github.com/SeedSigner/seedsigner) and the security focus of the pioneering [Specter-DIY](https://github.com/cryptoadvance/specter-diy) were also strong inspirations.

## [Roadmap](ROADMAP.md)

## [Contributing](CONTRIBUTING.md)

## License

[MIT](LICENSE)
