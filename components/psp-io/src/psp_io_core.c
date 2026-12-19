// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Virtual PSP I/O device: fd table, disc0:/ms0:/umd1: routing, async completion
// slots, UMD drive status, deterministic two-phase state codec, and FIPS 180-4 SHA-256.
#include <hashi/psp_io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint8_t used, kind, closed, pad;
  uint32_t flags;
  char path[HASHI_PSPIO_PATH_MAX];
  int64_t pos;
  uint32_t dir_idx;
  HashiPspDiscEntry de;
  uint32_t async_state, async_cmd;
  int64_t async_result;
  uint64_t async_done_ns;
} Fd;

struct HashiPspIo {
  HashiPspIoConfig cfg;
  HashiPspIoTiming timing;
  Fd fd[HASHI_PSPIO_MAX_FDS];
  uint32_t umd_stat, umd_cbid;
  uint32_t umd_replace_prohibited;
  uint64_t sectors_read;
};

const HashiPspIoTiming hashi_psp_io_default_timing = {
  0ull,       /* disc_open_ns */
  100000ull,  /* disc_request_ns */
  20470ull,   /* disc_sector_ns */
  100000ull,  /* ms_open_ns */
  300000ull,  /* ms_request_ns */
  30000ull,   /* ms_sector_ns */
  100000ull,  /* close_ns */
  1000000ull, /* getstat_ns */
  100000ull,  /* ioctl_ns */
  0ull        /* umd_block_sector_ns */
};

HashiPspIo* hashi_psp_io_create(const HashiPspIoConfig* cfg) {
  if (!cfg || !cfg->host.now_ns) return NULL;
  HashiPspIo* io = (HashiPspIo*)calloc(1, sizeof *io);
  if (!io) return NULL;
  io->cfg = *cfg;
  io->timing = cfg->timing ? *cfg->timing : hashi_psp_io_default_timing;
  io->cfg.timing = &io->timing;
  for (int i = 0; i < 3; i++) {
    io->fd[i].used = 1;
    io->fd[i].kind = HASHI_PSPIO_FD_STD;
    io->fd[i].flags = (i == 0) ? HASHI_PSPIO_O_RDONLY : HASHI_PSPIO_O_WRONLY;
  }
  io->umd_stat = (cfg->disc.read && cfg->disc.bytes) ? HASHI_PSPIO_UMD_STAT_READY : HASHI_PSPIO_UMD_NOT_PRESENT;
  return io;
}

void hashi_psp_io_destroy(HashiPspIo* io) { free(io); }

uint64_t hashi_psp_io_now(const HashiPspIo* io) { return io->cfg.host.now_ns(io->cfg.host.user); }
const HashiPspIoTiming* hashi_psp_io_timing(const HashiPspIo* io) { return &io->timing; }
const HashiPspDisc* hashi_psp_io_disc(const HashiPspIo* io) { return &io->cfg.disc; }
int hashi_psp_io_umd_notify_on_register(const HashiPspIo* io) { return io->cfg.umd_notify_on_register; }
uint64_t hashi_psp_io_sectors_read(const HashiPspIo* io) { return io->sectors_read; }
uint32_t hashi_psp_io_umd_stat(const HashiPspIo* io) { return io->umd_stat; }
uint32_t hashi_psp_io_umd_cbid(const HashiPspIo* io) { return io->umd_cbid; }
void hashi_psp_io_set_umd_cb(HashiPspIo* io, uint32_t cbid) { io->umd_cbid = cbid; }

void hashi_psp_io_umd_set_stat(HashiPspIo* io, uint32_t stat) {
  if (stat == io->umd_stat) return;
  io->umd_stat = stat;
  if (io->umd_cbid && io->cfg.host.notify_callback) {
    io->cfg.host.notify_callback(io->cfg.host.user, io->umd_cbid, stat);
  }
}

int hashi_psp_io_umd_replacement_allowed(const HashiPspIo* io) { return !io->umd_replace_prohibited; }

int hashi_psp_io_umd_set_replace_allowed(HashiPspIo* io, int allowed) {
  if (!io->cfg.umd_replace_policy) return 0;
  io->umd_replace_prohibited = !allowed;
  return 1;
}

int hashi_psp_io_umd_request_replace(HashiPspIo* io, uint32_t stat) {
  if (!hashi_psp_io_umd_replacement_allowed(io)) return 0;
  hashi_psp_io_umd_set_stat(io, stat);
  return 1;
}

int hashi_psp_io_fd_count(const HashiPspIo* io) {
  int n = 0;
  for (int i = 0; i < HASHI_PSPIO_MAX_FDS; i++) n += io->fd[i].used;
  return n;
}

