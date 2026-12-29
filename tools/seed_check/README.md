# Is the seed really gone?

A PC program that looks for a seed in the RAM of the running board, before and
after the board erased it. It works with Kern and with Goldfish on the 7"
Guition (ESP32-P4), and changes neither the firmware nor the flash.

1. It makes a **random test seed** and shows it as a SeedQR. There is no way to
   enter a seed of your own.
2. With the wallet open, it must **find** the seed. That proves the search works.
3. Erase the seed on the board, or cut its power.
4. It looks again and must **not find** it.

Each look takes more than 10 minutes.

Step by step, with pictures, in Korean: [MANUAL.ko.md](MANUAL.ko.md).

## Use it

Windows: get the `seed-check-windows` artifact of the
[Seed check](../../.github/workflows/seed-check.yml) workflow, unpack it, and
start `start.bat`. Nothing to install, except the driver of the chip's USB JTAG
if the program can't connect: `install-driver.bat` runs
[Espressif's own installer](https://docs.espressif.com/projects/esp-idf/en/stable/esp32p4/api-guides/jtag-debugging/configure-builtin-jtag.html).

Elsewhere, with [openocd-esp32](https://github.com/espressif/openocd-esp32/releases)
in the path:

    pip install --target lib qrcodegen==1.8.0
    cp ../../components/libwally-core/upstream/src/data/wordlists/english.txt .
    python3 seed_check.py

## How it looks

OpenOCD pauses the chip over its own USB port, copies the internal RAM, the
low-power RAM and all mapped external RAM, and lets it run on. The copy stays on
the PC, and is deleted after the search. It searches for any 8 bytes of the
entropy, of the BIP39 seed, of the master key and of the usual account keys, in
both byte orders; for the words, their numbers and the SeedQR digits. A second
seed that was never shown must not turn up.

## What it can't tell

- Shapes: words left as pixels in a picture buffer are not found.
- Forms it doesn't know, such as a key kept in another number format.
- The 256 KB of internal RAM that serve as cache, and memory inside the
  peripherals.
- What is left after a power cut is seen through a firmware that has started
  again and has written over some of the RAM.

"Not found" is good evidence, not proof.

## Tests

    OPENOCD=/path/to/openocd python3 -m unittest discover -s test
