// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Virtual Memory Stick backends: in-memory case-insensitive tree (memfs) and
// sandboxed host-directory mapping of ms0:/PSP/SAVEDATA (hostfs), plus shared
// path safety, clustered quota accounting, and deterministic whole-store images.
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <hashi/psp_io.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#define HOST_MKDIR(p) _mkdir(p)
#define MS_SEEK64(f, o) _fseeki64((f), (__int64)(o), SEEK_SET)
#else
#define HOST_MKDIR(p) mkdir((p), 0777)
#define MS_SEEK64(f, o) fseeko((f), (off_t)(o), SEEK_SET)
#endif

static int ci_cmp(const char* a, const char* b) {
  for (;; a++, b++) {
    unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
    if (x >= 'a' && x <= 'z') x = (unsigned char)(x - 32);
    if (y >= 'a' && y <= 'z') y = (unsigned char)(y - 32);
    if (x != y) return x < y ? -1 : 1;
    if (!x) return 0;
  }
}

static int path_ok(const char* p) { return hashi_psp_msfs_path_ok(p, 0); }

/* ================= memfs ================= */
typedef struct {
  char path[HASHI_PSPIO_PATH_MAX];
  int is_dir;
  uint8_t* data;
  size_t size, cap;
} MemNode;

struct HashiPspMemFs {
  MemNode* n;
  size_t count, cap;
  uint64_t capacity, used;
  HashiPspMsFs iface;
};

#define MEMFS_MAX_FILE (256u << 20)

static MemNode* mf_find(HashiPspMemFs* f, const char* p) {
  for (size_t i = 0; i < f->count; i++) {
    if (ci_cmp(f->n[i].path, p) == 0) return &f->n[i];
  }
  return NULL;
}

static int mf_parent_ok(HashiPspMemFs* f, const char* p) {
  char par[HASHI_PSPIO_PATH_MAX];
  strcpy(par, p);
  char* s = strrchr(par, '/');
  if (!s) return 1;
  *s = 0;
  MemNode* n = mf_find(f, par);
  return n && n->is_dir;
}

static MemNode* mf_add(HashiPspMemFs* f, const char* p, int is_dir) {
  if (f->count == f->cap) {
    size_t nc = f->cap ? f->cap * 2 : 16;
    MemNode* nn = (MemNode*)realloc(f->n, nc * sizeof *nn);
    if (!nn) return NULL;
    f->n = nn;
    f->cap = nc;
  }
  MemNode* m = &f->n[f->count++];
  memset(m, 0, sizeof *m);
  strcpy(m->path, p);
  m->is_dir = is_dir;
  return m;
}

static int32_t mf_stat(void* u, const char* p, HashiPspMsStat* o) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  if (!*p) { o->is_dir = 1; o->size = 0; return 0; }
  MemNode* n = mf_find(f, p);
  if (!n) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  o->is_dir = n->is_dir;
  o->size = n->size;
  return 0;
}

static int64_t mf_read(void* u, const char* p, uint64_t off, void* buf, size_t n) {
  MemNode* m = mf_find((HashiPspMemFs*)u, p);
  if (!m) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  if (m->is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
  if (off >= m->size) return 0;
  size_t k = m->size - (size_t)off;
  if (k > n) k = n;
  memcpy(buf, m->data + off, k);
  return (int64_t)k;
}

static int64_t mf_write(void* u, const char* p, uint64_t off, const void* buf, size_t n) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  MemNode* m = mf_find(f, p);
  if (!m) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  if (m->is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
  if (off > MEMFS_MAX_FILE || n > MEMFS_MAX_FILE - off) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOSPC);
  size_t end = (size_t)off + n;
  if (end > m->size) {
    if (f->used + (end - m->size) > f->capacity) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOSPC);
    if (end > m->cap) {
      uint8_t* d = (uint8_t*)realloc(m->data, end);
      if (!d) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOSPC);
      m->data = d;
      m->cap = end;
    }
    memset(m->data + m->size, 0, end - m->size);
    f->used += end - m->size;
    m->size = end;
  }
  if (n) memcpy(m->data + off, buf, n);
  return (int64_t)n;
}