int64_t hashi_psp_io_fd_pos(const HashiPspIo* io, int fd) {
  return (fd >= 0 && fd < HASHI_PSPIO_MAX_FDS && io->fd[fd].used) ? io->fd[fd].pos : -1;
}

enum { DEV_NONE = 0, DEV_DISC, DEV_MS, DEV_UMDBLK };

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int split_device(const char* p, const char** rest) {
  if (!p) return DEV_NONE;
  const char* c = strchr(p, ':');
  if (!c || c == p || c - p > 8) return DEV_NONE;
  char d[9];
  size_t n = (size_t)(c - p);
  for (size_t i = 0; i < n; i++) d[i] = (char)lower((unsigned char)p[i]);
  d[n] = 0;
  *rest = c + 1;
  if (!strcmp(d, "umd1")) return DEV_UMDBLK;
  if ((!strcmp(d, "umd0") || !strcmp(d, "umd")) && (!**rest || !strcmp(*rest, "/"))) return DEV_UMDBLK;
  if (!strcmp(d, "disc0") || !strcmp(d, "umd0") || !strcmp(d, "umd")) return DEV_DISC;
  if (!strcmp(d, "ms0") || !strcmp(d, "fatms0") || !strcmp(d, "ms") || !strcmp(d, "fatms")) return DEV_MS;
  return DEV_NONE;
}

static int32_t normalise(const char* in, char out[HASHI_PSPIO_PATH_MAX]) {
  const char* comp[32];
  size_t clen[32];
  int depth = 0;
  const char* p = in;
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    const char* e = p;
    while (*e && *e != '/') e++;
    size_t n = (size_t)(e - p);
    if (n == 1 && p[0] == '.') { p = e; continue; }
    if (n == 2 && p[0] == '.' && p[1] == '.') { if (depth) depth--; p = e; continue; }
    if (depth == 32) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
    comp[depth] = p;
    clen[depth] = n;
    depth++;
    p = e;
  }
  size_t o = 0;
  for (int i = 0; i < depth; i++) {
    if (o + clen[i] + 2 > HASHI_PSPIO_PATH_MAX) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
    if (i) out[o++] = '/';
    memcpy(out + o, comp[i], clen[i]);
    o += clen[i];
  }
  out[o] = 0;
  return 0;
}

static uint32_t ms_blocks(uint64_t off, uint64_t n) {
  if (!n) return 0;
  return (uint32_t)((off + n - 1) / 512 - off / 512 + 1);
}

static int alloc_fd(HashiPspIo* io) {
  for (int i = HASHI_PSPIO_FIRST_FD; i < HASHI_PSPIO_MAX_FDS; i++) {
    if (!io->fd[i].used) return i;
  }
  return -1;
}

static Fd* get_fd(HashiPspIo* io, int fd) {
  if (fd < 0 || fd >= HASHI_PSPIO_MAX_FDS) return NULL;
  Fd* f = &io->fd[fd];
  return (f->used && !f->closed) ? f : NULL;
}

