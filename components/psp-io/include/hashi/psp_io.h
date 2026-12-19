// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
/*
 * hashi/psp_io.h - clean-room deterministic PSP virtual UMD, Memory Stick, and I/O device.
 *
 * Provides:
 *   - Virtual UMD disc backend (ECMA-119 ISO9660 path resolution & directory listing,
 *     sce_lbn0x..._size0x... direct sector addressing, memory / plain-ISO / CSO-ZSO readers)
 *   - Virtual Memory Stick filesystem backends: in-memory case-insensitive FAT-like store
 *     (HashiPspMemFs) and sandboxed host-directory subtree (HashiPspHostFs), with strict
 *     path safety, clustered quota accounting, FNV-1a digest, and deterministic whole-store
 *     binary image save/validate/load
 *   - Virtual PSP I/O device (fd table, disc0:/ms0:/umd1: routing, SceIoStat/SceIoDirent
 *     encoding, deterministic virtual-time latency model, per-fd async completion slots,
 *     UMD drive status & replacement policy, two-phase validated state codec, FIPS 180-4 SHA-256)
 *
 * Time is purely virtual: nothing reads a host clock or sleeps.
 */
#ifndef HASHI_PSP_IO_H
#define HASHI_PSP_IO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Error codes (32-bit negative int32) ---- */
#define HASHI_PSPIO_ERRNO(n) ((int32_t)(0x80010000u | (uint32_t)(n)))
enum {
  HASHI_PSPIO_OK = 0,
  HASHI_PSPIO_EPERM = 1,
  HASHI_PSPIO_ENOENT = 2,
  HASHI_PSPIO_EIO = 5,
  HASHI_PSPIO_EBADF = 9,
  HASHI_PSPIO_EACCES = 13,
  HASHI_PSPIO_EEXIST = 17,
  HASHI_PSPIO_ENODEV = 19,
  HASHI_PSPIO_ENOTDIR = 20,
  HASHI_PSPIO_EISDIR = 21,
  HASHI_PSPIO_EINVAL = 22,
  HASHI_PSPIO_EMFILE = 24,
  HASHI_PSPIO_ENOSPC = 28,
  HASHI_PSPIO_ESPIPE = 29,
  HASHI_PSPIO_EROFS = 30,
  HASHI_PSPIO_ENOTEMPTY = 90,
  HASHI_PSPIO_ENAMETOOLONG = 91
};

#define HASHI_PSPIO_ERR_ASYNC_BUSY ((int32_t)0x80020329u)
#define HASHI_PSPIO_ERR_NOASYNC    ((int32_t)0x8002032au)

/* Open flags */
enum {
  HASHI_PSPIO_O_RDONLY = 1,
  HASHI_PSPIO_O_WRONLY = 2,
  HASHI_PSPIO_O_RDWR = 3,
  HASHI_PSPIO_O_NBLOCK = 0x10,
  HASHI_PSPIO_O_APPEND = 0x100,
  HASHI_PSPIO_O_CREAT = 0x200,
  HASHI_PSPIO_O_TRUNC = 0x400,
  HASHI_PSPIO_O_EXCL = 0x800,
  HASHI_PSPIO_O_NOWAIT = 0x8000
};

enum {
  HASHI_PSPIO_SEEK_SET = 0,
  HASHI_PSPIO_SEEK_CUR = 1,
  HASHI_PSPIO_SEEK_END = 2
};

/* UMD drive status bits */
enum {
  HASHI_PSPIO_UMD_NOT_PRESENT = 0x01,
  HASHI_PSPIO_UMD_PRESENT = 0x02,
  HASHI_PSPIO_UMD_CHANGED = 0x04,
  HASHI_PSPIO_UMD_INITING = 0x08,
  HASHI_PSPIO_UMD_INITED = 0x10,
  HASHI_PSPIO_UMD_READY = 0x20,
  HASHI_PSPIO_UMD_STAT_READY = 0x32
};

enum {
  HASHI_PSPIO_SECTOR = 2048,
  HASHI_PSPIO_MAX_FDS = 64,
  HASHI_PSPIO_PATH_MAX = 256,
  HASHI_PSPIO_FIRST_FD = 3
};

enum {
  HASHI_PSPIO_FD_STD = 1,
  HASHI_PSPIO_FD_DISC_FILE = 2,
  HASHI_PSPIO_FD_DISC_DIR = 3,
  HASHI_PSPIO_FD_MS_FILE = 4,
  HASHI_PSPIO_FD_MS_DIR = 5,
  HASHI_PSPIO_FD_UMD_BLOCK = 6
};

enum {
  HASHI_PSPIO_ASYNC_NONE = 0,
  HASHI_PSPIO_ASYNC_PENDING = 1
};

enum {
  HASHI_PSPIO_ACMD_OPEN = 1,
  HASHI_PSPIO_ACMD_CLOSE = 2,
  HASHI_PSPIO_ACMD_READ = 3,
  HASHI_PSPIO_ACMD_WRITE = 4,
  HASHI_PSPIO_ACMD_LSEEK = 5
};

