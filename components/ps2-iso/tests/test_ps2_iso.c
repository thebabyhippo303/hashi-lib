// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include <assert.h>
#include <hashi/ps2_iso.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static size_t put_rec(uint8_t* dst, uint32_t extent, uint32_t size, uint8_t flags, const char* name) {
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

int main(void) {
  /* Build a tiny valid 22-sector ISO9660 image in memory:
   *   sector 16: Primary Volume Descriptor (volume = 22 sectors, root dir at sector 18)
   *   sector 18: root directory containing SYSTEM.CNF;1 (sec 20) and DATA dir (sec 19)
   *   sector 19: DATA directory containing HELLO.TXT;1 (sec 21)
   *   sector 20: "BOOT2 = cdrom0:\\MAIN.ELF;1\n"
   *   sector 21: "HASHI PS2 ISO" */
  const uint32_t total_sec = 22;
  uint8_t* img = (uint8_t*)calloc(total_sec, HASHI_PS2_ISO_SECTOR);
  assert(img != NULL);

  uint8_t* pvd = img + 16 * HASHI_PS2_ISO_SECTOR;
  pvd[0] = 1;
  memcpy(pvd + 1, "CD001", 5);
  wr32(pvd + 80, total_sec);
  wr32(pvd + 156 + 2, 18);
  wr32(pvd + 156 + 10, HASHI_PS2_ISO_SECTOR);

  const char* syscnf = "BOOT2 = cdrom0:\\MAIN.ELF;1\n";
  const char* hello = "HASHI PS2 ISO";
  memcpy(img + 20 * HASHI_PS2_ISO_SECTOR, syscnf, strlen(syscnf));
  memcpy(img + 21 * HASHI_PS2_ISO_SECTOR, hello, strlen(hello));

  uint8_t* root = img + 18 * HASHI_PS2_ISO_SECTOR;
  size_t pos = 0;
  pos += put_rec(root + pos, 20, (uint32_t)strlen(syscnf), 0, "SYSTEM.CNF;1");
  pos += put_rec(root + pos, 19, HASHI_PS2_ISO_SECTOR, 2, "DATA");

  uint8_t* data_dir = img + 19 * HASHI_PS2_ISO_SECTOR;
  put_rec(data_dir, 21, (uint32_t)strlen(hello), 0, "HELLO.TXT;1");

  /* Incomplete image must be refused */
  int incomplete = 0;
  char why[128] = {0};
  assert(hashi_ps2_iso_open_mem(img, 20u * HASHI_PS2_ISO_SECTOR, &incomplete, why, sizeof why) == NULL);
  assert(incomplete == 1);
  assert(strncmp(why, HASHI_PS2_ISO_INCOMPLETE, strlen(HASHI_PS2_ISO_INCOMPLETE)) == 0);

  /* Complete image opens cleanly */
  HashiPs2Iso* iso = hashi_ps2_iso_open_mem(img, (uint64_t)total_sec * HASHI_PS2_ISO_SECTOR, &incomplete, why, sizeof why);
  assert(iso != NULL && incomplete == 0);
  assert(hashi_ps2_iso_sectors(iso) == total_sec);

  uint32_t lsn = 0, sz = 0;
  assert(hashi_ps2_iso_find(iso, "cdrom0:\\system.cnf;1", &lsn, &sz) == 0);
  assert(lsn == 20 && sz == strlen(syscnf));

  /* Memoized repeat lookup */
  lsn = 0; sz = 0;
  assert(hashi_ps2_iso_find(iso, "cdrom0:\\system.cnf;1", &lsn, &sz) == 0);
  assert(lsn == 20 && sz == strlen(syscnf));

  /* Nested path with forward slashes */
  assert(hashi_ps2_iso_find(iso, "/data/hello.txt", &lsn, &sz) == 0);
  assert(lsn == 21 && sz == strlen(hello));

  /* Non-directory prefix fails */
  assert(hashi_ps2_iso_find(iso, "/SYSTEM.CNF/NOPE", &lsn, &sz) == -1);
  assert(hashi_ps2_iso_find(iso, "/MISSING.BIN", &lsn, &sz) == -1);

  /* Read sector & verify payload + short-read zero padding past EOF */
  uint8_t sec[2 * HASHI_PS2_ISO_SECTOR];
  memset(sec, 0xCC, sizeof sec);
  assert(hashi_ps2_iso_read(iso, 21, 2, sec) == 0);
  assert(memcmp(sec, hello, strlen(hello)) == 0);
  for (size_t i = HASHI_PS2_ISO_SECTOR; i < sizeof sec; i++) assert(sec[i] == 0);

  hashi_ps2_iso_close(iso);
  free(img);
  printf("hashi_ps2_iso: ok\n");
  return 0;
}
