// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Virtual UMD: ECMA-119 ISO9660 path lookup, sce_lbn0x%x_size0x%X direct sector
// addressing, and memory / plain-file readers.
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <hashi/psp_io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const uint8_t* d;
  size_t n;
} MemDisc;

static int mem_read(void* u, uint64_t off, void* out, size_t n) {
  const MemDisc* m = (const MemDisc*)u;
  if (off > m->n || n > m->n - (size_t)off) return 0;
  memcpy(out, m->d + off, n);
  return 1;
}

void hashi_psp_disc_from_memory(HashiPspDisc* out, const uint8_t* data, size_t bytes) {
  MemDisc* m = (MemDisc*)malloc(sizeof *m);
  if (!m) {
    memset(out, 0, sizeof *out);
    return;
  }
  m->d = data;
  m->n = bytes;
  out->user = m;
  out->bytes = bytes;
  out->read = mem_read;
}

void hashi_psp_disc_memory_release(HashiPspDisc* d) {
  if (d && d->read == mem_read) {
    free(d->user);
    d->user = NULL;
    d->read = NULL;
    d->bytes = 0;
  }
}

static uint32_t rd32le(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

typedef struct {
  HashiPspDisc d;
  FILE* f;
} FileDisc;

#ifdef _WIN32
#define DISC_SEEK64(f, o) _fseeki64((f), (__int64)(o), SEEK_SET)
#define DISC_TELL64(f) ((long long)_ftelli64(f))
#else
#define DISC_SEEK64(f, o) fseeko((f), (off_t)(o), SEEK_SET)
#define DISC_TELL64(f) ((long long)ftello(f))
#endif

static int file_read(void* u, uint64_t off, void* out, size_t n) {
  FileDisc* f = (FileDisc*)u;
  if (off > f->d.bytes || n > f->d.bytes - off) return 0;
  if (DISC_SEEK64(f->f, off) != 0) return 0;
  return fread(out, 1, n, f->f) == n;
}

HashiPspDisc* hashi_psp_disc_file_open(const char* path, char* err, size_t cap) {
  FILE* fp = path ? fopen(path, "rb") : NULL;
  if (!fp) {
    if (err && cap) snprintf(err, cap, "cannot open disc image");
    return NULL;
  }
  fseek(fp, 0, SEEK_END);
  long long sz = DISC_TELL64(fp);
  {
    uint8_t pvd[136];
    if (sz >= 16ll * HASHI_PSPIO_SECTOR + (long long)sizeof pvd &&
        DISC_SEEK64(fp, 16ull * HASHI_PSPIO_SECTOR) == 0 &&
        fread(pvd, 1, sizeof pvd, fp) == sizeof pvd &&
        memcmp(pvd + 1, "CD001", 5) == 0) {
      uint64_t blk = (uint64_t)pvd[128] | ((uint64_t)pvd[129] << 8);
      uint64_t want = (uint64_t)rd32le(pvd + 80) * (blk ? blk : HASHI_PSPIO_SECTOR);
      uint64_t have = (uint64_t)sz;
      if (have < want) {
        if (err && cap) {
          snprintf(err, cap, HASHI_PSPIO_DISC_INCOMPLETE ": the file has %llu of %llu bytes (%u%%)",
                   (unsigned long long)have, (unsigned long long)want,
                   (unsigned)(have * 100u / (want ? want : 1)));
        }
        fclose(fp);
        return NULL;
      }
    }
  }
  FileDisc* f = (FileDisc*)calloc(1, sizeof *f);
  if (!f) {
    fclose(fp);
    if (err && cap) snprintf(err, cap, "out of memory");
    return NULL;
  }
  f->f = fp;
  f->d.user = f;
  f->d.bytes = sz < 0 ? 0 : (uint64_t)sz;
  f->d.read = file_read;
  return &f->d;
}

void hashi_psp_disc_file_close(HashiPspDisc* d) {
  if (!d) return;
  FileDisc* f = (FileDisc*)d->user;
  if (f && f->f) fclose(f->f);
  free(f);
}

uint32_t hashi_psp_disc_sectors(uint64_t off, uint64_t n) {
  if (!n) return 0;
  uint64_t a = off / HASHI_PSPIO_SECTOR;
  uint64_t b = (off + n - 1) / HASHI_PSPIO_SECTOR;
  return (uint32_t)(b - a + 1);
}

static int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static const char* parse_hex(const char* s, uint64_t* v) {
  if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
  if (hexval(*s) < 0) return NULL;
  uint64_t x = 0;
  int digits = 0;
  while (hexval(*s) >= 0) {
    x = (x << 4) | (uint64_t)hexval(*s);
    s++;
    if (++digits > 16) return NULL;
  }
  *v = x;
  return s;
}

int hashi_psp_disc_parse_lbn(const char* s, uint32_t* lbn, uint64_t* size) {
  if (!s) return 0;
  if (*s == '/') s++;
  if (strncmp(s, "sce_lbn", 7) != 0) return 0;
  s += 7;
  uint64_t l, z;
  s = parse_hex(s, &l);
  if (!s) return 0;
  if (strncmp(s, "_size", 5) != 0) return 0;
  s += 5;
  s = parse_hex(s, &z);
  if (!s || *s) return 0;
  if (l > 0xffffffffull) return 0;
  *lbn = (uint32_t)l;
  *size = z;
  return 1;
}

#define DIR_MAX (16u << 20)

static int disc_read(const HashiPspDisc* d, uint64_t off, void* out, size_t n) {
  return d && d->read && off <= d->bytes && n <= d->bytes - off && d->read(d->user, off, out, n);
}

static uint8_t* read_dir(const HashiPspDisc* d, const HashiPspDiscEntry* e) {
  if (!e->is_dir || e->size == 0 || e->size > DIR_MAX) return NULL;
  uint8_t* b = (uint8_t*)malloc((size_t)e->size);
  if (!b) return NULL;
  if (!disc_read(d, (uint64_t)e->lbn * HASHI_PSPIO_SECTOR, b, (size_t)e->size)) {
    free(b);
    return NULL;
  }
  return b;
}

typedef struct {
  uint32_t extent;
  uint32_t size;
  uint8_t flags;
  const uint8_t* name;
  uint8_t nlen;
} Rec;

static int next_rec(const uint8_t* b, size_t n, size_t* pos, Rec* r) {
  for (;;) {
    if (*pos >= n) return 0;
    uint8_t len = b[*pos];
    if (len == 0) {
      *pos = (*pos / HASHI_PSPIO_SECTOR + 1) * HASHI_PSPIO_SECTOR;
      continue;
    }
    if (*pos + len > n || len < 34) return 0;
    const uint8_t* p = b + *pos;
    r->extent = rd32le(p + 2);
    r->size = rd32le(p + 10);
    r->flags = p[25];
    r->nlen = p[32];
    r->name = p + 33;
    if ((size_t)33 + r->nlen > len) return 0;
    *pos += len;
    return 1;
  }
}

static void rec_name(const Rec* r, char out[256]) {
  if (r->nlen == 1 && r->name[0] == 0) { strcpy(out, "."); return; }
  if (r->nlen == 1 && r->name[0] == 1) { strcpy(out, ".."); return; }
  size_t n = r->nlen;
  for (size_t i = 0; i < n; i++) {
    if (r->name[i] == ';') { n = i; break; }
  }
  if (n > 255) n = 255;
  memcpy(out, r->name, n);
  out[n] = 0;
  if (n && out[n - 1] == '.') out[n - 1] = 0;
}

static int ieq(const char* a, const char* b) {
  for (;; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'a' && x <= 'z') x = (char)(x - 32);
    if (y >= 'a' && y <= 'z') y = (char)(y - 32);
    if (x != y) return 0;
    if (!x) return 1;
  }
}

