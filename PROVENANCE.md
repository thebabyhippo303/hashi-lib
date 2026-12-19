<!--
SPDX-License-Identifier: GPL-3.0-only
Copyright (c) 2026 The Nimbus Recompilation Project

-->

# Hashi Provenance

Hashi (Japanese: "bridge") is a collection of clean room, deterministic C and C++ console hardware and service components.

Copyright (c) 2026 The Nimbus Recompilation Project.

The Nimbus Recompilation Project is the sole copyright owner of this code.

This tree is released under the GNU General Public License, version 3 (`GPL-3.0-only`, `LICENSE`). Anyone redistributing Hashi or building derivative works from it must comply with that license, including preserving the copyright notice and providing the corresponding source.

## Origin

Every component in this tree was written from scratch from publicly observable behavior and from this project's own contract tests. No vendor SDKs, leaked material, or third party project source was used.

## Components

- **PSP SAS** (`hashi::psp_sas`, `<hashi/psp_sas.h>`): a 32 voice software audio synthesizer (C11, integer only).
- **PSP CSO / ZSO** (`hashi::psp_cso`, `<hashi/psp_cso.h>`): a random access CSO (raw DEFLATE) and ZSO (LZ4 block) compressed disc image reader with standalone decoders (C11).
- **PSP Virtual I/O** (`hashi::psp_io`, `<hashi/psp_io.h>`): virtual UMD (ECMA-119 ISO9660 and CSO), virtual Memory Stick (`memfs` and `hostfs` with deterministic image codec), async FD device, state codec, and FIPS 180-4 SHA-256 (C11).
- **PSP MPEG Demux** (`hashi::psp_mpeg_demux`, `<hashi/psp_mpeg_demux.h>`): PSMF header parser and ISO 13818-1 MPEG-PS elementary stream demuxer (C11).
- **PSP Partition Allocator** (`hashi::psp_mempart`, `<hashi/psp_mempart.h>`): deterministic PSP partition memory allocator (C11).
- **PS2 ISO9660** (`hashi::ps2_iso`, `<hashi/ps2_iso.h>`): ECMA-119 ISO9660 disc reader with completeness checks, directory cache, and path memoization (C11).
- **GameCube Devices** (`hashi::gc_dev`, `<hashi/gc_dev.h>`): DTK streaming ADPCM decoder, EXI Memory Card protocol, and SRAM helpers (C11).
- **GameCube Cheats** (`hashi::gc_cheats`, `<hashi/gc_cheats.h>`): GameCube Action Replay `.ini` parser, cipher decryptor, code applier, and state revert engine (C11).
- **GBA BIOS** (`hashi::gba_bios`, `<hashi/gba_bios.h>`, `<hashi/gba_bios_timing.h>`): GBA BIOS SWI implementations and a cycle timing model (C11).
- **GBA Audio** (`hashi::gba_audio`, `<hashi/gba_audio.h>`): GBA Direct Sound DMA FIFO and PSG mixer (C++20).
- **GBA Devices** (`hashi::gba_dev`, `<hashi/gba_*.h>`): GBA hardware peripherals including bus, clock, DMA, serial EEPROM, IRQ, LCD, memory, MMIO, timers, and display register state (C11).

## Independent license scans

Independent license and copyright scans of this tree were run with ScanCode Toolkit 32.5.0 (SPDX license list 3.27) and the REUSE tool 6.3.0. The reports accompany this document in `hashi-scans/public-v1/`, including the ScanCode JSON and summary, the REUSE lint output, and a REUSE SPDX document. These scans were run while the tree was MIT-licensed, before the move to GPL-3.0.
