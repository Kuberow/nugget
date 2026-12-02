# NOVA

NOVA is an experimental custom OpenBIOS shell built on the existing PCSX-Redux
OpenBIOS codebase. It modifies the default `shello` application; it does not
replace the BIOS kernel, boot assembly, CD-ROM driver, or linker layout.

## Build

From the repository root, use the normal Nugget build environment:

```sh
make -C openbios OPENBIOS_SHELL=shello
```

The OpenBIOS Makefile already defaults to `OPENBIOS_SHELL=shello`, so the
explicit variable is optional. Existing `BOOT`, `BOARD`, and other build
options remain available.

## Current NOVA work

- Reuses the existing PSYQo-based OpenBIOS shell and its animated 3D cube /
  convex-hull intro.
- Changes the idle palette to a dark navy background with a cyan emblem.
- Reuses the shell's existing embedded tracker soundtrack.
- Adds a controller-operated NOVA menu: Games, Memory Card, CD Player, Settings.
- Detects a bootable PlayStation data disc and waits for the user to select
  Games before handing control back to the BIOS disc-boot path.
- Adds basic information panels for Memory Card, CD Player, and Settings.

## Not implemented yet

The Memory Card browser and management operations, audio-CD detection and
playback, and configurable system settings are not implemented by this first
menu pass. Their menu panels explicitly identify them as in development.
The existing CD checker currently recognizes bootable data discs only.

## Testing status

This branch has been edited against the real OpenBIOS source and existing
PSYQo APIs. It has **not** yet been compiled or tested in an emulator or on
hardware. Do not treat this as a verified flashable BIOS image.
