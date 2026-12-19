// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// PSP CSO (DEFLATE) / ZSO (LZ4) random-access reader.
// Implements the CISO v1/v2 and ZISO container formats along with standalone
// RFC 1951 raw DEFLATE and LZ4 block decoders with zero external dependencies.
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <hashi/psp_cso.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================ raw DEFLATE (RFC 1951) */
typedef struct {
  const uint8_t* ip;
  const uint8_t* ie;
  uint64_t bb;
  int bc;
  uint8_t* out;
  size_t cap;
  size_t op;
  int err;
} HashiInf;

static void hi_fill(HashiInf* s) {
  while (s->bc <= 56 && s->ip < s->ie) {
    s->bb |= (uint64_t)*s->ip++ << s->bc;
    s->bc += 8;
  }
}

static uint32_t hi_bits(HashiInf* s, int n) {
  if (s->bc < n) {
    hi_fill(s);
    if (s->bc < n) {
      s->err = 1;
      return 0;
    }
  }
  uint32_t v = (uint32_t)(s->bb & ((1ull << n) - 1));
  s->bb >>= n;
  s->bc -= n;
  return v;
}

#define HI_FB 10
typedef struct {
  uint16_t count[16];
  uint16_t sym[320];
  uint16_t fast[1 << HI_FB];
} HashiHuff;

static int hi_huff_build(HashiHuff* h, const uint8_t* len, int n) {
  memset(h, 0, sizeof *h);
  for (int i = 0; i < n; i++) h->count[len[i]]++;
  h->count[0] = 0;
  int left = 1;
  for (int l = 1; l < 16; l++) {
    left <<= 1;
    left -= h->count[l];
    if (left < 0) return -1;
  }
  uint16_t offs[17];
  offs[1] = 0;
  for (int l = 1; l < 16; l++) offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
  for (int i = 0; i < n; i++) {
    if (len[i]) h->sym[offs[len[i]]++] = (uint16_t)i;
  }
  uint32_t code = 0;
  int idx = 0;
  for (int l = 1; l <= HI_FB; l++) {
    for (int k = 0; k < h->count[l]; k++, idx++, code++) {
      uint32_t rev = 0;
      for (int b = 0; b < l; b++) {
        if (code & (1u << b)) rev |= 1u << (l - 1 - b);
      }
      for (uint32_t j = rev; j < (1u << HI_FB); j += 1u << l) {
        h->fast[j] = (uint16_t)((l << 9) | h->sym[idx]);
      }
    }
    code <<= 1;
  }
  return 0;
}

static int hi_huff_dec(HashiInf* s, const HashiHuff* h) {
  if (s->bc < 15) hi_fill(s);
  uint16_t e = h->fast[s->bb & ((1u << HI_FB) - 1)];
  if (e) {
    int l = e >> 9;
    if (l > s->bc) {
      s->err = 1;
      return -1;
    }
    s->bb >>= l;
    s->bc -= l;
    return e & 511;
  }
  int code = 0, first = 0, index = 0;
  for (int l = 1; l <= 15; l++) {
    if (l > s->bc) {
      s->err = 1;
      return -1;
    }
    code |= (int)((s->bb >> (l - 1)) & 1);
    int c = h->count[l];
    if (code - c < first) {
      s->bb >>= l;
      s->bc -= l;
      return h->sym[index + (code - first)];
    }
    index += c;
    first += c;
    first <<= 1;
    code <<= 1;
  }
  s->err = 1;
  return -1;
}

static const uint16_t k_lbase[29] = {
  3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
};
static const uint8_t k_lext[29] = {
  0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
};
static const uint16_t k_dbase[30] = {
  1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
};
static const uint8_t k_dext[30] = {
  0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
};