static int32_t mf_create(void* u, const char* p, int trunc) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  if (!*p || !path_ok(p)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  MemNode* m = mf_find(f, p);
  if (m) {
    if (m->is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
    if (trunc) { f->used -= m->size; m->size = 0; }
    return 0;
  }
  if (!mf_parent_ok(f, p)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  return mf_add(f, p, 0) ? 0 : HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOSPC);
}

static void mf_drop(HashiPspMemFs* f, MemNode* m) {
  f->used -= m->size;
  free(m->data);
  *m = f->n[--f->count];
}

static int mf_has_children(HashiPspMemFs* f, const char* p) {
  size_t l = strlen(p);
  for (size_t i = 0; i < f->count; i++) {
    const char* q = f->n[i].path;
    if (strlen(q) > l && q[l] == '/') {
      char t[HASHI_PSPIO_PATH_MAX];
      memcpy(t, q, l);
      t[l] = 0;
      if (ci_cmp(t, p) == 0) return 1;
    }
  }
  return 0;
}

static int32_t mf_remove(void* u, const char* p) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  MemNode* m = mf_find(f, p);
  if (!m) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  if (m->is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
  mf_drop(f, m);
  return 0;
}

static int32_t mf_mkdir(void* u, const char* p) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  if (!*p || !path_ok(p)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  if (mf_find(f, p)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EEXIST);
  if (!mf_parent_ok(f, p)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  return mf_add(f, p, 1) ? 0 : HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOSPC);
}

static int32_t mf_rmdir(void* u, const char* p) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  MemNode* m = mf_find(f, p);
  if (!m) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  if (!m->is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTDIR);
  if (mf_has_children(f, m->path)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTEMPTY);
  mf_drop(f, m);
  return 0;
}

static int32_t mf_rename(void* u, const char* a, const char* b) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  MemNode* m = mf_find(f, a);
  if (!m) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  if (!*b || !path_ok(b)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  if (mf_find(f, b)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EEXIST);
  if (!mf_parent_ok(f, b)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  size_t la = strlen(a), lb = strlen(b);
  for (size_t i = 0; i < f->count; i++) {
    MemNode* x = &f->n[i];
    size_t lx = strlen(x->path);
    if (lx >= la && (lx == la || x->path[la] == '/')) {
      char head[HASHI_PSPIO_PATH_MAX];
      memcpy(head, x->path, la);
      head[la] = 0;
      if (ci_cmp(head, a) != 0) continue;
      if (lb + (lx - la) >= HASHI_PSPIO_PATH_MAX) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
      char t[HASHI_PSPIO_PATH_MAX];
      memcpy(t, b, lb);
      memcpy(t + lb, x->path + la, lx - la + 1);
      strcpy(x->path, t);
    }
  }
  return 0;
}

static int cmp_names(const void* a, const void* b) {
  return ci_cmp((const char*)a, (const char*)b);
}

static int32_t mf_list(void* u, const char* dir, uint32_t idx, char name[256], HashiPspMsStat* st) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  if (*dir) {
    MemNode* d = mf_find(f, dir);
    if (!d) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
    if (!d->is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTDIR);
  }
  size_t l = strlen(dir);
  size_t off = l ? l + 1 : 0;
  char (*names)[256] = (char (*)[256])malloc((f->count + 1) * 256);
  if (!names) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  size_t k = 0;
  for (size_t i = 0; i < f->count; i++) {
    const char* q = f->n[i].path;
    if (strlen(q) <= off) continue;
    if (l) {
      char t[HASHI_PSPIO_PATH_MAX];
      memcpy(t, q, l);
      t[l] = 0;
      if (ci_cmp(t, dir) != 0 || q[l] != '/') continue;
    }
    if (strchr(q + off, '/')) continue;
    strncpy(names[k], q + off, 255);
    names[k][255] = 0;
    k++;
  }
  qsort(names, k, 256, cmp_names);
  int32_t rc = 0;
  if (idx < k) {
    strcpy(name, names[idx]);
    char full[HASHI_PSPIO_PATH_MAX + 256];
    snprintf(full, sizeof full, "%s%s%s", dir, l ? "/" : "", name);
    mf_stat(u, full, st);
    rc = 1;
  }
  free(names);
  return rc;
}

