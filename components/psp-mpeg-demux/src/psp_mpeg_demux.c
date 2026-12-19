// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Clean-room PSP PSMF & ISO 13818-1 MPEG-PS elementary-stream demuxer.
#include <hashi/psp_mpeg_demux.h>
#include <string.h>

static uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int hashi_psp_psmf_parse_header(const uint8_t* hdr, size_t len, HashiPspPsmfInfo* out) {
  if (!hdr || !out || len < 16) return HASHI_PSP_MPEG_ERR_ARG;
  if (memcmp(hdr, "PSMF", 4) != 0) return HASHI_PSP_MPEG_ERR_FORMAT;
  uint32_t off = be32(hdr + 8);
  uint32_t sz = be32(hdr + 12);
  if ((sz & 0x7FFu) != 0) return HASHI_PSP_MPEG_ERR_FORMAT;
  out->stream_offset = off;
  out->stream_size = sz;
  return HASHI_PSP_MPEG_OK;
}

uint32_t hashi_psp_mpeg_parse_pes_pts(const uint8_t p[5]) {
  uint64_t v = (((uint64_t)(p[0] >> 1) & 7u) << 30) |
               ((uint64_t)p[1] << 22) |
               ((uint64_t)(p[2] >> 1) << 15) |
               ((uint64_t)p[3] << 7) |
               ((uint64_t)(p[4] >> 1));
  return (uint32_t)v;
}

void hashi_psp_mpeg_demux_init(HashiPspMpegDemux* d, uint8_t* video_es, uint32_t video_es_size,
                               uint8_t* audio_es, uint32_t audio_es_size) {
  if (!d) return;
  memset(d, 0, sizeof *d);
  d->video_es = video_es;
  d->video_es_size = video_es_size;
  d->audio_es = audio_es;
  d->audio_es_size = audio_es_size;
  d->enable_video = 1;
  d->enable_audio = 1;
}

void hashi_psp_mpeg_demux_set_streams(HashiPspMpegDemux* d, int enable_video, int enable_audio) {
  if (!d) return;
  d->enable_video = enable_video ? 1 : 0;
  d->enable_audio = enable_audio ? 1 : 0;
}

static void ring_put(uint8_t* buf, uint32_t sz, uint32_t pos, const uint8_t* src, uint32_t n) {
  if (!buf || !sz || !n) return;
  if (n > sz) {
    src += n - sz;
    pos += n - sz;
    n = sz;
  }
  uint32_t at = pos % sz;
  uint32_t first = (sz - at < n) ? (sz - at) : n;
  memcpy(buf + at, src, first);
  if (first < n) memcpy(buf, src + first, n - first);
}

static void ring_get(const uint8_t* buf, uint32_t sz, uint32_t pos, uint8_t* dst, uint32_t n) {
  if (!buf || !sz || !dst || !n) return;
  uint32_t at = pos % sz;
  uint32_t first = (sz - at < n) ? (sz - at) : n;
  memcpy(dst, buf + at, first);
  if (first < n) memcpy(dst + first, buf, n - first);
}

static int vq_push(HashiPspMpegDemux* d, uint32_t pts, uint32_t dts, uint32_t pkt, uint32_t start, uint32_t size) {
  if (d->vq_tail - d->vq_head >= HASHI_PSP_MPEG_VQ_CAP) return HASHI_PSP_MPEG_ERR_OVERFLOW;
  HashiPspMpegAu* e = &d->vq[d->vq_tail % HASHI_PSP_MPEG_VQ_CAP];
  e->pts = pts;
  e->dts = dts;
  e->first_packet = pkt;
  e->es_offset = start;
  e->es_size = size;
  d->vq_tail++;
  return HASHI_PSP_MPEG_OK;
}

static int aq_push(HashiPspMpegDemux* d, uint32_t pts, uint32_t pkt, uint32_t start, uint32_t size) {
  if (d->aq_tail - d->aq_head >= HASHI_PSP_MPEG_AQ_CAP) return HASHI_PSP_MPEG_ERR_OVERFLOW;
  HashiPspMpegAu* e = &d->aq[d->aq_tail % HASHI_PSP_MPEG_AQ_CAP];
  e->pts = pts;
  e->dts = pts;
  e->first_packet = pkt;
  e->es_offset = start;
  e->es_size = size;
  d->aq_tail++;
  return HASHI_PSP_MPEG_OK;
}