static int hi_inf_codes(HashiInf* s, const HashiHuff* lit, const HashiHuff* dist) {
  for (;;) {
    int sym = hi_huff_dec(s, lit);
    if (sym < 0 || s->err) return 0;
    if (sym < 256) {
      if (s->op >= s->cap) return 0;
      s->out[s->op++] = (uint8_t)sym;
    } else if (sym == 256) {
      return 1;
    } else {
      sym -= 257;
      if (sym >= 29) return 0;
      size_t len = k_lbase[sym] + hi_bits(s, k_lext[sym]);
      if (s->err) return 0;
      int ds = hi_huff_dec(s, dist);
      if (ds < 0 || ds >= 30 || s->err) return 0;
      size_t d = k_dbase[ds] + hi_bits(s, k_dext[ds]);
      if (s->err) return 0;
      if (d > s->op || len > s->cap - s->op) return 0;
      for (size_t i = 0; i < len; i++, s->op++) s->out[s->op] = s->out[s->op - d];
    }
  }
}

long hashi_psp_cso_inflate_raw(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  HashiInf s;
  memset(&s, 0, sizeof s);
  s.ip = in;
  s.ie = in + n;
  s.out = out;
  s.cap = cap;
  int last;
  do {
    last = (int)hi_bits(&s, 1);
    int type = (int)hi_bits(&s, 2);
    if (s.err) return -1;
    if (type == 0) {
      s.bb >>= s.bc & 7;
      s.bc -= s.bc & 7;
      uint32_t len = hi_bits(&s, 16);
      uint32_t nlen = hi_bits(&s, 16);
      if (s.err || (len ^ 0xFFFFu) != nlen) return -1;
      if (len > cap - s.op) return -1;
      while (len && s.bc >= 8) {
        s.out[s.op++] = (uint8_t)hi_bits(&s, 8);
        len--;
      }
      if (len > (size_t)(s.ie - s.ip)) return -1;
      memcpy(s.out + s.op, s.ip, len);
      s.ip += len;
      s.op += len;
    } else if (type == 1 || type == 2) {
      HashiHuff lit, dist;
      uint8_t lens[320];
      if (type == 1) {
        int i = 0;
        for (; i < 144; i++) lens[i] = 8;
        for (; i < 256; i++) lens[i] = 9;
        for (; i < 280; i++) lens[i] = 7;
        for (; i < 288; i++) lens[i] = 8;
        hi_huff_build(&lit, lens, 288);
        for (i = 0; i < 30; i++) lens[i] = 5;
        hi_huff_build(&dist, lens, 30);
      } else {
        int nl = (int)hi_bits(&s, 5) + 257;
        int nd = (int)hi_bits(&s, 5) + 1;
        int nc = (int)hi_bits(&s, 4) + 4;
        if (s.err || nl > 286 || nd > 30) return -1;
        static const uint8_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        uint8_t cl[19];
        memset(cl, 0, sizeof cl);
        for (int i = 0; i < nc; i++) cl[order[i]] = (uint8_t)hi_bits(&s, 3);
        if (s.err) return -1;
        HashiHuff ch;
        if (hi_huff_build(&ch, cl, 19) < 0) return -1;
        int idx = 0;
        while (idx < nl + nd) {
          int sym = hi_huff_dec(&s, &ch);
          if (sym < 0 || s.err) return -1;
          if (sym < 16) {
            lens[idx++] = (uint8_t)sym;
          } else {
            int rep, val = 0;
            if (sym == 16) {
              if (!idx) return -1;
              val = lens[idx - 1];
              rep = 3 + (int)hi_bits(&s, 2);
            } else if (sym == 17) {
              rep = 3 + (int)hi_bits(&s, 3);
            } else {
              rep = 11 + (int)hi_bits(&s, 7);
            }
            if (s.err || idx + rep > nl + nd) return -1;
            while (rep--) lens[idx++] = (uint8_t)val;
          }
        }
        if (lens[256] == 0) return -1;
        if (hi_huff_build(&lit, lens, nl) < 0 || hi_huff_build(&dist, lens + nl, nd) < 0) return -1;
      }
      if (!hi_inf_codes(&s, &lit, &dist)) return -1;
    } else {
      return -1;
    }
  } while (!last);
  return (long)s.op;
}

