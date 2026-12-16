# Patches for submodules

`applications/poom_nfc` is The-POOM's own repository, so fixes to it live here
as patch files until they are merged there.

## poom_nfc-amiibo-write-locks.patch

Fixes "Failed to register" when a Switch registers an emulated Amiibo
(System Settings, Smash Bros Ultimate). Reads (Breath of the Wild) already
worked.

The NTAG215 emulator read the static lock bytes with the wrong bit for each
page. With the 0F E0 lock bytes every Amiibo has, it treated pages 4, 5 and 6
as locked and refused the Switch's WRITE to page 4, which is the first page
the Switch writes when registering. Now page N (3..15) uses lock bit N, so
pages 4-12 are writable and pages 3 and 13-15 stay locked, as on a real
Amiibo. Writes to page 2 only set lock bits and no longer touch the UID bytes.

Written data stays in RAM while emulating; it is not saved back to the SD
card.

Apply from the repository root:

    git -C applications/poom_nfc apply --ignore-whitespace ../../patches/poom_nfc-amiibo-write-locks.patch

Undo:

    git -C applications/poom_nfc checkout -- src/poom_nfc_emulator_mful.c
