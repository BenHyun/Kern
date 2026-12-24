# Experimental 50-dice camera input (12 words)

**Testnet and experimentation only.** This is a prototype, not a validated
entropy source or a security-audited wallet feature.

1. Roll 50 fair independent six-sided dice in private. Keep their original
   results; use a tray that prevents overlap, not an arrangement selected for
   its apparent randomness. Use light-colored dice with dark dots.
2. Select **New Mnemonic → Scan 50 Dice**. Align the dice in the centered
   10 columns × 5 rows guide: one face per cell, filling the cell, with a
   perpendicular camera, good focus, and diffuse illumination. The preview
   must show all 50 positions.
3. Tap to capture. The review displays digits in the same row-major order as
   the preview (left to right, then top to bottom). A question mark is an
   ambiguous cell, not a random value. Tap any cell, then 1–6 to correct it.
4. Compare **every** cell (including apparently successful detections) with
   the physical dice before choosing Generate 12 words. Cancellation does
   not generate a key. The ordinary mnemonic review then follows.
5. To rescan, go back and open Scan 50 Dice again. Never choose a more
   balanced-looking roll sequence to pass the quality heuristic.

## Implementation

Fixed grid; grayscale RGB565 preview, per-cell contrast threshold and
connected-component pip counting. It does not recognize arbitrary layouts,
stacked or touching dice, numbered dice, or arbitrary backgrounds. The
current thresholds are initial heuristics, not calibrated against real
camera images. False positives remain possible; user review is mandatory.

Uses the existing Kern manual dice derivation: SHA-256 of the ASCII digits
in row-major order, first 16 bytes as the BIP39 entropy, including the
existing BIP39 checksum calculation. Thus an identical sequence entered
manually produces the identical mnemonic. Fifty independent fair d6 values
have about 129.25 bits of source entropy; SHA-256 truncation does not prove
an exactly uniform 128-bit output, and detected digits cannot prove the dice
are fair. This mode does not mix hardware RNG. The camera-entropy mode and
manual dice menu remain available and use their existing derivation.

No SD write, network transfer, or logging of digits or frame contents is
introduced. Preview buffers are explicitly scrubbed when the camera
pipeline is confirmed idle; buffers retained for a pending DMA operation
are scrubbed before safe reuse. The existing video driver scrubs stopped
sensor buffers. The scan workspace and review data are wiped on cleanup.
This is not a guarantee of complete device memory erasure or protection
against a compromised signer. Use the existing secure-memory infrastructure.

## Tests

Run `make -C main/utils/test run`. Synthetic fixtures cover all six faces
at 320/480/600/720/800 square resolutions, row-major order, a blank die,
a dark cell, a clipped stripe and invalid arguments. They contain no real
wallet data. The tests exercise the image detector alone; firmware build,
camera alignment, touch review, session cleanup and false recognition
rates need verification on an actual board before considering use.