/* ============================================================ LZ4 block */
long hashi_psp_cso_lz4_block(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  size_t ip = 0, op = 0;
  while (ip < n) {
    unsigned token = in[ip++];
    size_t lit = token >> 4;
    if (lit == 15) {
      unsigned b;
      do {
        if (ip >= n) return -1;
        b = in[ip++];
        lit += b;
        if (lit > n + cap) return -1;
      } while (b == 255);
    }
    if (lit > n - ip || lit > cap - op) return -1;
    memcpy(out + op, in + ip, lit);
    ip += lit;
    op += lit;
    if (op == cap) break;
    {
      size_t z = ip;
      while (z < n && !in[z]) z++;
      if (z == n) break;
    }
    if (n - ip < 2) return -1;
    size_t off = (size_t)in[ip] | ((size_t)in[ip + 1] << 8);
    ip += 2;
    if (!off || off > op) return -1;
    size_t ml = token & 15;
    if (ml == 15) {
      unsigned b;
      do {
        if (ip >= n) return -1;
        b = in[ip++];
        ml += b;
        if (ml > cap + 255) return -1;
      } while (b == 255);
    }
    ml += 4;
    if (ml > cap - op) return -1;
    for (size_t i = 0; i < ml; i++, op++) out[op] = out[op - off];
  }
  return (long)op;
}

/* ============================================================ container */
#define HC_RAWBIT 0x80000000u

struct HashiPspCso {
  HashiPspCsoReadFn rd;
  void* ctx;
  HashiPspCsoCloseFn closefn;
  const uint8_t* mem;
  size_t memn;
  uint64_t fsize, avail, total;
  uint32_t bs, nblk;
  int fmt, shift, version;
  uint32_t* idx;
  uint8_t* scratch;
  size_t scap;
  struct {
    uint8_t* d;
    int64_t blk;
    uint64_t used;
  } slot[HASHI_PSP_CSO_CACHE_SLOTS];
  uint64_t tick;
  int overrun;
};

static uint32_t hc_le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t hc_le64(const uint8_t* p) {
  return hc_le32(p) | ((uint64_t)hc_le32(p + 4) << 32);
}

int hashi_psp_cso_kind(const uint8_t* h, size_t n) {
  if (!h || n < 8) return HASHI_PSP_CSO_NONE;
  if (!memcmp(h, "CISO", 4) && hc_le32(h + 4) == HASHI_PSP_CSO_HEADER_SIZE) return HASHI_PSP_CSO_CSO;
  if (!memcmp(h, "ZISO", 4)) return HASHI_PSP_CSO_ZSO;
  return HASHI_PSP_CSO_NONE;
}

const char* hashi_psp_cso_strerror(int e) {
  switch (e) {
    case HASHI_PSP_CSO_OK:       return "ok";
    case HASHI_PSP_CSO_E_ARG:    return "bad argument";
    case HASHI_PSP_CSO_E_IO:     return "cannot read the file";
    case HASHI_PSP_CSO_E_MAGIC:  return "not a CSO / ZSO file";
    case HASHI_PSP_CSO_E_HEADER: return "unsupported or damaged CSO / ZSO header";
    case HASHI_PSP_CSO_E_INDEX:  return "damaged CSO / ZSO block index";
    case HASHI_PSP_CSO_E_TRUNC:  return "the CSO / ZSO file is truncated";
    case HASHI_PSP_CSO_E_PREFIX: return "the index exceeds the available prefix";
    case HASHI_PSP_CSO_E_MEM:    return "out of memory";
    case HASHI_PSP_CSO_E_DATA:   return "damaged CSO / ZSO block";
  }
  return "error";
}

static int hc_src_read(HashiPspCso* c, uint64_t off, void* buf, size_t len) {
  if (!len) return 1;
  if (off > c->fsize || len > c->fsize - off) return 0;
  if (off > c->avail || len > c->avail - off) {
    c->overrun = 1;
    return 0;
  }
  return c->rd(c->ctx, off, buf, len);
}