static uint64_t mf_capacity(void* u) { return ((HashiPspMemFs*)u)->capacity; }
static uint64_t mf_free(void* u) {
  HashiPspMemFs* f = (HashiPspMemFs*)u;
  return f->capacity - f->used;
}

HashiPspMemFs* hashi_psp_memfs_create(uint64_t capacity) {
  HashiPspMemFs* f = (HashiPspMemFs*)calloc(1, sizeof *f);
  if (!f) return NULL;
  f->capacity = capacity;
  f->iface = (HashiPspMsFs){
    f, mf_stat, mf_read, mf_write, mf_create, mf_remove,
    mf_mkdir, mf_rmdir, mf_rename, mf_list, mf_capacity, mf_free
  };
  mf_add(f, "PSP", 1);
  mf_add(f, "PSP/SAVEDATA", 1);
  return f;
}

void hashi_psp_memfs_destroy(HashiPspMemFs* f) {
  if (!f) return;
  for (size_t i = 0; i < f->count; i++) free(f->n[i].data);
  free(f->n);
  free(f);
}

const HashiPspMsFs* hashi_psp_memfs_iface(HashiPspMemFs* f) { return f ? &f->iface : NULL; }

static int cmp_nodes(const void* a, const void* b) {
  return ci_cmp(((const MemNode*)a)->path, ((const MemNode*)b)->path);
}

uint64_t hashi_psp_memfs_digest(const HashiPspMemFs* f) {
  if (!f) return 0;
  MemNode* tmp = (MemNode*)malloc((f->count + 1) * sizeof *tmp);
  if (!tmp) return 0;
  if (f->count) memcpy(tmp, f->n, f->count * sizeof *tmp);
  qsort(tmp, f->count, sizeof *tmp, cmp_nodes);
  uint64_t h = 0xcbf29ce484222325ull;
#define MIX(b) do { h ^= (uint8_t)(b); h *= 0x100000001b3ull; } while (0)
  for (size_t i = 0; i < f->count; i++) {
    for (const char* c = tmp[i].path; *c; c++) {
      char x = *c;
      if (x >= 'a' && x <= 'z') x = (char)(x - 32);
      MIX(x);
    }
    MIX(0xff);
    MIX(tmp[i].is_dir);
    for (size_t k = 0; k < tmp[i].size; k++) MIX(tmp[i].data[k]);
    MIX(0xfe);
  }
#undef MIX
  free(tmp);
  return h;
}

/* ================= hostfs ================= */
struct HashiPspHostFs {
  char root[1024];
  uint64_t capacity;
  HashiPspMsFs iface;
};

static const char SAVE_PREFIX[] = "PSP/SAVEDATA";

static int32_t hf_map(HashiPspHostFs* h, const char* p, char* out, size_t cap, int* synth_dir) {
  *synth_dir = 0;
  if (!path_ok(p)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  if (!*p || ci_cmp(p, "PSP") == 0) { *synth_dir = 1; return 0; }
  size_t l = sizeof SAVE_PREFIX - 1;
  char head[sizeof SAVE_PREFIX] = {0};
  if (strlen(p) < l) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  memcpy(head, p, l);
  if (ci_cmp(head, SAVE_PREFIX) != 0 || (p[l] && p[l] != '/')) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
  const char* rest = p[l] ? p + l + 1 : "";
  if (snprintf(out, cap, "%s%s%s", h->root, *rest ? "/" : "", rest) >= (int)cap) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
  }
  return 0;
}

static int32_t errno_to_psp(void) {
  switch (errno) {
    case ENOENT:    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
    case EEXIST:    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EEXIST);
    case ENOTDIR:   return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTDIR);
    case EISDIR:    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
    case ENOTEMPTY: return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTEMPTY);
    case ENOSPC:    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOSPC);
    case EACCES:    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EACCES);
    default:        return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  }
}

#define HF_MAP(h, p) char hp[1100]; int sd; int32_t mrc = hf_map((h), (p), hp, sizeof hp, &sd); if (mrc) return mrc

static int32_t hf_stat(void* u, const char* p, HashiPspMsStat* o) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, p);
  if (sd) { o->is_dir = 1; o->size = 0; return 0; }
  struct stat s;
  if (stat(hp, &s) != 0) return errno_to_psp();
  o->is_dir = S_ISDIR(s.st_mode) != 0;
  o->size = o->is_dir ? 0 : (uint64_t)s.st_size;
  return 0;
}