int32_t hashi_psp_io_open(HashiPspIo* io, const char* path, uint32_t flags, uint32_t mode, uint64_t* ns) {
  (void)mode;
  if (ns) *ns = 0;
  const char* rest = NULL;
  int dev = split_device(path, &rest);
  if (dev == DEV_NONE) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  if (strlen(rest) >= HASHI_PSPIO_PATH_MAX) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
  uint32_t acc = flags & 3u;
  if (acc == 0) acc = HASHI_PSPIO_O_RDONLY;
  int fdn = alloc_fd(io);

  if (dev == DEV_UMDBLK) {
    if (*rest && strcmp(rest, "/") != 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT);
    if (!io->cfg.disc.read) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
    if ((acc & HASHI_PSPIO_O_WRONLY) || (flags & (HASHI_PSPIO_O_APPEND | HASHI_PSPIO_O_CREAT | HASHI_PSPIO_O_TRUNC))) {
      return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EROFS);
    }
    if (fdn < 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EMFILE);
    Fd* f = &io->fd[fdn];
    memset(f, 0, sizeof *f);
    f->used = 1;
    f->kind = HASHI_PSPIO_FD_UMD_BLOCK;
    f->flags = flags;
    strcpy(f->path, "umd1:");
    if (ns) *ns = io->timing.disc_open_ns;
    return fdn;
  }

  if (dev == DEV_DISC) {
    if ((acc & HASHI_PSPIO_O_WRONLY) || (flags & (HASHI_PSPIO_O_APPEND | HASHI_PSPIO_O_CREAT | HASHI_PSPIO_O_TRUNC))) {
      return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EROFS);
    }
    HashiPspDiscEntry de;
    int32_t rc = hashi_psp_disc_resolve(&io->cfg.disc, rest, &de);
    if (rc) return rc;
    if (de.is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
    if (fdn < 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EMFILE);
    Fd* f = &io->fd[fdn];
    memset(f, 0, sizeof *f);
    f->used = 1;
    f->kind = HASHI_PSPIO_FD_DISC_FILE;
    f->flags = flags;
    strcpy(f->path, rest);
    f->de = de;
    if (ns) *ns = io->timing.disc_open_ns;
    return fdn;
  }

  if (!io->cfg.ms) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  char np[HASHI_PSPIO_PATH_MAX];
  int32_t rc = normalise(rest, np);
  if (rc) return rc;
  const HashiPspMsFs* fs = io->cfg.ms;
  HashiPspMsStat st;
  rc = fs->stat(fs->user, np, &st);
  if (rc == 0) {
    if (st.is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EISDIR);
    if ((flags & HASHI_PSPIO_O_CREAT) && (flags & HASHI_PSPIO_O_EXCL)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EEXIST);
    if ((flags & HASHI_PSPIO_O_TRUNC) && (acc & HASHI_PSPIO_O_WRONLY)) {
      rc = fs->create(fs->user, np, 1);
      if (rc) return rc;
    }
  } else if (rc == HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOENT)) {
    if (!(flags & HASHI_PSPIO_O_CREAT)) return rc;
    rc = fs->create(fs->user, np, 0);
    if (rc) return rc;
  } else {
    return rc;
  }
  if (fdn < 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EMFILE);
  Fd* f = &io->fd[fdn];
  memset(f, 0, sizeof *f);
  f->used = 1;
  f->kind = HASHI_PSPIO_FD_MS_FILE;
  f->flags = flags;
  strcpy(f->path, np);
  if (ns) *ns = io->timing.ms_open_ns;
  return fdn;
}

uint64_t hashi_psp_io_read_span(const HashiPspIo* io, int fd, uint32_t n) {
  if (fd < 0 || fd >= HASHI_PSPIO_MAX_FDS || !io->fd[fd].used || io->fd[fd].closed) return 0;
  return io->fd[fd].kind == HASHI_PSPIO_FD_UMD_BLOCK ? (uint64_t)n * HASHI_PSPIO_SECTOR : n;
}

int hashi_psp_io_fd_kind(const HashiPspIo* io, int fd) {
  return (fd >= 0 && fd < HASHI_PSPIO_MAX_FDS && io->fd[fd].used) ? io->fd[fd].kind : 0;
}

const char* hashi_psp_io_fd_path(const HashiPspIo* io, int fd) {
  return (fd >= 0 && fd < HASHI_PSPIO_MAX_FDS && io->fd[fd].used) ? io->fd[fd].path : "";
}

int32_t hashi_psp_io_close(HashiPspIo* io, int fd) {
  Fd* f = get_fd(io, fd);
  if (!f) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  if (f->kind == HASHI_PSPIO_FD_STD) return 0;
  memset(f, 0, sizeof *f);
  return 0;
}

int32_t hashi_psp_io_close_deferred(HashiPspIo* io, int fd, uint64_t done_ns) {
  Fd* f = get_fd(io, fd);
  if (!f) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  if (f->async_state) return HASHI_PSPIO_ERR_ASYNC_BUSY;
  if (f->kind != HASHI_PSPIO_FD_STD) f->closed = 1;
  f->async_state = HASHI_PSPIO_ASYNC_PENDING;
  f->async_cmd = HASHI_PSPIO_ACMD_CLOSE;
  f->async_result = 0;
  f->async_done_ns = done_ns;
  return 0;
}