static int hc_mem_rd(void* ctx, uint64_t off, void* buf, size_t len) {
  const HashiPspCso* c = (const HashiPspCso*)ctx;
  if (off > c->memn || len > c->memn - (size_t)off) return 0;
  memcpy(buf, c->mem + (size_t)off, len);
  return 1;
}

void hashi_psp_cso_close(HashiPspCso* c) {
  if (!c) return;
  if (c->closefn) c->closefn(c->ctx);
  for (int i = 0; i < HASHI_PSP_CSO_CACHE_SLOTS; i++) free(c->slot[i].d);
  free(c->idx);
  free(c->scratch);
  free(c);
}

uint64_t hashi_psp_cso_size(const HashiPspCso* c) { return c ? c->total : 0; }
uint32_t hashi_psp_cso_block_size(const HashiPspCso* c) { return c ? c->bs : 0; }
int hashi_psp_cso_format(const HashiPspCso* c) { return c ? c->fmt : 0; }
int hashi_psp_cso_overrun(const HashiPspCso* c) { return c ? c->overrun : 0; }

static uint64_t hc_blk_off(const HashiPspCso* c, uint32_t i) {
  return (uint64_t)(c->idx[i] & ~HC_RAWBIT) << c->shift;
}

static uint64_t hc_blk_expect(const HashiPspCso* c, uint32_t i) {
  uint64_t r = c->total - (uint64_t)i * c->bs;
  return r < c->bs ? r : c->bs;
}

static HashiPspCso* hc_open_impl(HashiPspCso* c, uint64_t file_size, uint64_t avail, int* err) {
  int e = HASHI_PSP_CSO_E_HEADER;
  uint8_t h[HASHI_PSP_CSO_HEADER_SIZE];
  c->fsize = file_size;
  c->avail = avail < file_size ? avail : file_size;
  for (int i = 0; i < HASHI_PSP_CSO_CACHE_SLOTS; i++) c->slot[i].blk = -1;
  if (file_size < HASHI_PSP_CSO_HEADER_SIZE) { e = HASHI_PSP_CSO_E_TRUNC; goto fail; }
  if (c->avail < HASHI_PSP_CSO_HEADER_SIZE) { e = HASHI_PSP_CSO_E_PREFIX; goto fail; }
  if (!hc_src_read(c, 0, h, sizeof h)) { e = HASHI_PSP_CSO_E_IO; goto fail; }
  if (!memcmp(h, "CISO", 4)) c->fmt = HASHI_PSP_CSO_CSO;
  else if (!memcmp(h, "ZISO", 4)) c->fmt = HASHI_PSP_CSO_ZSO;
  else { e = HASHI_PSP_CSO_E_MAGIC; goto fail; }
  if (hc_le32(h + 4) != HASHI_PSP_CSO_HEADER_SIZE) { e = HASHI_PSP_CSO_E_HEADER; goto fail; }
  c->total = hc_le64(h + 8);
  c->bs = hc_le32(h + 16);
  c->version = h[20];
  c->shift = h[21];
  if (c->bs < 2048 || c->bs > HASHI_PSP_CSO_MAX_BLOCK_SIZE || (c->bs & (c->bs - 1)) ||
      c->version > 2 || c->shift > 8 || !c->total) {
    goto fail;
  }
  if (c->total > (uint64_t)HASHI_PSP_CSO_MAX_BLOCKS * c->bs) goto fail;
  c->nblk = (uint32_t)((c->total + c->bs - 1) / c->bs);
  uint64_t ibytes = 4ull * ((uint64_t)c->nblk + 1);
  uint64_t dstart = HASHI_PSP_CSO_HEADER_SIZE + ibytes;
  if (dstart > file_size) { e = HASHI_PSP_CSO_E_TRUNC; goto fail; }
  if (dstart > c->avail) { e = HASHI_PSP_CSO_E_PREFIX; goto fail; }
  c->idx = (uint32_t*)malloc((size_t)ibytes);
  if (!c->idx) { e = HASHI_PSP_CSO_E_MEM; goto fail; }
  {
    uint8_t buf[4096];
    for (uint64_t done = 0; done < ibytes;) {
      size_t n = ibytes - done < sizeof buf ? (size_t)(ibytes - done) : sizeof buf;
      if (!hc_src_read(c, HASHI_PSP_CSO_HEADER_SIZE + done, buf, n)) { e = HASHI_PSP_CSO_E_IO; goto fail; }
      for (size_t k = 0; k < n; k += 4) c->idx[(done + k) / 4] = hc_le32(buf + k);
      done += n;
    }
  }
  c->scap = 2 * (size_t)c->bs + ((size_t)2 << c->shift) + 64;
  uint64_t prev = 0;
  for (uint32_t i = 0; i <= c->nblk; i++) {
    uint64_t off = hc_blk_off(c, i);
    if (i == 0 ? off < dstart : off < prev) { e = HASHI_PSP_CSO_E_INDEX; goto fail; }
    if (off > file_size) { e = HASHI_PSP_CSO_E_INDEX; goto fail; }
    if (i) {
      uint64_t len = off - prev;
      uint32_t b = i - 1;
      if (len > c->scap) { e = HASHI_PSP_CSO_E_INDEX; goto fail; }
      if ((c->idx[b] & HC_RAWBIT) && len && len < hc_blk_expect(c, b)) { e = HASHI_PSP_CSO_E_INDEX; goto fail; }
    }
    prev = off;
  }
  c->scratch = (uint8_t*)malloc(c->scap);
  if (!c->scratch) { e = HASHI_PSP_CSO_E_MEM; goto fail; }
  if (err) *err = HASHI_PSP_CSO_OK;
  return c;
fail:
  if (err) *err = e;
  hashi_psp_cso_close(c);
  return NULL;
}