/* ================= Virtual UMD disc ================= */
typedef struct HashiPspDisc {
  void* user;
  uint64_t bytes;
  int (*read)(void* user, uint64_t off, void* out, size_t n);
} HashiPspDisc;

typedef struct HashiPspDiscEntry {
  uint32_t lbn;
  uint64_t size;
  int is_dir;
} HashiPspDiscEntry;

#define HASHI_PSPIO_DISC_INCOMPLETE "the disc image is incomplete"

int32_t hashi_psp_disc_resolve(const HashiPspDisc* d, const char* path, HashiPspDiscEntry* out);
int32_t hashi_psp_disc_list(const HashiPspDisc* d, const HashiPspDiscEntry* dir, uint32_t idx,
                            char name[256], HashiPspDiscEntry* out);
int hashi_psp_disc_parse_lbn(const char* s, uint32_t* lbn, uint64_t* size);
uint32_t hashi_psp_disc_sectors(uint64_t off, uint64_t n);

void hashi_psp_disc_from_memory(HashiPspDisc* out, const uint8_t* data, size_t bytes);
void hashi_psp_disc_memory_release(HashiPspDisc* d);

HashiPspDisc* hashi_psp_disc_file_open(const char* path, char* err, size_t errcap);
void hashi_psp_disc_file_close(HashiPspDisc* d);

HashiPspDisc* hashi_psp_disc_cso_open(const char* path, char* err, size_t errcap);
HashiPspDisc* hashi_psp_disc_cso_open_mem(const uint8_t* data, size_t bytes, char* err, size_t errcap);
void hashi_psp_disc_cso_close(HashiPspDisc* d);

/* ================= Memory Stick backends ================= */
typedef struct HashiPspMsStat {
  int is_dir;
  uint64_t size;
} HashiPspMsStat;

typedef struct HashiPspMsFs {
  void* user;
  int32_t (*stat)(void* user, const char* path, HashiPspMsStat* out);
  int64_t (*read)(void* user, const char* path, uint64_t off, void* buf, size_t n);
  int64_t (*write)(void* user, const char* path, uint64_t off, const void* buf, size_t n);
  int32_t (*create)(void* user, const char* path, int truncate);
  int32_t (*remove)(void* user, const char* path);
  int32_t (*mkdir)(void* user, const char* path);
  int32_t (*rmdir)(void* user, const char* path);
  int32_t (*rename)(void* user, const char* from, const char* to);
  int32_t (*list)(void* user, const char* dir, uint32_t idx, char name[256], HashiPspMsStat* st);
  uint64_t (*capacity)(void* user);
  uint64_t (*free_bytes)(void* user);
} HashiPspMsFs;

typedef struct HashiPspMemFs HashiPspMemFs;
HashiPspMemFs* hashi_psp_memfs_create(uint64_t capacity_bytes);
void hashi_psp_memfs_destroy(HashiPspMemFs* f);
const HashiPspMsFs* hashi_psp_memfs_iface(HashiPspMemFs* f);
uint64_t hashi_psp_memfs_digest(const HashiPspMemFs* f);

typedef struct HashiPspHostFs HashiPspHostFs;
HashiPspHostFs* hashi_psp_hostfs_create(const char* host_root, uint64_t capacity_bytes);
void hashi_psp_hostfs_destroy(HashiPspHostFs* h);
const HashiPspMsFs* hashi_psp_hostfs_iface(HashiPspHostFs* h);

int hashi_psp_msfs_path_ok(const char* rel, int strict);
int hashi_psp_msfs_name_ok(const char* name, size_t max_len);
uint64_t hashi_psp_msfs_used_clustered(const HashiPspMsFs* ms, const char* dir, uint32_t cluster);
int32_t hashi_psp_msfs_mkdirs(const HashiPspMsFs* ms, const char* path);
int32_t hashi_psp_msfs_remove_tree(const HashiPspMsFs* ms, const char* path);

size_t hashi_psp_msfs_image_save(const HashiPspMsFs* ms, uint8_t* out, size_t cap);
int hashi_psp_msfs_image_validate(const HashiPspMsFs* ms, const uint8_t* in, size_t n);
int hashi_psp_msfs_image_load(const HashiPspMsFs* ms, const uint8_t* in, size_t n);

/* ================= Virtual I/O device ================= */
typedef struct HashiPspIoTiming {
  uint64_t disc_open_ns;
  uint64_t disc_request_ns;
  uint64_t disc_sector_ns;
  uint64_t ms_open_ns;
  uint64_t ms_request_ns;
  uint64_t ms_sector_ns;
  uint64_t close_ns;
  uint64_t getstat_ns;
  uint64_t ioctl_ns;
  uint64_t umd_block_sector_ns;
} HashiPspIoTiming;

extern const HashiPspIoTiming hashi_psp_io_default_timing;

