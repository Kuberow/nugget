# NOVA

NOVA is an experimental custom OpenBIOS boot animation built on the existing
PCSX-Redux OpenBIOS codebase. It modifies the default `shello` application;
it does not replace the BIOS kernel, boot assembly, CD-ROM driver, or linker
layout.

## Build

From the repository root, use the normal Nugget build environment:

```sh
make -C openbios OPENBIOS_SHELL=shello
```

The OpenBIOS Makefile already defaults to `OPENBIOS_SHELL=shello`, so the
explicit variable is optional. Existing `BOOT`, `BOARD`, and other build
options remain available.

## Current NOVA animation

- No dashboard, menu, or controller interaction.
- Runs an animated 3D geometric emblem with a periodic convex-hull light sweep.
- Reveals a custom NOVA wordmark using native PS1 line primitives.
- Uses a midnight-blue and cyan colour identity with the existing embedded
  tracker soundtrack.
- Automatically detects a bootable PlayStation data disc.
- Once a bootable disc is detected, plays the success/outro sequence, fades to
  black, waits for the GPU/DMA work to finish, and hands control back to the
  BIOS disc-boot path.
- Audio CDs are not launched as games. With no bootable data disc, NOVA remains
  in its idle animation.

## Testing status

The source changes have been committed, but this revision has **not** yet been
confirmed by a successful GitHub Actions build or emulator/hardware test.
Do not treat it as a verified flashable BIOS image until the build succeeds.