int64_t hashi_psp_io_read(HashiPspIo* io, int fd, void* dst, uint32_t n, uint64_t* ns) {
  if (ns) *ns = 0;
  Fd* f = get_fd(io, fd);
  if (!f) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  if (f->kind == HASHI_PSPIO_FD_STD) return 0;
  if (f->kind != HASHI_PSPIO_FD_DISC_FILE && f->kind != HASHI_PSPIO_FD_MS_FILE &&
      f->kind != HASHI_PSPIO_FD_UMD_BLOCK) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  }
  if (!(f->flags & HASHI_PSPIO_O_RDONLY)) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);

  if (f->kind == HASHI_PSPIO_FD_UMD_BLOCK) {
    uint64_t total = io->cfg.disc.bytes / HASHI_PSPIO_SECTOR;
    uint64_t k = n;
    if (f->pos < 0 || (uint64_t)f->pos >= total || n == 0) return 0;
    if ((uint64_t)f->pos + k > total) k = total - (uint64_t)f->pos;
    if (!io->cfg.disc.read(io->cfg.disc.user, (uint64_t)f->pos * HASHI_PSPIO_SECTOR, dst, (size_t)(k * HASHI_PSPIO_SECTOR))) {
      return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
    }
    io->sectors_read += k;
    if (ns) {
      *ns = k * io->timing.umd_block_sector_ns;
      if (*ns < io->timing.disc_request_ns) *ns = io->timing.disc_request_ns;
    }
    f->pos += (int64_t)k;
    return (int64_t)k;
  }

  if (f->kind == HASHI_PSPIO_FD_DISC_FILE) {
    uint64_t size = f->de.size;
    if (f->pos < 0 || (uint64_t)f->pos >= size || n == 0) return 0;
    uint64_t k = size - (uint64_t)f->pos;
    if (k > n) k = n;
    uint64_t abs_off = (uint64_t)f->de.lbn * HASHI_PSPIO_SECTOR + (uint64_t)f->pos;
    if (!io->cfg.disc.read(io->cfg.disc.user, abs_off, dst, (size_t)k)) {
      return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EIO);
    }
    uint32_t secs = hashi_psp_disc_sectors((uint64_t)f->pos, k);
    io->sectors_read += secs;
    if (ns) {
      *ns = (uint64_t)secs * io->timing.disc_sector_ns;
      if (*ns < io->timing.disc_request_ns) *ns = io->timing.disc_request_ns;
    }
    f->pos += (int64_t)k;
    return (int64_t)k;
  }

  const HashiPspMsFs* fs = io->cfg.ms;
  int64_t r = fs->read(fs->user, f->path, (uint64_t)f->pos, dst, n);
  if (r < 0) return r;
  if (ns && r > 0) *ns = io->timing.ms_request_ns + (uint64_t)ms_blocks((uint64_t)f->pos, (uint64_t)r) * io->timing.ms_sector_ns;
  f->pos += r;
  return r;
}

int64_t hashi_psp_io_write(HashiPspIo* io, int fd, const void* src, uint32_t n, uint64_t* ns) {
  if (ns) *ns = 0;
  Fd* f = get_fd(io, fd);
  if (!f) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  if (f->kind == HASHI_PSPIO_FD_STD) {
    if (fd == 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
    if (io->cfg.host.write_stdio) io->cfg.host.write_stdio(io->cfg.host.user, fd, src, n);
    return n;
  }
  if (f->kind != HASHI_PSPIO_FD_MS_FILE || !(f->flags & HASHI_PSPIO_O_WRONLY)) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  }
  const HashiPspMsFs* fs = io->cfg.ms;
  if (f->flags & HASHI_PSPIO_O_APPEND) {
    HashiPspMsStat st;
    int32_t rc = fs->stat(fs->user, f->path, &st);
    if (rc) return rc;
    f->pos = (int64_t)st.size;
  }
  int64_t r = fs->write(fs->user, f->path, (uint64_t)f->pos, src, n);
  if (r < 0) return r;
  if (ns && r > 0) *ns = io->timing.ms_request_ns + (uint64_t)ms_blocks((uint64_t)f->pos, (uint64_t)r) * io->timing.ms_sector_ns;
  f->pos += r;
  return r;
}

int64_t hashi_psp_io_lseek(HashiPspIo* io, int fd, int64_t off, int whence) {
  Fd* f = get_fd(io, fd);
  if (!f) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  if (f->kind != HASHI_PSPIO_FD_DISC_FILE && f->kind != HASHI_PSPIO_FD_MS_FILE &&
      f->kind != HASHI_PSPIO_FD_UMD_BLOCK) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ESPIPE);
  }
  int64_t base;
  if (whence == HASHI_PSPIO_SEEK_SET) {
    base = 0;
  } else if (whence == HASHI_PSPIO_SEEK_CUR) {
    base = f->pos;
  } else if (whence == HASHI_PSPIO_SEEK_END) {
    if (f->kind == HASHI_PSPIO_FD_UMD_BLOCK) base = (int64_t)(io->cfg.disc.bytes / HASHI_PSPIO_SECTOR);
    else if (f->kind == HASHI_PSPIO_FD_DISC_FILE) base = (int64_t)f->de.size;
    else {
      HashiPspMsStat st;
      const HashiPspMsFs* fs = io->cfg.ms;
      int32_t rc = fs->stat(fs->user, f->path, &st);
      if (rc) return rc;
      base = (int64_t)st.size;
    }
  } else {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  }
  if ((off > 0 && base > INT64_MAX - off) || (off < 0 && base < INT64_MIN - off)) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  }
  int64_t np = base + off;
  if (np < 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  f->pos = np;
  return np;
}