static int64_t hf_read(void* u, const char* p, uint64_t off, void* buf, size_t n) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, p);
  if (sd) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
  FILE* f = fopen(hp, "rb");
  if (!f) return errno_to_psp();
  int64_t r = 0;
  if (MS_SEEK64(f, off) == 0) r = (int64_t)fread(buf, 1, n, f);
  fclose(f);
  return r;
}

static int64_t hf_write(void* u, const char* p, uint64_t off, const void* buf, size_t n) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, p);
  if (sd) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
  FILE* f = fopen(hp, "r+b");
  if (!f) return errno_to_psp();
  int64_t r = HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  if (MS_SEEK64(f, off) == 0 && fwrite(buf, 1, n, f) == n) r = (int64_t)n;
  if (fclose(f) != 0) r = HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOSPC);
  return r;
}

static int32_t hf_create(void* u, const char* p, int trunc) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, p);
  if (sd) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
  FILE* f = fopen(hp, trunc ? "wb" : "ab");
  if (!f) return errno_to_psp();
  fclose(f);
  return 0;
}

static int32_t hf_remove(void* u, const char* p) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, p);
  if (sd) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EACCES);
  return unlink(hp) == 0 ? 0 : errno_to_psp();
}

static int32_t hf_mkdir(void* u, const char* p) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, p);
  if (sd) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EEXIST);
  return HOST_MKDIR(hp) == 0 ? 0 : errno_to_psp();
}

static int32_t hf_rmdir(void* u, const char* p) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, p);
  if (sd) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EACCES);
  return rmdir(hp) == 0 ? 0 : errno_to_psp();
}

static int32_t hf_rename(void* u, const char* a, const char* b) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  char ha[1100], hb[1100];
  int s1, s2;
  int32_t r = hf_map(h, a, ha, sizeof ha, &s1);
  if (r) return r;
  r = hf_map(h, b, hb, sizeof hb, &s2);
  if (r) return r;
  if (s1 || s2) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EACCES);
  struct stat s;
  if (stat(hb, &s) == 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EEXIST);
  return rename(ha, hb) == 0 ? 0 : errno_to_psp();
}

static int32_t hf_list(void* u, const char* dir, uint32_t idx, char name[256], HashiPspMsStat* st) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  HF_MAP(h, dir);
  if (sd) {
    const char* only = *dir ? "SAVEDATA" : "PSP";
    if (idx != 0) return 0;
    strcpy(name, only);
    st->is_dir = 1;
    st->size = 0;
    return 1;
  }
  DIR* d = opendir(hp);
  if (!d) return errno_to_psp();
  size_t cap = 64, k = 0;
  char (*names)[256] = (char (*)[256])malloc(cap * 256);
  struct dirent* e;
  while (names && (e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if (k == cap) {
      cap *= 2;
      char (*nn)[256] = (char (*)[256])realloc(names, cap * 256);
      if (!nn) { free(names); names = NULL; break; }
      names = nn;
    }
    size_t dn = strlen(e->d_name);
    if (dn > 255) dn = 255;
    memcpy(names[k], e->d_name, dn);
    names[k][dn] = 0;
    k++;
  }
  closedir(d);
  if (!names) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  qsort(names, k, 256, cmp_names);
  int32_t rc = 0;
  if (idx < k) {
    strcpy(name, names[idx]);
    char full[HASHI_PSPIO_PATH_MAX + 256];
    snprintf(full, sizeof full, "%s/%s", dir, name);
    if (hf_stat(u, full, st) == 0) rc = 1;
    else rc = HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  }
  free(names);
  return rc;
}

static uint64_t hf_used(const char* dir, int depth) {
  uint64_t t = 0;
  DIR* d = opendir(dir);
  struct dirent* e;
  if (!d) return 0;
  while ((e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    char p[1400];
    if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p) continue;
    struct stat s;
    if (stat(p, &s) != 0) continue;
    if (S_ISDIR(s.st_mode)) {
      if (depth < 8) t += hf_used(p, depth + 1);
    } else {
      t += (uint64_t)s.st_size;
    }
  }
  closedir(d);
  return t;
}