int hashi_psp_mpeg_demux_feed_packet(HashiPspMpegDemux* d, const uint8_t pack[HASHI_PSP_MPEG_PACKET_SIZE],
                                     uint32_t packet_index) {
  if (!d || !pack) return HASHI_PSP_MPEG_ERR_ARG;
  uint32_t i = 0;
  while (i + 6 <= HASHI_PSP_MPEG_PACKET_SIZE) {
    if (pack[i] != 0 || pack[i + 1] != 0 || pack[i + 2] != 1) break;
    uint32_t sid = pack[i + 3];
    if (sid == 0xBA) {
      if (i + 14 > HASHI_PSP_MPEG_PACKET_SIZE) break;
      i += 14 + (pack[i + 13] & 7u);
      continue;
    }
    if (sid == 0xB9) break;
    uint32_t len = ((uint32_t)pack[i + 4] << 8) | pack[i + 5];
    uint32_t body = i + 6;
    uint32_t end = body + len;
    if (end > HASHI_PSP_MPEG_PACKET_SIZE) end = HASHI_PSP_MPEG_PACKET_SIZE;
    if ((sid == 0xE0 || sid == 0xBD) && body + 3 <= end) {
      uint32_t flags = pack[body + 1];
      uint32_t hl = pack[body + 2];
      uint32_t pay = body + 3 + hl;
      int has_pts = (flags & 0x80u) && (body + 3 + 5 <= end);
      uint32_t pts = has_pts ? hashi_psp_mpeg_parse_pes_pts(pack + body + 3) : 0;
      uint32_t dts = ((flags & 0xC0u) == 0xC0u && body + 3 + 10 <= end)
                         ? hashi_psp_mpeg_parse_pes_pts(pack + body + 8)
                         : pts;
      if (pay > end) pay = end;

      if (sid == 0xE0 && d->enable_video) {
        if (has_pts) {
          d->v_pes_pts_valid = 1;
          d->v_pes_pts = pts;
          d->v_pes_dts = dts;
        }
        uint32_t w = d->v_window;
        uint32_t pos = d->v_pos;
        if (pay < end) ring_put(d->video_es, d->video_es_size, pos, pack + pay, end - pay);
        for (uint32_t q = pay; q < end; q++, pos++) {
          w = (w << 8) | pack[q];
          if ((w & 0xFFFFFF1Fu) != 0x00000109u) continue;
          uint32_t start = pos - 3;
          uint32_t apts, adts;
          if (d->v_pes_pts_valid) {
            apts = d->v_pes_pts;
            adts = d->v_pes_dts;
            d->v_pes_pts_valid = 0;
          } else if (d->v_have_any) {
            apts = d->v_pend_pts + 3003u;
            adts = d->v_pend_dts + 3003u;
          } else {
            apts = adts = 0;
          }
          if (d->v_pend_valid) {
            int rc = vq_push(d, d->v_pend_pts, d->v_pend_dts, d->v_pend_pkt, d->v_pend_start, start - d->v_pend_start);
            if (rc != HASHI_PSP_MPEG_OK) return rc;
          }
          d->v_pend_valid = 1;
          d->v_have_any = 1;
          d->v_pend_pts = apts;
          d->v_pend_dts = adts;
          d->v_pend_pkt = packet_index;
          d->v_pend_start = start;
        }
        d->v_window = w;
        d->v_pos = pos;
        if (d->v_pend_valid) d->v_pend_size = pos - d->v_pend_start;
      } else if (sid == 0xBD && d->enable_audio) {
        if (pay + 4 > end) {
          i = end;
          continue;
        }
        pay += 4;
        if (has_pts && !d->a_have_pts) {
          d->a_pts0 = pts;
          d->a_have_pts = 1;
        }
        if (!d->a_frame_bytes && end - pay >= 4 && pack[pay] == 0x0F && pack[pay + 1] == 0xD0) {
          d->a_frame_bytes = ((((uint32_t)pack[pay + 2] & 3u) << 8) | pack[pay + 3]) * 8u + 16u;
          d->a_header_word = le32(pack + pay);
        }
        if (end > pay) ring_put(d->audio_es, d->audio_es_size, d->a_bytes_seen, pack + pay, end - pay);
        d->a_bytes_seen += end - pay;
        if (d->a_frame_bytes) {
          while ((d->a_emitted + 1u) * d->a_frame_bytes <= d->a_bytes_seen) {
            uint32_t apts = d->a_pts0 + (uint32_t)(((uint64_t)d->a_emitted * 2048u * 90000u) / 44100u);
            int rc = aq_push(d, apts, d->a_pkt_mark, d->a_emitted * d->a_frame_bytes, d->a_frame_bytes);
            if (rc != HASHI_PSP_MPEG_OK) return rc;
            d->a_emitted++;
          }
        }
        d->a_pkt_mark = packet_index;
      }
    }
    i = end;
  }
  d->packets_demuxed++;
  return HASHI_PSP_MPEG_OK;
}