static void put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static void encode_stat(uint8_t out[88], int is_dir, uint64_t size, int on_disc, uint32_t lba) {
  memset(out, 0, 88);
  put32(out + 0, (is_dir ? 0x1000u : 0x2000u) | (on_disc ? 0x16du : 0x1ffu));
  put32(out + 4, is_dir ? 0x10u : 0x20u);
  put64(out + 8, is_dir ? 0 : size);
  for (int t = 0; t < 3; t++) {
    uint8_t* d = out + 16 + 16 * t;
    put16(d + 0, 2008);
    put16(d + 2, 1);
    put16(d + 4, 1);
  }
  if (on_disc) put32(out + 64, lba);
}

int32_t hashi_psp_io_getstat(HashiPspIo* io, const char* path, uint8_t out[88]) {
  const char* rest = NULL;
  int dev = split_device(path, &rest);
  if (dev == DEV_NONE || dev == DEV_UMDBLK) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  if (dev == DEV_DISC) {
    HashiPspDiscEntry de;
    int32_t rc = hashi_psp_disc_resolve(&io->cfg.disc, rest, &de);
    if (rc) return rc;
    encode_stat(out, de.is_dir, de.size, 1, de.lbn);
    return 0;
  }
  if (!io->cfg.ms) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  char np[HASHI_PSPIO_PATH_MAX];
  int32_t rc = normalise(rest, np);
  if (rc) return rc;
  HashiPspMsStat st;
  rc = io->cfg.ms->stat(io->cfg.ms->user, np, &st);
  if (rc) return rc;
  encode_stat(out, st.is_dir, st.size, 0, 0);
  return 0;
}

int32_t hashi_psp_io_dopen(HashiPspIo* io, const char* path) {
  const char* rest = NULL;
  int dev = split_device(path, &rest);
  if (dev == DEV_NONE || dev == DEV_UMDBLK) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  int fdn = alloc_fd(io);
  if (dev == DEV_DISC) {
    HashiPspDiscEntry de;
    int32_t rc = hashi_psp_disc_resolve(&io->cfg.disc, rest, &de);
    if (rc) return rc;
    if (!de.is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTDIR);
    if (fdn < 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EMFILE);
    Fd* f = &io->fd[fdn];
    memset(f, 0, sizeof *f);
    f->used = 1;
    f->kind = HASHI_PSPIO_FD_DISC_DIR;
    strcpy(f->path, rest);
    f->de = de;
    return fdn;
  }
  if (!io->cfg.ms) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  char np[HASHI_PSPIO_PATH_MAX];
  int32_t rc = normalise(rest, np);
  if (rc) return rc;
  HashiPspMsStat st;
  rc = io->cfg.ms->stat(io->cfg.ms->user, np, &st);
  if (rc) return rc;
  if (!st.is_dir) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENOTDIR);
  if (fdn < 0) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EMFILE);
  Fd* f = &io->fd[fdn];
  memset(f, 0, sizeof *f);
  f->used = 1;
  f->kind = HASHI_PSPIO_FD_MS_DIR;
  strcpy(f->path, np);
  return fdn;
}

int32_t hashi_psp_io_dread(HashiPspIo* io, int fd, uint8_t out[352]) {
  Fd* f = get_fd(io, fd);
  if (!f || (f->kind != HASHI_PSPIO_FD_DISC_DIR && f->kind != HASHI_PSPIO_FD_MS_DIR)) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  }
  char name[256] = {0};
  memset(out, 0, 352);
  if (f->kind == HASHI_PSPIO_FD_DISC_DIR) {
    HashiPspDiscEntry e;
    int32_t rc = hashi_psp_disc_list(&io->cfg.disc, &f->de, f->dir_idx, name, &e);
    if (rc <= 0) return rc;
    encode_stat(out, e.is_dir, e.size, 1, e.lbn);
  } else {
    HashiPspMsStat st;
    const HashiPspMsFs* fs = io->cfg.ms;
    int32_t rc = fs->list(fs->user, f->path, f->dir_idx, name, &st);
    if (rc <= 0) return rc;
    encode_stat(out, st.is_dir, st.size, 0, 0);
  }
  memcpy(out + 88, name, strlen(name) + 1);
  f->dir_idx++;
  return 1;
}

