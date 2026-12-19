// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include <assert.h>
#include <hashi/psp_io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static size_t put_iso_rec(uint8_t* dst, uint32_t extent, uint32_t size, uint8_t flags, const char* name) {
  size_t nl = strlen(name);
  size_t len = 33 + nl + ((nl & 1) == 0 ? 1 : 0);
  memset(dst, 0, len);
  dst[0] = (uint8_t)len;
  wr32(dst + 2, extent);
  wr32(dst + 10, size);
  dst[25] = flags;
  dst[32] = (uint8_t)nl;
  memcpy(dst + 33, name, nl);
  return len;
}

static uint64_t fake_now(void* u) { return *(uint64_t*)u; }

int main(void) {
  /* 1. FIPS 180-4 SHA-256 known-answer test ("abc") */
  {
    static const uint8_t expect[32] = {
      0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
      0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
    };
    uint8_t got[32];
    hashi_psp_sha256("abc", 3, got);
    assert(memcmp(got, expect, 32) == 0);
  }

  /* 2. Build a small synthetic ISO9660 UMD image in memory */
  const uint32_t total_sec = 22;
  uint8_t* iso = (uint8_t*)calloc(total_sec, HASHI_PSPIO_SECTOR);
  assert(iso != NULL);
  uint8_t* pvd = iso + 16 * HASHI_PSPIO_SECTOR;
  pvd[0] = 1;
  memcpy(pvd + 1, "CD001", 5);
  wr32(pvd + 80, total_sec);
  pvd[128] = 0x00; pvd[129] = 0x08; /* 2048 */
  wr32(pvd + 156 + 2, 18);
  wr32(pvd + 156 + 10, HASHI_PSPIO_SECTOR);

  const char* payload = "HASHI VIRTUAL UMD FILE";
  memcpy(iso + 20 * HASHI_PSPIO_SECTOR, payload, strlen(payload));
  uint8_t* root = iso + 18 * HASHI_PSPIO_SECTOR;
  put_iso_rec(root, 20, (uint32_t)strlen(payload), 0, "DATA.BIN;1");

  /* 3. Memory Stick memfs + image save/validate/load + digest determinism */
  HashiPspMemFs* mf = hashi_psp_memfs_create(1024 * 1024);
  assert(mf != NULL);
  const HashiPspMsFs* ms = hashi_psp_memfs_iface(mf);
  assert(hashi_psp_msfs_path_ok("PSP/SAVEDATA/SLOT0/DATA.BIN", 0) == 1);
  assert(hashi_psp_msfs_path_ok("PSP/../BAD", 0) == 0);
  assert(hashi_psp_msfs_name_ok("SLOT0", 19) == 1);
  assert(hashi_psp_msfs_name_ok(".hidden", 19) == 0);

  assert(hashi_psp_msfs_mkdirs(ms, "PSP/SAVEDATA/SLOT0") == 0);
  assert(ms->create(ms->user, "PSP/SAVEDATA/SLOT0/SAVE.DAT", 1) == 0);
  const char* save_data = "SAVEGAME-PAYLOAD";
  assert(ms->write(ms->user, "PSP/SAVEDATA/SLOT0/SAVE.DAT", 0, save_data, strlen(save_data)) == (int64_t)strlen(save_data));
  assert(hashi_psp_msfs_used_clustered(ms, "PSP/SAVEDATA", 32768) == 32768);

  size_t img_sz = hashi_psp_msfs_image_save(ms, NULL, 0);
  assert(img_sz > 12);
  uint8_t* img_buf = (uint8_t*)malloc(img_sz);
  assert(img_buf != NULL);
  assert(hashi_psp_msfs_image_save(ms, img_buf, img_sz) == img_sz);

  HashiPspMemFs* mf2 = hashi_psp_memfs_create(1024 * 1024);
  const HashiPspMsFs* ms2 = hashi_psp_memfs_iface(mf2);
  assert(hashi_psp_msfs_image_validate(ms2, img_buf, img_sz) == 1);
  assert(hashi_psp_msfs_image_load(ms2, img_buf, img_sz) == 0);
  assert(hashi_psp_memfs_digest(mf) == hashi_psp_memfs_digest(mf2));
  free(img_buf);

  /* 4. Virtual I/O device: disc0:, sce_lbn, ms0:, async slots, and two-phase state codec */
  uint64_t vclock = 1000000ull;
  HashiPspIoConfig cfg;
  memset(&cfg, 0, sizeof cfg);
  hashi_psp_disc_from_memory(&cfg.disc, iso, (size_t)total_sec * HASHI_PSPIO_SECTOR);
  cfg.ms = ms;
  cfg.host.user = &vclock;
  cfg.host.now_ns = fake_now;
  cfg.umd_replace_policy = 1;

  HashiPspIo* io = hashi_psp_io_create(&cfg);
  assert(io != NULL);
  assert(hashi_psp_io_umd_stat(io) == HASHI_PSPIO_UMD_STAT_READY);

  uint64_t ns = 0;
  int32_t fd = hashi_psp_io_open(io, "disc0:/DATA.BIN", HASHI_PSPIO_O_RDONLY, 0, &ns);
  assert(fd >= HASHI_PSPIO_FIRST_FD);
  char buf[64] = {0};
  int64_t gotn = hashi_psp_io_read(io, fd, buf, sizeof buf, &ns);
  assert(gotn == (int64_t)strlen(payload) && strcmp(buf, payload) == 0 && ns >= 100000ull);
  uint32_t lba = 0;
  assert(hashi_psp_io_ioctl_lba(io, fd, &lba) == 0 && lba == 20);

  /* sce_lbn direct sector access */
  int32_t lbn_fd = hashi_psp_io_open(io, "disc0:/sce_lbn0x14_size0x5", HASHI_PSPIO_O_RDONLY, 0, &ns);
  assert(lbn_fd >= HASHI_PSPIO_FIRST_FD);
  char lbn_buf[8] = {0};
  assert(hashi_psp_io_read(io, lbn_fd, lbn_buf, 8, &ns) == 5 && memcmp(lbn_buf, "HASHI", 5) == 0);
  assert(hashi_psp_io_close(io, lbn_fd) == 0);

  /* Async slot lifecycle */
  assert(hashi_psp_io_async_set(io, fd, HASHI_PSPIO_ACMD_READ, 42, vclock + 5000) == 0);
  assert(hashi_psp_io_async_busy(io, fd) == 1);
  int64_t ares = 0;
  uint64_t adone = 0;
  assert(hashi_psp_io_async_collect(io, fd, &ares, &adone) == 0 && ares == 42 && adone == vclock + 5000);
  assert(hashi_psp_io_async_busy(io, fd) == 0);

  /* State save -> validate -> commit round-trip */
  size_t sb = hashi_psp_io_state_bound();
  uint8_t* sbuf = (uint8_t*)malloc(sb);
  assert(sbuf != NULL);
  size_t slen = hashi_psp_io_state_save(io, sbuf, sb);
  assert(slen > 0);
  assert(hashi_psp_io_state_validate(io, sbuf, slen) == 1);
  assert(hashi_psp_io_close(io, fd) == 0);
  assert(hashi_psp_io_state_commit(io, sbuf, slen) == 1);
  assert(hashi_psp_io_fd_kind(io, fd) == HASHI_PSPIO_FD_DISC_FILE);
  assert(hashi_psp_io_fd_pos(io, fd) == (int64_t)strlen(payload));
  free(sbuf);

  hashi_psp_io_destroy(io);
  hashi_psp_disc_memory_release(&cfg.disc);
  hashi_psp_memfs_destroy(mf2);
  hashi_psp_memfs_destroy(mf);
  free(iso);

  printf("hashi_psp_io: ok\n");
  return 0;
}