static uint64_t hf_capacity(void* u) { return ((HashiPspHostFs*)u)->capacity; }
static uint64_t hf_free(void* u) {
  HashiPspHostFs* h = (HashiPspHostFs*)u;
  uint64_t used = hf_used(h->root, 0);
  return used >= h->capacity ? 0 : h->capacity - used;
}

HashiPspHostFs* hashi_psp_hostfs_create(const char* root, uint64_t capacity) {
  if (!root || strlen(root) >= sizeof(((HashiPspHostFs*)0)->root)) return NULL;
  HashiPspHostFs* h = (HashiPspHostFs*)calloc(1, sizeof *h);
  if (!h) return NULL;
  strcpy(h->root, root);
  size_t l = strlen(h->root);
  while (l > 1 && h->root[l - 1] == '/') h->root[--l] = 0;
  h->capacity = capacity;
  h->iface = (HashiPspMsFs){
    h, hf_stat, hf_read, hf_write, hf_create, hf_remove,
    hf_mkdir, hf_rmdir, hf_rename, hf_list, hf_capacity, hf_free
  };
  return h;
}

void hashi_psp_hostfs_destroy(HashiPspHostFs* h) { free(h); }
const HashiPspMsFs* hashi_psp_hostfs_iface(HashiPspHostFs* h) { return h ? &h->iface : NULL; }