#define MS_SIMPLE(NAME, FIELD) \
  int32_t NAME(HashiPspIo* io, const char* path) { \
    const char* rest = NULL; \
    int dev = split_device(path, &rest); \
    if (dev != DEV_MS) return dev == DEV_DISC ? HASHI_PSPIO_ERRNO(HASHI_PSPIO_EROFS) : HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV); \
    if (!io->cfg.ms) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV); \
    char np[HASHI_PSPIO_PATH_MAX]; \
    int32_t rc = normalise(rest, np); \
    if (rc) return rc; \
    return io->cfg.ms->FIELD(io->cfg.ms->user, np); \
  }

MS_SIMPLE(hashi_psp_io_remove, remove)
MS_SIMPLE(hashi_psp_io_mkdir, mkdir)
MS_SIMPLE(hashi_psp_io_rmdir, rmdir)

int32_t hashi_psp_io_rename(HashiPspIo* io, const char* from, const char* to) {
  const char *ra = NULL, *rb = NULL;
  int da = split_device(from, &ra);
  if (da == DEV_DISC) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EROFS);
  if (da != DEV_MS) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  char a[HASHI_PSPIO_PATH_MAX], b[HASHI_PSPIO_PATH_MAX];
  int32_t rc = normalise(ra, a);
  if (rc) return rc;
  if (!io->cfg.ms) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENODEV);
  if (split_device(to, &rb) == DEV_MS) {
    rc = normalise(rb, b);
  } else {
    char par[HASHI_PSPIO_PATH_MAX];
    strcpy(par, a);
    char* s = strrchr(par, '/');
    if (s) *s = 0;
    else par[0] = 0;
    char joined[2 * HASHI_PSPIO_PATH_MAX];
    size_t lpar = strlen(par), lto = strlen(to);
    if (lpar + lto + 2 >= sizeof joined) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_ENAMETOOLONG);
    memcpy(joined, par, lpar);
    joined[lpar] = '/';
    memcpy(joined + lpar + 1, to, lto + 1);
    rc = normalise(joined, b);
  }
  if (rc) return rc;
  return io->cfg.ms->rename(io->cfg.ms->user, a, b);
}

int hashi_psp_io_ms_space(HashiPspIo* io, uint64_t* cap, uint64_t* fr) {
  const HashiPspMsFs* fs = io->cfg.ms;
  if (!fs) return 0;
  *cap = fs->capacity(fs->user);
  *fr = fs->free_bytes(fs->user);
  return 1;
}

int32_t hashi_psp_io_ioctl_lba(HashiPspIo* io, int fd, uint32_t* lba) {
  Fd* f = get_fd(io, fd);
  if (!f) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  if (f->kind != HASHI_PSPIO_FD_DISC_FILE) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EINVAL);
  *lba = f->de.lbn;
  return 0;
}

/* ---- async slots ---- */
int32_t hashi_psp_io_async_set(HashiPspIo* io, int fd, uint32_t cmd, int64_t result, uint64_t done_ns) {
  Fd* f = get_fd(io, fd);
  if (!f) return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  if (f->async_state) return HASHI_PSPIO_ERR_ASYNC_BUSY;
  f->async_state = HASHI_PSPIO_ASYNC_PENDING;
  f->async_cmd = cmd;
  f->async_result = result;
  f->async_done_ns = done_ns;
  return 0;
}

int32_t hashi_psp_io_async_busy(const HashiPspIo* io, int fd) {
  if (fd < 0 || fd >= HASHI_PSPIO_MAX_FDS || !io->fd[fd].used || io->fd[fd].closed) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  }
  return io->fd[fd].async_state != 0;
}

int32_t hashi_psp_io_async_peek(const HashiPspIo* io, int fd, int64_t* result, uint64_t* done_ns) {
  if (fd < 0 || fd >= HASHI_PSPIO_MAX_FDS || !io->fd[fd].used) {
    return HASHI_PSPIO_ERRNO(HASHI_PSPIO_EBADF);
  }
  const Fd* f = &io->fd[fd];
  if (!f->async_state) return HASHI_PSPIO_ERR_NOASYNC;
  *result = f->async_result;
  *done_ns = f->async_done_ns;
  return 0;
}

int32_t hashi_psp_io_async_collect(HashiPspIo* io, int fd, int64_t* result, uint64_t* done_ns) {
  int32_t rc = hashi_psp_io_async_peek(io, fd, result, done_ns);
  if (rc) return rc;
  Fd* f = &io->fd[fd];
  f->async_state = 0;
  f->async_cmd = 0;
  f->async_result = 0;
  f->async_done_ns = 0;
  if (f->closed) memset(f, 0, sizeof *f);
  return 0;
}