int hashi_psp_mpeg_demux_flush_video(HashiPspMpegDemux* d) {
  if (!d) return HASHI_PSP_MPEG_ERR_ARG;
  if (!d->v_pend_valid) return HASHI_PSP_MPEG_OK;
  int rc = vq_push(d, d->v_pend_pts, d->v_pend_dts, d->v_pend_pkt, d->v_pend_start, d->v_pend_size);
  if (rc == HASHI_PSP_MPEG_OK) d->v_pend_valid = 0;
  return rc;
}

int hashi_psp_mpeg_demux_pop_video(HashiPspMpegDemux* d, HashiPspMpegAu* out,
                                   uint8_t* payload_out, uint32_t payload_cap) {
  if (!d || !out) return HASHI_PSP_MPEG_ERR_ARG;
  if (d->vq_head == d->vq_tail) return HASHI_PSP_MPEG_ERR_NODATA;
  *out = d->vq[d->vq_head % HASHI_PSP_MPEG_VQ_CAP];
  d->vq_head++;
  if (payload_out && d->video_es && d->video_es_size) {
    uint32_t n = out->es_size < payload_cap ? out->es_size : payload_cap;
    ring_get(d->video_es, d->video_es_size, out->es_offset, payload_out, n);
  }
  return HASHI_PSP_MPEG_OK;
}

int hashi_psp_mpeg_demux_pop_audio(HashiPspMpegDemux* d, HashiPspMpegAu* out,
                                   uint8_t* payload_out, uint32_t payload_cap) {
  if (!d || !out) return HASHI_PSP_MPEG_ERR_ARG;
  if (d->aq_head == d->aq_tail) return HASHI_PSP_MPEG_ERR_NODATA;
  *out = d->aq[d->aq_head % HASHI_PSP_MPEG_AQ_CAP];
  d->aq_head++;
  if (payload_out && d->audio_es && d->audio_es_size) {
    uint32_t n = out->es_size < payload_cap ? out->es_size : payload_cap;
    ring_get(d->audio_es, d->audio_es_size, out->es_offset, payload_out, n);
  }
  return HASHI_PSP_MPEG_OK;
}

uint32_t hashi_psp_mpeg_demux_oldest_packet(const HashiPspMpegDemux* d, uint32_t written_packets) {
  if (!d) return written_packets;
  uint32_t keep = written_packets;
  if (d->enable_video) {
    if (d->vq_head != d->vq_tail) {
      uint32_t p0 = d->vq[d->vq_head % HASHI_PSP_MPEG_VQ_CAP].first_packet;
      if (p0 < keep) keep = p0;
    } else if (d->v_pend_valid && d->v_pend_pkt < keep) {
      keep = d->v_pend_pkt;
    }
  }
  if (d->enable_audio && d->aq_head != d->aq_tail) {
    uint32_t p0 = d->aq[d->aq_head % HASHI_PSP_MPEG_AQ_CAP].first_packet;
    if (p0 < keep) keep = p0;
  }
  return keep;
}

uint32_t hashi_psp_mpeg_demux_video_queued(const HashiPspMpegDemux* d) {
  return d ? d->vq_tail - d->vq_head : 0;
}

uint32_t hashi_psp_mpeg_demux_audio_queued(const HashiPspMpegDemux* d) {
  return d ? d->aq_tail - d->aq_head : 0;
}