/* ================= shared store services ================= */
static int bad_char(unsigned char ch, int strict) {
  if (ch < 0x20 || ch == 0x7f) return 1;
  if (strchr("\\:*?\"<>|", ch)) return 1;
  if (strict && !((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                  (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.')) {
    return 1;
  }
  return 0;
}

int hashi_psp_msfs_path_ok(const char* p, int strict) {
  if (!p || strlen(p) >= HASHI_PSPIO_PATH_MAX) return 0;
  if (!*p) return 1;
  size_t part = 0, maxpart = strict ? 40 : 255;
  for (const char* q = p;; q++) {
    unsigned char ch = (unsigned char)*q;
    if (ch == '/' || !ch) {
      if (!part) return 0;
      if (part <= 2 && q[-1] == '.' && (part == 1 || q[-2] == '.')) return 0;
      if (!ch) return 1;
      part = 0;
    } else {
      if (bad_char(ch, strict)) return 0;
      if (strict && part == 0 && ch == '.') return 0;
      if (++part > maxpart) return 0;
    }
  }
}

int hashi_psp_msfs_name_ok(const char* n, size_t max_len) {
  if (!n) return 0;
  size_t l = strlen(n);
  return l && l <= max_len && !strchr(n, '/') && hashi_psp_msfs_path_ok(n, 1);
}

static int is_protected(const char* p) {
  return !*p || ci_cmp(p, "PSP") == 0 || ci_cmp(p, SAVE_PREFIX) == 0;
}

typedef struct {
  char name[256];
  HashiPspMsStat st;
} MsEnt;

static int64_t ms_entries(const HashiPspMsFs* ms, const char* dir, MsEnt** out) {
  size_t cap = 16, k = 0;
  MsEnt* e = (MsEnt*)malloc(cap * sizeof *e);
  if (!e) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  for (uint32_t i = 0;; i++) {
    if (k == cap) {
      cap *= 2;
      MsEnt* t = (MsEnt*)realloc(e, cap * sizeof *e);
      if (!t) { free(e); return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO); }
      e = t;
    }
    int32_t rc = ms->list(ms->user, dir, i, e[k].name, &e[k].st);
    if (rc < 0) { free(e); return rc; }
    if (rc == 0) break;
    k++;
  }
  *out = e;
  return (int64_t)k;
}

static int join_path(char* out, size_t cap, const char* dir, const char* name) {
  int n = snprintf(out, cap, "%s%s%s", dir, *dir ? "/" : "", name);
  return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

static uint64_t used_rec(const HashiPspMsFs* ms, const char* dir, uint32_t cluster, int depth) {
  uint64_t used = 0;
  MsEnt* e = NULL;
  if (depth >= 8) return 0;
  int64_t n = ms_entries(ms, dir, &e);
  if (n < 0) return 0;
  for (int64_t i = 0; i < n; i++) {
    char sub[HASHI_PSPIO_PATH_MAX];
    if (e[i].st.is_dir) {
      if (join_path(sub, sizeof sub, dir, e[i].name) == 0) {
        used += used_rec(ms, sub, cluster, depth + 1);
      }
    } else {
      used += cluster ? ((e[i].st.size + cluster - 1) / cluster * cluster) : e[i].st.size;
    }
  }
  free(e);
  return used;
}

uint64_t hashi_psp_msfs_used_clustered(const HashiPspMsFs* ms, const char* dir, uint32_t cluster) {
  return (ms && dir) ? used_rec(ms, dir, cluster, 0) : 0;
}

int32_t hashi_psp_msfs_mkdirs(const HashiPspMsFs* ms, const char* path) {
  char t[HASHI_PSPIO_PATH_MAX];
  if (!ms || !hashi_psp_msfs_path_ok(path, 0) || strlen(path) >= sizeof t) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  }
  for (size_t i = 0;; i++) {
    if (path[i] == '/' || !path[i]) {
      if (i) {
        memcpy(t, path, i);
        t[i] = 0;
        HashiPspMsStat st;
        int32_t rc = ms->stat(ms->user, t, &st);
        if (rc == 0) {
          if (!st.is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTDIR);
        } else {
          rc = ms->mkdir(ms->user, t);
          if (rc < 0) return rc;
        }
      }
      if (!path[i]) return 0;
    }
  }
}

static int32_t rmtree_rec(const HashiPspMsFs* ms, const char* path, int depth) {
  HashiPspMsStat st;
  if (!ms || !hashi_psp_msfs_path_ok(path, 0)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  int32_t rc = ms->stat(ms->user, path, &st);
  if (rc == HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT)) return 0;
  if (rc < 0) return rc;
  if (!st.is_dir) return ms->remove(ms->user, path);
  if (depth >= 10) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
  MsEnt* e = NULL;
  int64_t n = ms_entries(ms, path, &e);
  if (n < 0) return (int32_t)n;
  int32_t first = 0;
  for (int64_t i = 0; i < n; i++) {
    char sub[HASHI_PSPIO_PATH_MAX];
    if (join_path(sub, sizeof sub, path, e[i].name)) {
      if (!first) first = HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
      continue;
    }
    int32_t r = rmtree_rec(ms, sub, depth + 1);
    if (r < 0 && !first) first = r;
  }
  free(e);
  if (!first && !is_protected(path)) first = ms->rmdir(ms->user, path);
  return first;
}

int32_t hashi_psp_msfs_remove_tree(const HashiPspMsFs* ms, const char* path) {
  return rmtree_rec(ms, path, 0);
}

/* ---- Deterministic whole-store image: "HMSF" | u32 1 | u32 count | { u16 pathlen | path | u32 size | bytes }* ---- */
typedef struct {
  uint8_t* buf;
  size_t cap, pos;
  int fail;
  uint32_t count;
} ImgSink;

static void img_put(ImgSink* k, const void* d, size_t n) {
  if (k->buf) {
    if (n > k->cap - k->pos) k->fail = 1;
    else if (n) memcpy(k->buf + k->pos, d, n);
  }
  k->pos += n;
}

static void img_u32(ImgSink* k, uint32_t v) {
  uint8_t t[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
  img_put(k, t, 4);
}

static void img_entry(ImgSink* k, const char* path, int is_dir, const HashiPspMsFs* ms, uint64_t size) {
  char pp[HASHI_PSPIO_PATH_MAX + 2];
  snprintf(pp, sizeof pp, "%s%s", path, is_dir ? "/" : "");
  uint16_t pl = (uint16_t)strlen(pp);
  uint8_t t[2] = { (uint8_t)pl, (uint8_t)(pl >> 8) };
  if (size > 0xffffffffu) { k->fail = 1; return; }
  img_put(k, t, 2);
  img_put(k, pp, pl);
  img_u32(k, (uint32_t)size);
  if (!is_dir && size) {
    if (k->buf) {
      if (size > k->cap - k->pos) k->fail = 1;
      else if (ms->read(ms->user, path, 0, k->buf + k->pos, (size_t)size) != (int64_t)size) k->fail = 1;
    }
    k->pos += (size_t)size;
  }
  k->count++;
}

static void img_walk(const HashiPspMsFs* ms, const char* dir, ImgSink* k, int depth) {
  MsEnt* e = NULL;
  int64_t n = depth < 10 ? ms_entries(ms, dir, &e) : -1;
  if (n < 0) { k->fail = 1; return; }
  for (int64_t i = 0; i < n && !k->fail; i++) {
    char sub[HASHI_PSPIO_PATH_MAX];
    if (join_path(sub, sizeof sub, dir, e[i].name) || !hashi_psp_msfs_path_ok(sub, 0)) {
      k->fail = 1;
      break;
    }
    img_entry(k, sub, e[i].st.is_dir, ms, e[i].st.size);
    if (e[i].st.is_dir) img_walk(ms, sub, k, depth + 1);
  }
  free(e);
}

size_t hashi_psp_msfs_image_save(const HashiPspMsFs* ms, uint8_t* out, size_t cap) {
  if (!ms) return 0;
  ImgSink k = { out, cap, 0, 0, 0 };
  img_put(&k, "HMSF", 4);
  img_u32(&k, 1);
  img_u32(&k, 0);
  img_walk(ms, SAVE_PREFIX, &k, 0);
  if (k.fail) return 0;
  if (out) {
    out[8] = (uint8_t)k.count;
    out[9] = (uint8_t)(k.count >> 8);
    out[10] = (uint8_t)(k.count >> 16);
    out[11] = (uint8_t)(k.count >> 24);
  }
  return k.pos;
}

static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int img_apply(const HashiPspMsFs* dst, const uint8_t* in, size_t n) {
  if (!in || n < 12 || memcmp(in, "HMSF", 4) != 0 || rd32(in + 4) != 1) return -1;
  uint32_t count = rd32(in + 8);
  size_t pos = 12;
  const size_t pre = sizeof SAVE_PREFIX;
  for (uint32_t i = 0; i < count; i++) {
    if (n - pos < 2) return -1;
    size_t pl = (size_t)in[pos] | ((size_t)in[pos + 1] << 8);
    pos += 2;
    if (pl <= pre || pl >= HASHI_PSPIO_PATH_MAX || n - pos < pl + 4) return -1;
    char path[HASHI_PSPIO_PATH_MAX];
    memcpy(path, in + pos, pl);
    path[pl] = 0;
    pos += pl;
    uint32_t sz = rd32(in + pos);
    pos += 4;
    if (sz > n - pos) return -1;
    int is_dir = (path[pl - 1] == '/');
    if (is_dir) {
      path[pl - 1] = 0;
      if (sz) return -1;
    }
    if ((strncmp(path, SAVE_PREFIX, pre - 1) != 0 || path[pre - 1] != '/') ||
        !hashi_psp_msfs_path_ok(path, 0) || (is_dir && pl - 1 <= pre)) {
      return -1;
    }
    if (is_dir) {
      if (hashi_psp_msfs_mkdirs(dst, path) < 0) return -1;
    } else {
      char par[HASHI_PSPIO_PATH_MAX];
      strcpy(par, path);
      *strrchr(par, '/') = 0;
      if (hashi_psp_msfs_mkdirs(dst, par) < 0 || dst->create(dst->user, path, 1) < 0) return -1;
      if (sz && dst->write(dst->user, path, 0, in + pos, sz) != (int64_t)sz) return -1;
    }
    pos += sz;
  }
  return pos == n ? 0 : -1;
}

int hashi_psp_msfs_image_validate(const HashiPspMsFs* ms, const uint8_t* in, size_t n) {
  if (!ms || !in) return 0;
  uint64_t cap = ms->capacity ? ms->capacity(ms->user) : 0;
  HashiPspMemFs* tmp = hashi_psp_memfs_create(cap ? cap : ~(uint64_t)0 >> 1);
  if (!tmp) return 0;
  int rc = img_apply(hashi_psp_memfs_iface(tmp), in, n);
  hashi_psp_memfs_destroy(tmp);
  return rc == 0;
}

int hashi_psp_msfs_image_load(const HashiPspMsFs* ms, const uint8_t* in, size_t n) {
  if (!hashi_psp_msfs_image_validate(ms, in, n)) return -1;
  if (hashi_psp_msfs_remove_tree(ms, SAVE_PREFIX) < 0) return -1;
  return img_apply(ms, in, n);
}