static int32_t root_entry(const HashiPspDisc* d, HashiPspDiscEntry* root) {
  uint8_t pvd[HASHI_PSPIO_SECTOR];
  if (!disc_read(d, 16ull * HASHI_PSPIO_SECTOR, pvd, sizeof pvd)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  if (pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5) != 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  root->lbn = rd32le(pvd + 156 + 2);
  root->size = rd32le(pvd + 156 + 10);
  root->is_dir = 1;
  return 0;
}

int32_t hashi_psp_disc_resolve(const HashiPspDisc* d, const char* path, HashiPspDiscEntry* out) {
  if (!d || !d->read) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  if (!path || !out) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  uint32_t lbn;
  uint64_t sz;
  if (hashi_psp_disc_parse_lbn(path, &lbn, &sz)) {
    uint64_t start = (uint64_t)lbn * HASHI_PSPIO_SECTOR;
    if (start >= d->bytes) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
    if (sz > d->bytes - start) sz = d->bytes - start;
    out->lbn = lbn;
    out->size = sz;
    out->is_dir = 0;
    return 0;
  }
  HashiPspDiscEntry cur;
  int32_t rc = root_entry(d, &cur);
  if (rc) return rc;
  char comp[16][256];
  int depth = 0;
  const char* p = path;
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    const char* e = p;
    while (*e && *e != '/') e++;
    size_t n = (size_t)(e - p);
    if (n >= 256) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
    if (n == 1 && p[0] == '.') { p = e; continue; }
    if (n == 2 && p[0] == '.' && p[1] == '.') {
      if (depth) depth--;
      p = e;
      continue;
    }
    if (depth == 16) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
    memcpy(comp[depth], p, n);
    comp[depth][n] = 0;
    depth++;
    p = e;
  }
  for (int i = 0; i < depth; i++) {
    if (!cur.is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTDIR);
    uint8_t* b = read_dir(d, &cur);
    if (!b) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
    size_t pos = 0, n = (size_t)cur.size;
    Rec r;
    int found = 0;
    char nm[256];
    while (next_rec(b, n, &pos, &r)) {
      if (r.nlen == 1 && r.name[0] <= 1) continue;
      rec_name(&r, nm);
      if (ieq(nm, comp[i])) {
        cur.lbn = r.extent;
        cur.size = r.size;
        cur.is_dir = (r.flags & 2) != 0;
        found = 1;
        break;
      }
    }
    free(b);
    if (!found) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  }
  *out = cur;
  return 0;
}

int32_t hashi_psp_disc_list(const HashiPspDisc* d, const HashiPspDiscEntry* dir, uint32_t idx,
                            char name[256], HashiPspDiscEntry* out) {
  if (!d || !dir || !name || !out) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  uint8_t* b = read_dir(d, dir);
  if (!b) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  size_t pos = 0, n = (size_t)dir->size;
  Rec r;
  uint32_t i = 0;
  int32_t rc = 0;
  while (next_rec(b, n, &pos, &r)) {
    if (i++ != idx) continue;
    rec_name(&r, name);
    out->lbn = r.extent;
    out->size = r.size;
    out->is_dir = (r.flags & 2) != 0;
    rc = 1;
    break;
  }
  free(b);
  return rc;
}