typedef struct HashiPspIoHost {
  void* user;
  uint64_t (*now_ns)(void* user);
  void (*notify_callback)(void* user, uint32_t cbid, uint32_t arg2);
  void (*write_stdio)(void* user, int fd, const void* data, size_t n);
} HashiPspIoHost;

typedef struct HashiPspIoConfig {
  HashiPspDisc disc;
  const HashiPspMsFs* ms;
  HashiPspIoHost host;
  const HashiPspIoTiming* timing;
  int umd_notify_on_register;
  int umd_replace_policy;
} HashiPspIoConfig;

typedef struct HashiPspIo HashiPspIo;

HashiPspIo* hashi_psp_io_create(const HashiPspIoConfig* cfg);
void hashi_psp_io_destroy(HashiPspIo* io);

int32_t hashi_psp_io_open(HashiPspIo* io, const char* path, uint32_t flags, uint32_t mode, uint64_t* ns);
int32_t hashi_psp_io_close(HashiPspIo* io, int fd);
int32_t hashi_psp_io_close_deferred(HashiPspIo* io, int fd, uint64_t done_ns);
int64_t hashi_psp_io_read(HashiPspIo* io, int fd, void* dst, uint32_t n, uint64_t* ns);
uint64_t hashi_psp_io_read_span(const HashiPspIo* io, int fd, uint32_t n);
int64_t hashi_psp_io_write(HashiPspIo* io, int fd, const void* src, uint32_t n, uint64_t* ns);
int64_t hashi_psp_io_lseek(HashiPspIo* io, int fd, int64_t off, int whence);
int32_t hashi_psp_io_getstat(HashiPspIo* io, const char* path, uint8_t out[88]);
int32_t hashi_psp_io_dopen(HashiPspIo* io, const char* path);
int32_t hashi_psp_io_dread(HashiPspIo* io, int fd, uint8_t out[352]);
int32_t hashi_psp_io_remove(HashiPspIo* io, const char* path);
int32_t hashi_psp_io_mkdir(HashiPspIo* io, const char* path);
int32_t hashi_psp_io_rmdir(HashiPspIo* io, const char* path);
int32_t hashi_psp_io_rename(HashiPspIo* io, const char* from, const char* to);
int32_t hashi_psp_io_ioctl_lba(HashiPspIo* io, int fd, uint32_t* lba);

int32_t hashi_psp_io_async_set(HashiPspIo* io, int fd, uint32_t cmd, int64_t result, uint64_t done_ns);
int32_t hashi_psp_io_async_busy(const HashiPspIo* io, int fd);
int32_t hashi_psp_io_async_peek(const HashiPspIo* io, int fd, int64_t* result, uint64_t* done_ns);
int32_t hashi_psp_io_async_collect(HashiPspIo* io, int fd, int64_t* result, uint64_t* done_ns);

int hashi_psp_io_fd_kind(const HashiPspIo* io, int fd);
const char* hashi_psp_io_fd_path(const HashiPspIo* io, int fd);
int hashi_psp_io_fd_count(const HashiPspIo* io);
int64_t hashi_psp_io_fd_pos(const HashiPspIo* io, int fd);
uint64_t hashi_psp_io_sectors_read(const HashiPspIo* io);

uint32_t hashi_psp_io_umd_stat(const HashiPspIo* io);
void hashi_psp_io_umd_set_stat(HashiPspIo* io, uint32_t stat);
uint32_t hashi_psp_io_umd_cbid(const HashiPspIo* io);
void hashi_psp_io_set_umd_cb(HashiPspIo* io, uint32_t cbid);
int hashi_psp_io_umd_notify_on_register(const HashiPspIo* io);
int hashi_psp_io_umd_request_replace(HashiPspIo* io, uint32_t stat);
int hashi_psp_io_umd_replacement_allowed(const HashiPspIo* io);
int hashi_psp_io_umd_set_replace_allowed(HashiPspIo* io, int allowed);
int hashi_psp_io_ms_space(HashiPspIo* io, uint64_t* capacity, uint64_t* free_bytes);

uint64_t hashi_psp_io_now(const HashiPspIo* io);
const HashiPspIoTiming* hashi_psp_io_timing(const HashiPspIo* io);
const HashiPspDisc* hashi_psp_io_disc(const HashiPspIo* io);

/* Deterministic two-phase state serialization */
enum {
  HASHI_PSP_IO_STATE_VERSION = 1,
  HASHI_PSP_IO_REPLACE_STATE_VERSION = 2
};
uint32_t hashi_psp_io_state_version(const HashiPspIo* io);
size_t hashi_psp_io_state_bound(void);
size_t hashi_psp_io_state_save(const HashiPspIo* io, uint8_t* out, size_t cap);
int hashi_psp_io_state_validate(const HashiPspIo* io, const uint8_t* data, size_t bytes);
int hashi_psp_io_state_commit(HashiPspIo* io, const uint8_t* data, size_t bytes);

/* Standalone dependency-free SHA-256 (FIPS 180-4) */
void hashi_psp_sha256(const void* data, size_t n, uint8_t out[32]);

#ifdef __cplusplus
}
#endif

#endif