HashiPspCso* hashi_psp_cso_open_cb(HashiPspCsoReadFn rd, void* ctx, HashiPspCsoCloseFn closefn,
                                   uint64_t file_size, uint64_t avail, int* err) {
  if (err) *err = HASHI_PSP_CSO_E_ARG;
  if (!rd) {
    if (closefn) closefn(ctx);
    return NULL;
  }
  HashiPspCso* c = (HashiPspCso*)calloc(1, sizeof *c);
  if (!c) {
    if (closefn) closefn(ctx);
    if (err) *err = HASHI_PSP_CSO_E_MEM;
    return NULL;
  }
  c->rd = rd;
  c->ctx = ctx;
  c->closefn = closefn;
  return hc_open_impl(c, file_size, avail, err);
}

HashiPspCso* hashi_psp_cso_open_mem(const uint8_t* p, size_t n, uint64_t full_size, int* err) {
  if (err) *err = HASHI_PSP_CSO_E_ARG;
  if (!p || (uint64_t)n > full_size) return NULL;
  HashiPspCso* c = (HashiPspCso*)calloc(1, sizeof *c);
  if (!c) {
    if (err) *err = HASHI_PSP_CSO_E_MEM;
    return NULL;
  }
  c->mem = p;
  c->memn = n;
  c->rd = hc_mem_rd;
  c->ctx = c;
  return hc_open_impl(c, full_size, n, err);
}

typedef struct { FILE* f; } HcFileSrc;

#ifdef _WIN32
#define HC_SEEK64(f, o) _fseeki64((f), (__int64)(o), SEEK_SET)
#define HC_TELL64(f) ((long long)_ftelli64(f))
#else
#define HC_SEEK64(f, o) fseeko((f), (off_t)(o), SEEK_SET)
#define HC_TELL64(f) ((long long)ftello(f))
#endif

static int hc_file_rd(void* ctx, uint64_t off, void* buf, size_t len) {
  FILE* f = ((HcFileSrc*)ctx)->f;
  if (HC_SEEK64(f, off) != 0) return 0;
  return fread(buf, 1, len, f) == len;
}

static void hc_file_close(void* ctx) {
  HcFileSrc* s = (HcFileSrc*)ctx;
  if (s->f) fclose(s->f);
  free(s);
}

