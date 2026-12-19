// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Clean-room ECMA-119 ISO9660 reader for PS2 disc images (2048-byte sectors).
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <hashi/ps2_iso.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#define ISO_MEMO 64
#define ISO_DIR_CACHE 32

struct HashiPs2Iso {
  HashiPs2IsoReadFn rd;
  void* ctx;
  HashiPs2IsoCloseFn closefn;
  uint32_t root_lsn;
  uint32_t root_size;
  uint32_t sectors;
  struct {
    char path[128];
    uint32_t lsn;
    uint32_t size;
    int ok;
  } memo[ISO_MEMO];
  int nmemo;
  struct {
    uint32_t lsn;
    uint8_t data[HASHI_PS2_ISO_SECTOR];
  } dir[ISO_DIR_CACHE];
  int ndir;
};

static uint32_t rd32le(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int rd_raw(HashiPs2Iso* iso, uint32_t lsn, uint32_t count, uint8_t* out) {
  return iso->rd(iso->ctx, lsn, count, out);
}

static int rd_sec(HashiPs2Iso* iso, uint32_t lsn, uint8_t* out) {
  for (int i = 0; i < iso->ndir; i++) {
    if (iso->dir[i].lsn == lsn) {
      memcpy(out, iso->dir[i].data, HASHI_PS2_ISO_SECTOR);
      return 0;
    }
  }
  if (rd_raw(iso, lsn, 1, out) != (int)HASHI_PS2_ISO_SECTOR) return -1;
  if (iso->ndir < ISO_DIR_CACHE) {
    iso->dir[iso->ndir].lsn = lsn;
    memcpy(iso->dir[iso->ndir].data, out, HASHI_PS2_ISO_SECTOR);
    iso->ndir++;
  }
  return 0;
}

typedef struct {
  FILE* f;
  int fd;
} FileCtx;

static int file_rd(void* u, uint32_t lsn, uint32_t count, uint8_t* out) {
  FileCtx* fc = (FileCtx*)u;
  size_t want = (size_t)count * HASHI_PS2_ISO_SECTOR;
#if !defined(_WIN32)
  size_t got = 0;
  while (got < want) {
    ssize_t r = pread(fc->fd, out + got, want - got, (off_t)lsn * HASHI_PS2_ISO_SECTOR + (off_t)got);
    if (r <= 0) break;
    got += (size_t)r;
  }
  return (int)got;
#else
  if (_fseeki64(fc->f, (long long)lsn * HASHI_PS2_ISO_SECTOR, SEEK_SET)) return -1;
  return (int)fread(out, 1, want, fc->f);
#endif
}

static void file_close(void* u) {
  FileCtx* fc = (FileCtx*)u;
  if (fc->f) fclose(fc->f);
  free(fc);
}

typedef struct {
  const uint8_t* data;
  uint64_t bytes;
} MemCtx;

static int mem_rd(void* u, uint32_t lsn, uint32_t count, uint8_t* out) {
  const MemCtx* mc = (const MemCtx*)u;
  uint64_t off = (uint64_t)lsn * HASHI_PS2_ISO_SECTOR;
  if (off >= mc->bytes) return 0;
  uint64_t want = (uint64_t)count * HASHI_PS2_ISO_SECTOR;
  uint64_t avail = mc->bytes - off;
  size_t n = (size_t)(want < avail ? want : avail);
  memcpy(out, mc->data + (size_t)off, n);
  return (int)n;
}

static void mem_close(void* u) {
  free(u);
}

static uint64_t file_bytes(FILE* f) {
#if defined(_WIN32)
  if (_fseeki64(f, 0, SEEK_END)) return 0;
  long long n = _ftelli64(f);
#else
  if (fseeko(f, 0, SEEK_END)) return 0;
  off_t n = ftello(f);
#endif
  return n < 0 ? 0 : (uint64_t)n;
}

HashiPs2Iso* hashi_ps2_iso_open_cb(HashiPs2IsoReadFn rd, void* ctx, HashiPs2IsoCloseFn closefn,
                                   uint64_t total_bytes, int* incomplete, char* why, size_t why_cap) {
  if (incomplete) *incomplete = 0;
  if (why && why_cap) why[0] = 0;
  if (!rd) {
    if (closefn) closefn(ctx);
    if (why && why_cap) snprintf(why, why_cap, "missing read callback");
    return NULL;
  }
  HashiPs2Iso* iso = (HashiPs2Iso*)calloc(1, sizeof *iso);
  if (!iso) {
    if (closefn) closefn(ctx);
    if (why && why_cap) snprintf(why, why_cap, "out of memory");
    return NULL;
  }
  iso->rd = rd;
  iso->ctx = ctx;
  iso->closefn = closefn;

  uint8_t s[HASHI_PS2_ISO_SECTOR];
  if (rd_sec(iso, 16, s) || s[0] != 1 || memcmp(s + 1, "CD001", 5) != 0) {
    if (why && why_cap) snprintf(why, why_cap, "not a PS2 disc image (no ISO9660 volume)");
    hashi_ps2_iso_close(iso);
    return NULL;
  }
  iso->sectors = rd32le(s + 80);
  iso->root_lsn = rd32le(s + 156 + 2);
  iso->root_size = rd32le(s + 156 + 10);

  uint64_t want = (uint64_t)iso->sectors * HASHI_PS2_ISO_SECTOR;
  if (total_bytes < want) {
    if (incomplete) *incomplete = 1;
    if (why && why_cap) {
      snprintf(why, why_cap, HASHI_PS2_ISO_INCOMPLETE ": the image has %llu of %llu bytes (%u%%)",
               (unsigned long long)total_bytes, (unsigned long long)want,
               (unsigned)(total_bytes * 100u / (want ? want : 1)));
    }
    hashi_ps2_iso_close(iso);
    return NULL;
  }
  return iso;
}

HashiPs2Iso* hashi_ps2_iso_open_ex(const char* path, int* incomplete, char* why, size_t why_cap) {
  if (incomplete) *incomplete = 0;
  if (why && why_cap) why[0] = 0;
  FILE* f = path ? fopen(path, "rb") : NULL;
  if (!f) {
    if (why && why_cap) snprintf(why, why_cap, "cannot open the disc image");
    return NULL;
  }
  uint64_t bytes = file_bytes(f);
  FileCtx* fc = (FileCtx*)calloc(1, sizeof *fc);
  if (!fc) {
    fclose(f);
    if (why && why_cap) snprintf(why, why_cap, "out of memory");
    return NULL;
  }
  fc->f = f;
#if !defined(_WIN32)
  fc->fd = fileno(f);
#endif
  return hashi_ps2_iso_open_cb(file_rd, fc, file_close, bytes, incomplete, why, why_cap);
}

HashiPs2Iso* hashi_ps2_iso_open(const char* path) {
  return hashi_ps2_iso_open_ex(path, NULL, NULL, 0);
}

HashiPs2Iso* hashi_ps2_iso_open_mem(const uint8_t* data, uint64_t bytes, int* incomplete, char* why, size_t why_cap) {
  if (!data) {
    if (incomplete) *incomplete = 0;
    if (why && why_cap) snprintf(why, why_cap, "null buffer");
    return NULL;
  }
  MemCtx* mc = (MemCtx*)calloc(1, sizeof *mc);
  if (!mc) {
    if (incomplete) *incomplete = 0;
    if (why && why_cap) snprintf(why, why_cap, "out of memory");
    return NULL;
  }
  mc->data = data;
  mc->bytes = bytes;
  return hashi_ps2_iso_open_cb(mem_rd, mc, mem_close, bytes, incomplete, why, why_cap);
}

void hashi_ps2_iso_close(HashiPs2Iso* iso) {
  if (!iso) return;
  if (iso->closefn) iso->closefn(iso->ctx);
  free(iso);
}

uint32_t hashi_ps2_iso_sectors(const HashiPs2Iso* iso) {
  return iso ? iso->sectors : 0;
}

int hashi_ps2_iso_read(HashiPs2Iso* iso, uint32_t lsn, uint32_t count, uint8_t* dst) {
  if (!iso || (!dst && count)) return -1;
  if (count == 0) return 0;
  int r = rd_raw(iso, lsn, count, dst);
  if (r < 0) return -1;
  size_t n = (size_t)r;
  size_t want = (size_t)count * HASHI_PS2_ISO_SECTOR;
  if (n < want) memset(dst + n, 0, want - n);
  return 0;
}

static int name_eq(const uint8_t* rec_name, int rlen, const char* want, int wlen) {
  int n = rlen;
  for (int i = 0; i < rlen; i++) {
    if (rec_name[i] == ';') {
      n = i;
      break;
    }
  }
  if (n > 0 && rec_name[n - 1] == '.') n--;
  if (n != wlen) return 0;
  for (int i = 0; i < n; i++) {
    if (toupper(rec_name[i]) != toupper((unsigned char)want[i])) return 0;
  }
  return 1;
}

static int iso_find_walk(HashiPs2Iso* iso, const char* path, uint32_t* lsn, uint32_t* size) {
  uint32_t dl = iso->root_lsn;
  uint32_t ds = iso->root_size;
  const char* p = path;
  while (*p == '\\' || *p == '/') p++;
  if ((p[0] == 'c' || p[0] == 'C') && (p[1] == 'd' || p[1] == 'D') &&
      (p[2] == 'r' || p[2] == 'R') && (p[3] == 'o' || p[3] == 'O') &&
      (p[4] == 'm' || p[4] == 'M') && p[5] == '0' && p[6] == ':') {
    p += 7;
    while (*p == '\\' || *p == '/') p++;
  }
  uint8_t sec[HASHI_PS2_ISO_SECTOR];
  while (*p) {
    const char* e = p;
    while (*e && *e != '\\' && *e != '/' && *e != ';') e++;
    int wlen = (int)(e - p);
    int last = !*e || *e == ';';
    int found = 0;
    for (uint32_t off = 0; off < ds && !found; off += HASHI_PS2_ISO_SECTOR) {
      if (rd_sec(iso, dl + off / HASHI_PS2_ISO_SECTOR, sec)) return -1;
      for (uint32_t k = 0; k + 33 <= HASHI_PS2_ISO_SECTOR && sec[k];) {
        uint8_t len = sec[k];
        uint8_t nl = sec[k + 32];
        if (len < 34 || k + len > HASHI_PS2_ISO_SECTOR || 33u + nl > len) break;
        if (!last && !(sec[k + 25] & 2)) {
          k += len;
          continue;
        }
        if (name_eq(sec + k + 33, nl, p, wlen)) {
          dl = rd32le(sec + k + 2);
          ds = rd32le(sec + k + 10);
          found = 1;
          break;
        }
        k += len;
      }
    }
    if (!found) return -1;
    if (last) {
      *lsn = dl;
      *size = ds;
      return 0;
    }
    p = e;
    while (*p == '\\' || *p == '/') p++;
  }
  *lsn = dl;
  *size = ds;
  return 0;
}

int hashi_ps2_iso_find(HashiPs2Iso* iso, const char* path, uint32_t* lsn, uint32_t* size) {
  if (!iso || !path || !lsn || !size) return -1;
  if (strlen(path) >= sizeof iso->memo[0].path) return iso_find_walk(iso, path, lsn, size);
  for (int i = 0; i < iso->nmemo; i++) {
    if (!strcmp(iso->memo[i].path, path)) {
      if (!iso->memo[i].ok) return -1;
      *lsn = iso->memo[i].lsn;
      *size = iso->memo[i].size;
      return 0;
    }
  }
  uint32_t l = 0, s = 0;
  int r = iso_find_walk(iso, path, &l, &s);
  if (iso->nmemo < ISO_MEMO) {
    int i = iso->nmemo++;
    snprintf(iso->memo[i].path, sizeof iso->memo[i].path, "%s", path);
    iso->memo[i].lsn = l;
    iso->memo[i].size = s;
    iso->memo[i].ok = (r == 0);
  }
  if (r == 0) {
    *lsn = l;
    *size = s;
  }
  return r;
}
