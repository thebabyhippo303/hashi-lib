<!--
SPDX-License-Identifier: GPL-3.0-only
Copyright (c) 2026 The Nimbus Recompilation Project.

-->

# Hashi (橋)

**Hashi** (*Japanese: "bridge"*) is an open-source collection of clean-room, deterministic C and C++ console hardware and service components authored by **The Nimbus Recompilation Project**.

Every component in Hashi was written from scratch from public hardware documentation, format specifications, and black-box behavioral contracts — to bridge console hardware/firmware boundaries cleanly and deterministically across x86-64 and ARM64.

## License & Provenance

- **Public License:** [GNU General Public License, version 3](LICENSE) (`GPL-3.0`). Anyone redistributing Hashi or building derivative works from it must comply with the GPL-3.0, including preserving the copyright notice and providing the corresponding source.
- **Copyright Holder Notice:** The Nimbus Recompilation Project is the sole copyright owner of Hashi. The project is released publicly under the GPL-3.0.

## Components

| Component | Target | Header(s) | Description |
|---|---|---|---|
| **PSP SAS** | `hashi::psp_sas` | `<hashi/psp_sas.h>` | Clean-room deterministic 32-voice SPU-ADPCM / PCM / noise software synthesizer with ADSR envelopes and delay effect (C11, integer-only). |
| **PSP CSO / ZSO** | `hashi::psp_cso` | `<hashi/psp_cso.h>` | Clean-room random-access CSO (RFC 1951 raw DEFLATE) and ZSO (LZ4 block) compressed disc reader with LRU block cache and standalone decoders (C11). |
| **PSP Virtual I/O** | `hashi::psp_io` | `<hashi/psp_io.h>` | Clean-room virtual UMD (ECMA-119 ISO9660 + `sce_lbn` + CSO), virtual Memory Stick (`memfs`/`hostfs`, deterministic image codec, quota), async FD device, state codec, and SHA-256 (C11). |
| **PSP MPEG Demux** | `hashi::psp_mpeg_demux` | `<hashi/psp_mpeg_demux.h>` | Clean-room PSMF header parser and 2048-byte ISO 13818-1 MPEG-PS video/audio elementary-stream demuxer with circular ES stores (C11). |
| **PSP Partition Allocator** | `hashi::psp_mempart` | `<hashi/psp_mempart.h>` | Clean-room deterministic PSP partition memory allocator supporting low, high, exact-address, and aligned allocation policies (C11). |
| **PS2 ISO9660** | `hashi::ps2_iso` | `<hashi/ps2_iso.h>` | Clean-room ECMA-119 ISO9660 disc image reader with 64-bit large-file support, volume completeness validation, directory cache, and path memoization (C11). |
| **GameCube Devices** | `hashi::gc_dev` | `<hashi/gc_dev.h>` | Clean-room GameCube DTK streaming ADPCM decoder, EXI Memory Card protocol, and SRAM helpers (C11). |
| **GameCube Cheats** | `hashi::gc_cheats` | `<hashi/gc_cheats.h>` | Clean-room GameCube Action Replay `.ini` parser, cipher decryptor, code applier, and state-revert engine (C11). |
| **GBA BIOS** | `hashi::gba_bios` | `<hashi/gba_bios.h>`, `<hashi/gba_bios_timing.h>` | Clean-room GBA BIOS SWI implementations (`Div`, `Sqrt`, `ArcTan`, `CpuSet`/`CpuFastSet`, `Affine`, `BitUnPack`, `LZ77`, `Huffman`, `RLE`, `DiffFilter`) and cycle-timing model (C11). |
| **GBA Audio** | `hashi::gba_audio` | `<hashi/gba_audio.h>` | Clean-room GBA Direct Sound DMA FIFO + PSG (Pulse/Wave/Noise) deterministic audio mixer (C++20). |
| **GBA Devices** | `hashi::gba_dev` | `<hashi/gba_*.h>` | Clean-room GBA hardware peripherals: bus, clock, DMA, serial EEPROM, IRQ, LCD, memory, MMIO, timers, and display register state (C11). |

## Building & Testing

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

To build without tests:

```bash
cmake -S . -B build -DHASHI_BUILD_TESTS=OFF
cmake --build build -j
```

## Design Principles

- **Clean-room origin:** Implemented from public hardware specifications and black-box verification; no third-party emulator or third-party project source is included.
- **Cross-platform determinism:** Fixed integer / IEEE-754 binary32 evaluation order with floating-point contraction disabled where required so x86-64 and ARM64 agree bit for bit.
- **Zero external dependencies:** Standard C11 and C++20 libraries only.
