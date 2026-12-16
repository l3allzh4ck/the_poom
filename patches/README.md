# Patches for submodules

`applications/poom_nfc` is The-POOM's own repository, so fixes to it live here
as patch files until they are merged there.

## poom_nfc-amiibo-switch-register.patch

Fixes "Failed to register" when a Switch registers an emulated Amiibo
(System Settings, Smash Bros Ultimate). Reads (Breath of the Wild) already
worked. It holds three changes:

1. **4-bit ACK/NAK sent without CRC or parity** (`poom_nfc_emulator.c`).
   Every reply went out with the default RFAL flags, so the ST25R3916 added a
   CRC even to the 4-bit ACK that answers a WRITE. A reader expects exactly 4
   bits, sees a longer garbled frame and treats the write as failed. Frames
   whose length isn't a whole number of bytes now use
   `RFAL_TXRX_FLAGS_CRC_TX_MANUAL | RFAL_TXRX_FLAGS_PAR_TX_NONE`, which is
   what a real NTAG215 (and the Chameleon Ultra) sends.
2. **Static lock bits** (`poom_nfc_emulator_mful.c`). The emulator read the
   lock bytes with the wrong bit for each page. With the 0F E0 lock bytes
   every Amiibo has, it treated pages 4, 5 and 6 as locked and refused the
   Switch's WRITE to page 4. Now page N (3..15) uses lock bit N. Writes to
   page 2 only set lock bits.
3. **UID-derived password always accepted on an NTAG215 with a 04 UID**, with
   PACK 80 80, so registering doesn't depend on the dump's config pages
   passing the Amiibo check.

Written data stays in RAM while emulating; it is not saved back to the SD
card.

Apply from the repository root:

    git -C applications/poom_nfc apply --ignore-whitespace ../../patches/poom_nfc-amiibo-switch-register.patch

Undo:

    git -C applications/poom_nfc checkout -- src/poom_nfc_emulator.c src/poom_nfc_emulator_mful.c