/* ================= state codec ================= */
uint32_t hashi_psp_io_state_version(const HashiPspIo* io) {
  return io->cfg.umd_replace_policy ? HASHI_PSP_IO_REPLACE_STATE_VERSION : HASHI_PSP_IO_STATE_VERSION;
}

size_t hashi_psp_io_state_bound(void) {
  return 24 + (size_t)HASHI_PSPIO_MAX_FDS * (4 * 6 + HASHI_PSPIO_PATH_MAX + 8 + 4 + 4 * 3 + 8 + 8);
}

typedef struct { uint8_t* p; size_t cap, n; int fail; } Wr;
static void wr_bytes(Wr* o, const void* d, size_t k) {
  if (o->n + k > o->cap) { o->fail = 1; return; }
  memcpy(o->p + o->n, d, k);
  o->n += k;
}
static void wr32(Wr* o, uint32_t v) { uint8_t b[4]; put32(b, v); wr_bytes(o, b, 4); }
static void wr64(Wr* o, uint64_t v) { uint8_t b[8]; put64(b, v); wr_bytes(o, b, 8); }

size_t hashi_psp_io_state_save(const HashiPspIo* io, uint8_t* out, size_t cap) {
  Wr o = { out, cap, 0, 0 };
  uint32_t cnt = 0;
  for (int i = 0; i < HASHI_PSPIO_MAX_FDS; i++) cnt += io->fd[i].used;
  wr32(&o, io->umd_stat);
  wr32(&o, io->umd_cbid);
  wr64(&o, io->sectors_read);
  wr32(&o, cnt);
  if (io->cfg.umd_replace_policy) wr32(&o, io->umd_replace_prohibited);
  for (int i = 0; i < HASHI_PSPIO_MAX_FDS; i++) {
    const Fd* f = &io->fd[i];
    if (!f->used) continue;
    uint32_t pl = (uint32_t)strlen(f->path);
    wr32(&o, (uint32_t)i);
    wr32(&o, f->kind);
    wr32(&o, f->flags);
    wr32(&o, f->closed);
    wr32(&o, pl);
    wr_bytes(&o, f->path, pl);
    wr64(&o, (uint64_t)f->pos);
    wr32(&o, f->dir_idx);
    wr32(&o, f->async_state);
    wr32(&o, f->async_cmd);
    wr64(&o, (uint64_t)f->async_result);
    wr64(&o, f->async_done_ns);
  }
  return o.fail ? 0 : o.n;
}

typedef struct { const uint8_t* p; size_t n, i; int fail; } Rd;
static uint32_t r32(Rd* r) {
  if (r->i + 4 > r->n) { r->fail = 1; return 0; }
  uint32_t v = 0;
  for (int k = 0; k < 4; k++) v |= (uint32_t)r->p[r->i + (size_t)k] << (8 * k);
  r->i += 4;
  return v;
}
static uint64_t r64(Rd* r) {
  uint64_t lo = r32(r), hi = r32(r);
  return lo | (hi << 32);
}

typedef struct {
  uint32_t umd_stat, umd_cbid, umd_replace_prohibited;
  uint64_t sectors;
  Fd fd[HASHI_PSPIO_MAX_FDS];
} Parsed;

