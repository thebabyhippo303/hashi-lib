// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
/*
 * hashi/psp_mpeg_demux.h - clean-room PSP PSMF & MPEG-PS elementary-stream demuxer.
 *
 * Parses PSMF container headers and demuxes 2048-byte ISO 13818-1 MPEG-PS packs
 * into queued video (stream 0xE0, H.264/AVC AUD-delimited access units with 90 kHz
 * PTS/DTS) and audio (private stream 1 0xBD, PSP audio frame-header framing with
 * 2048-sample @ 44.1 kHz PTS stepping) access units backed by circular ES stores.
 *
 * Codec-agnostic: callers plug in their own video/audio decoders to consume popped AUs.
 */
#ifndef HASHI_PSP_MPEG_DEMUX_H
#define HASHI_PSP_MPEG_DEMUX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HASHI_PSP_MPEG_PACKET_SIZE 2048u
#define HASHI_PSP_MPEG_VQ_CAP 512u
#define HASHI_PSP_MPEG_AQ_CAP 1024u

enum {
  HASHI_PSP_MPEG_OK = 0,
  HASHI_PSP_MPEG_ERR_ARG = -1,
  HASHI_PSP_MPEG_ERR_FORMAT = -2,
  HASHI_PSP_MPEG_ERR_NODATA = -3,
  HASHI_PSP_MPEG_ERR_OVERFLOW = -4
};

typedef struct HashiPspPsmfInfo {
  uint32_t stream_offset;
  uint32_t stream_size;
} HashiPspPsmfInfo;

typedef struct HashiPspMpegAu {
  uint32_t pts;
  uint32_t dts;
  uint32_t first_packet;
  uint32_t es_offset;
  uint32_t es_size;
} HashiPspMpegAu;

typedef struct HashiPspMpegDemux {
  uint8_t* video_es;
  uint32_t video_es_size;
  uint8_t* audio_es;
  uint32_t audio_es_size;
  int enable_video;
  int enable_audio;

  uint32_t packets_demuxed;

  /* Video AU state */
  HashiPspMpegAu vq[HASHI_PSP_MPEG_VQ_CAP];
  uint32_t vq_head, vq_tail;
  uint32_t v_window;
  uint32_t v_pos;
  int v_have_any;
  int v_pend_valid;
  uint32_t v_pend_pts, v_pend_dts, v_pend_pkt, v_pend_start, v_pend_size;
  int v_pes_pts_valid;
  uint32_t v_pes_pts, v_pes_dts;

  /* Audio AU state */
  HashiPspMpegAu aq[HASHI_PSP_MPEG_AQ_CAP];
  uint32_t aq_head, aq_tail;
  uint32_t a_bytes_seen;
  uint32_t a_frame_bytes;
  uint32_t a_header_word;
  uint32_t a_pts0;
  int a_have_pts;
  uint32_t a_emitted;
  uint32_t a_pkt_mark;
} HashiPspMpegDemux;

/* Parse a 16-byte (or larger) PSMF header: validates "PSMF" magic and 2048-byte aligned size. */
int hashi_psp_psmf_parse_header(const uint8_t* hdr, size_t len, HashiPspPsmfInfo* out);

/* Decode a 5-byte ISO 13818-1 PES PTS/DTS timestamp (low 32 bits of 33-bit 90 kHz clock). */
uint32_t hashi_psp_mpeg_parse_pes_pts(const uint8_t p[5]);

/* Initialize a demuxer with caller-provided circular ES buffers (either may be NULL to disable
 * payload storage while still tracking AU metadata/timestamps). */
void hashi_psp_mpeg_demux_init(HashiPspMpegDemux* d, uint8_t* video_es, uint32_t video_es_size,
                               uint8_t* audio_es, uint32_t audio_es_size);

/* Enable/disable video (0xE0) and audio (0xBD) stream collection (both enabled by default). */
void hashi_psp_mpeg_demux_set_streams(HashiPspMpegDemux* d, int enable_video, int enable_audio);

/* Feed one 2048-byte MPEG-PS pack with monotonic packet index `packet_index`.
 * Returns HASHI_PSP_MPEG_OK or HASHI_PSP_MPEG_ERR_OVERFLOW if an AU queue is full. */
int hashi_psp_mpeg_demux_feed_packet(HashiPspMpegDemux* d, const uint8_t pack[HASHI_PSP_MPEG_PACKET_SIZE],
                                     uint32_t packet_index);

/* Flush the trailing in-progress video access unit at end-of-stream. */
int hashi_psp_mpeg_demux_flush_video(HashiPspMpegDemux* d);

/* Pop the next video or audio AU. Copies payload bytes into `payload_out` (up to `payload_cap`)
 * when `payload_out != NULL` and the corresponding ES buffer is attached. */
int hashi_psp_mpeg_demux_pop_video(HashiPspMpegDemux* d, HashiPspMpegAu* out,
                                   uint8_t* payload_out, uint32_t payload_cap);
int hashi_psp_mpeg_demux_pop_audio(HashiPspMpegDemux* d, HashiPspMpegAu* out,
                                   uint8_t* payload_out, uint32_t payload_cap);

/* Oldest packet index still referenced by any queued or in-progress AU (or `written_packets` if idle).
 * Useful for releasing ring-buffer slots as AUs are consumed. */
uint32_t hashi_psp_mpeg_demux_oldest_packet(const HashiPspMpegDemux* d, uint32_t written_packets);

uint32_t hashi_psp_mpeg_demux_video_queued(const HashiPspMpegDemux* d);
uint32_t hashi_psp_mpeg_demux_audio_queued(const HashiPspMpegDemux* d);

#ifdef __cplusplus
}
#endif

#endif
