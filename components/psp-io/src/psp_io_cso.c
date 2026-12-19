// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Virtual UMD backed by a CSO / ZSO compressed container via hashi::psp_cso.
#include <hashi/psp_cso.h>
#include <hashi/psp_io.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
  HashiPspDisc d;
  HashiPspCso* c;
} CsoDisc;

static int cso_read(void* u, uint64_t off, void* out, size_t n) {
  CsoDisc* f = (CsoDisc*)u;
  if (off > f->d.bytes || n > f->d.bytes - off) return 0;
  return hashi_psp_cso_read(f->c, off, out, n);
}

static HashiPspDisc* wrap_cso(HashiPspCso* c, char* err, size_t cap) {
  CsoDisc* f = (CsoDisc*)calloc(1, sizeof *f);
  if (!f) {
    hashi_psp_cso_close(c);
    if (err && cap) snprintf(err, cap, "out of memory");
    return NULL;
  }
  f->c = c;
  f->d.user = f;
  f->d.bytes = hashi_psp_cso_size(c);
  f->d.read = cso_read;
  return &f->d;
}

HashiPspDisc* hashi_psp_disc_cso_open(const char* path, char* err, size_t cap) {
  int e = 0;
  HashiPspCso* c = hashi_psp_cso_open_file(path, &e);
  if (!c) {
    if (err && cap) snprintf(err, cap, "%s", e == HASHI_PSP_CSO_E_IO ? "cannot open disc image" : hashi_psp_cso_strerror(e));
    return NULL;
  }
  return wrap_cso(c, err, cap);
}

HashiPspDisc* hashi_psp_disc_cso_open_mem(const uint8_t* data, size_t bytes, char* err, size_t cap) {
  int e = 0;
  HashiPspCso* c = hashi_psp_cso_open_mem(data, bytes, bytes, &e);
  if (!c) {
    if (err && cap) snprintf(err, cap, "%s", hashi_psp_cso_strerror(e));
    return NULL;
  }
  return wrap_cso(c, err, cap);
}

void hashi_psp_disc_cso_close(HashiPspDisc* d) {
  if (!d) return;
  CsoDisc* f = (CsoDisc*)d->user;
  if (f) {
    hashi_psp_cso_close(f->c);
    free(f);
  }
}