static int parse_state(const HashiPspIo* io, const uint8_t* data, size_t bytes, Parsed* out) {
  Rd r = { data, bytes, 0, 0 };
  memset(out, 0, sizeof *out);
  out->umd_stat = r32(&r);
  out->umd_cbid = r32(&r);
  out->sectors = r64(&r);
  uint32_t cnt = r32(&r);
  if (io->cfg.umd_replace_policy) out->umd_replace_prohibited = r32(&r);
  if (r.fail || out->umd_stat >= 0x40 || cnt > HASHI_PSPIO_MAX_FDS || out->umd_replace_prohibited > 1) return 0;
  int32_t last = -1;
  for (uint32_t k = 0; k < cnt; k++) {
    uint32_t idx = r32(&r), kind = r32(&r), flags = r32(&r), closed = r32(&r), pl = r32(&r);
    if (r.fail || idx >= HASHI_PSPIO_MAX_FDS || (int32_t)idx <= last || pl >= HASHI_PSPIO_PATH_MAX || r.i + pl > r.n) {
      return 0;
    }
    last = (int32_t)idx;
    Fd* f = &out->fd[idx];
    f->used = 1;
    f->kind = (uint8_t)kind;
    f->flags = flags;
    f->closed = (uint8_t)closed;
    if (kind < HASHI_PSPIO_FD_STD || kind > HASHI_PSPIO_FD_UMD_BLOCK || closed > 1) return 0;
    memcpy(f->path, r.p + r.i, pl);
    f->path[pl] = 0;
    r.i += pl;
    if (strlen(f->path) != pl) return 0;
    f->pos = (int64_t)r64(&r);
    f->dir_idx = r32(&r);
    f->async_state = r32(&r);
    f->async_cmd = r32(&r);
    f->async_result = (int64_t)r64(&r);
    f->async_done_ns = r64(&r);
    if (r.fail || f->pos < 0 || f->async_state > 1 || f->async_cmd > HASHI_PSPIO_ACMD_LSEEK) return 0;
    if (f->closed && !(f->async_state && f->async_cmd == HASHI_PSPIO_ACMD_CLOSE)) return 0;
    if (f->async_state == 0 && (f->async_cmd || f->async_result || f->async_done_ns)) return 0;
    if (f->kind == HASHI_PSPIO_FD_DISC_FILE || f->kind == HASHI_PSPIO_FD_DISC_DIR) {
      HashiPspDiscEntry de;
      if (hashi_psp_disc_resolve(&io->cfg.disc, f->path, &de) != 0) return 0;
      if ((f->kind == HASHI_PSPIO_FD_DISC_DIR) != (de.is_dir != 0)) return 0;
      f->de = de;
    }
    if ((f->kind == HASHI_PSPIO_FD_MS_FILE || f->kind == HASHI_PSPIO_FD_MS_DIR) && !io->cfg.ms) return 0;
    if (f->kind == HASHI_PSPIO_FD_UMD_BLOCK && (!io->cfg.disc.read || strcmp(f->path, "umd1:") != 0)) return 0;
    if (f->kind == HASHI_PSPIO_FD_STD && idx > 2) return 0;
  }
  if (r.fail || r.i != r.n) return 0;
  for (int i = 0; i < 3; i++) {
    if (!out->fd[i].used || out->fd[i].kind != HASHI_PSPIO_FD_STD) return 0;
  }
  return 1;
}

int hashi_psp_io_state_validate(const HashiPspIo* io, const uint8_t* data, size_t bytes) {
  Parsed* p = (Parsed*)malloc(sizeof *p);
  if (!p) return 0;
  int ok = parse_state(io, data, bytes, p);
  free(p);
  return ok;
}

int hashi_psp_io_state_commit(HashiPspIo* io, const uint8_t* data, size_t bytes) {
  Parsed* p = (Parsed*)malloc(sizeof *p);
  if (!p) return 0;
  if (!parse_state(io, data, bytes, p)) {
    free(p);
    return 0;
  }
  io->umd_stat = p->umd_stat;
  io->umd_cbid = p->umd_cbid;
  io->sectors_read = p->sectors;
  io->umd_replace_prohibited = p->umd_replace_prohibited;
  memcpy(io->fd, p->fd, sizeof io->fd);
  free(p);
  return 1;
}

/* ---- SHA-256 (FIPS 180-4) ---- */
static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void hashi_psp_sha256(const void* data, size_t n, uint8_t out[32]) {
  static const uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
  };
  uint32_t h[8] = {
    0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
    0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
  };
  const uint8_t* d = (const uint8_t*)data;
  size_t total = ((n + 1 + 8 + 63) / 64) * 64;
  for (size_t off = 0; off < total; off += 64) {
    uint8_t blk[64];
    for (size_t i = 0; i < 64; i++) {
      size_t pos = off + i;
      if (pos < n) blk[i] = d[pos];
      else if (pos == n) blk[i] = 0x80;
      else if (pos >= total - 8) blk[i] = (uint8_t)(((uint64_t)n * 8) >> (8 * (total - 1 - pos)));
      else blk[i] = 0;
    }
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
      w[i] = ((uint32_t)blk[4 * i] << 24) | ((uint32_t)blk[4 * i + 1] << 16) |
             ((uint32_t)blk[4 * i + 2] << 8) | blk[4 * i + 3];
    }
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], dd = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      hh = g; g = f; f = e; e = dd + t1; dd = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += dd;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  for (int i = 0; i < 8; i++) {
    out[4 * i + 0] = (uint8_t)(h[i] >> 24);
    out[4 * i + 1] = (uint8_t)(h[i] >> 16);
    out[4 * i + 2] = (uint8_t)(h[i] >> 8);
    out[4 * i + 3] = (uint8_t)h[i];
  }
}