HashiPspCso* hashi_psp_cso_open_file(const char* path, int* err) {
  if (err) *err = HASHI_PSP_CSO_E_IO;
  FILE* f = path ? fopen(path, "rb") : NULL;
  if (!f) return NULL;
  if (HC_SEEK64(f, 0) != 0 || fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return NULL;
  }
  long long sz = HC_TELL64(f);
  if (sz < 0) {
    fclose(f);
    return NULL;
  }
  HcFileSrc* s = (HcFileSrc*)malloc(sizeof *s);
  if (!s) {
    fclose(f);
    if (err) *err = HASHI_PSP_CSO_E_MEM;
    return NULL;
  }
  s->f = f;
  return hashi_psp_cso_open_cb(hc_file_rd, s, hc_file_close, (uint64_t)sz, (uint64_t)sz, err);
}

static int hc_load_block(HashiPspCso* c, uint32_t bi, uint8_t* out) {
  uint64_t off = hc_blk_off(c, bi);
  uint64_t len = hc_blk_off(c, bi + 1) - off;
  uint64_t expect = hc_blk_expect(c, bi);
  uint32_t e = c->idx[bi];
  if (len == 0) {
    memset(out, 0, c->bs);
    return 1;
  }
  if (!hc_src_read(c, off, c->scratch, (size_t)len)) return 0;
  int raw = (e & HC_RAWBIT) != 0 || (c->version == 2 && len >= c->bs);
  if (raw) {
    size_t n = len < c->bs ? (size_t)len : c->bs;
    memcpy(out, c->scratch, n);
    if (n < c->bs) memset(out + n, 0, c->bs - n);
    return n >= expect;
  }
  long n;
  if (c->fmt == HASHI_PSP_CSO_CSO) {
    n = hashi_psp_cso_inflate_raw(c->scratch, (size_t)len, out, c->bs);
    if (n < 0 && len > 2 && (c->scratch[0] & 0x0F) == 8 &&
        (((c->scratch[0] << 8) | c->scratch[1]) % 31) == 0) {
      n = hashi_psp_cso_inflate_raw(c->scratch + 2, (size_t)len - 2, out, c->bs);
    }
  } else {
    n = hashi_psp_cso_lz4_block(c->scratch, (size_t)len, out, c->bs);
  }
  if (n < 0 || (uint64_t)n < expect) return 0;
  if ((uint32_t)n < c->bs) memset(out + n, 0, c->bs - (size_t)n);
  return 1;
}

static const uint8_t* hc_get_block(HashiPspCso* c, uint32_t bi) {
  int lru = 0;
  for (int i = 0; i < HASHI_PSP_CSO_CACHE_SLOTS; i++) {
    if (c->slot[i].blk == (int64_t)bi) {
      c->slot[i].used = ++c->tick;
      return c->slot[i].d;
    }
    if (c->slot[i].used < c->slot[lru].used) lru = i;
  }
  if (!c->slot[lru].d) {
    c->slot[lru].d = (uint8_t*)malloc(c->bs);
    if (!c->slot[lru].d) return NULL;
  }
  c->slot[lru].blk = -1;
  c->slot[lru].used = 0;
  if (!hc_load_block(c, bi, c->slot[lru].d)) return NULL;
  c->slot[lru].blk = (int64_t)bi;
  c->slot[lru].used = ++c->tick;
  return c->slot[lru].d;
}

int hashi_psp_cso_read(HashiPspCso* c, uint64_t off, void* out, size_t len) {
  if (!c || (!out && len)) return 0;
  if (off > c->total || len > c->total - off) return 0;
  uint8_t* o = (uint8_t*)out;
  while (len) {
    uint32_t bi = (uint32_t)(off / c->bs);
    uint32_t bo = (uint32_t)(off % c->bs);
    size_t n = c->bs - bo;
    if (n > len) n = len;
    const uint8_t* b = hc_get_block(c, bi);
    if (!b) return 0;
    memcpy(o, b + bo, n);
    o += n;
    off += n;
    len -= n;
  }
  return 1;
}
