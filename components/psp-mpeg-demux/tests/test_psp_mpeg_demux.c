// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include <assert.h>
#include <hashi/psp_mpeg_demux.h>
#include <stdio.h>
#include <string.h>

static void encode_pts(uint8_t out[5], uint8_t prefix4, uint32_t pts) {
  out[0] = (uint8_t)((prefix4 << 4) | (((pts >> 30) & 7u) << 1) | 1u);
  out[1] = (uint8_t)((pts >> 22) & 0xFFu);
  out[2] = (uint8_t)((((pts >> 15) & 0x7Fu) << 1) | 1u);
  out[3] = (uint8_t)((pts >> 7) & 0xFFu);
  out[4] = (uint8_t)(((pts & 0x7Fu) << 1) | 1u);
}

int main(void) {
  /* 1. PSMF header parsing */
  {
    uint8_t hdr[16] = {
      'P', 'S', 'M', 'F', '0', '0', '1', '5',
      0x00, 0x00, 0x08, 0x00, /* offset = 0x800 */
      0x00, 0x01, 0x00, 0x00  /* size = 0x10000 (2048-aligned) */
    };
    HashiPspPsmfInfo info;
    assert(hashi_psp_psmf_parse_header(hdr, sizeof hdr, &info) == HASHI_PSP_MPEG_OK);
    assert(info.stream_offset == 0x800u && info.stream_size == 0x10000u);

    hdr[15] = 0x01; /* unaligned size fails */
    assert(hashi_psp_psmf_parse_header(hdr, sizeof hdr, &info) == HASHI_PSP_MPEG_ERR_FORMAT);
    hdr[0] = 'X';
    assert(hashi_psp_psmf_parse_header(hdr, sizeof hdr, &info) == HASHI_PSP_MPEG_ERR_FORMAT);
  }

  /* 2. PES PTS round-trip */
  {
    uint8_t enc[5];
    encode_pts(enc, 0x2, 90000u * 7u + 3003u);
    assert(hashi_psp_mpeg_parse_pes_pts(enc) == 90000u * 7u + 3003u);
  }

  /* 3. Demux synthetic 2048-byte MPEG-PS pack carrying two H.264 AUDs + one 0xBD audio frame */
  {
    uint8_t ves[4096], aes[4096];
    HashiPspMpegDemux d;
    hashi_psp_mpeg_demux_init(&d, ves, sizeof ves, aes, sizeof aes);

    uint8_t pack[HASHI_PSP_MPEG_PACKET_SIZE];
    memset(pack, 0, sizeof pack);
    uint32_t pos = 0;

    /* Pack header 0xBA (14 bytes, stuffing = 0) */
    pack[pos + 0] = 0; pack[pos + 1] = 0; pack[pos + 2] = 1; pack[pos + 3] = 0xBA;
    pos += 14;

    /* Video PES 0xE0: PTS=90000, DTS=87000, two AUDs */
    static const uint8_t vpayload[] = {
      0x00, 0x00, 0x01, 0x09, 0x10, 0xAA, 0xBB, /* AU 0 (7 bytes) */
      0x00, 0x00, 0x01, 0x09, 0x30, 0xCC, 0xDD, 0xEE /* AU 1 (8 bytes) */
    };
    uint32_t vpes_len = 3 + 10 + (uint32_t)sizeof vpayload;
    pack[pos + 0] = 0; pack[pos + 1] = 0; pack[pos + 2] = 1; pack[pos + 3] = 0xE0;
    pack[pos + 4] = (uint8_t)(vpes_len >> 8); pack[pos + 5] = (uint8_t)(vpes_len & 0xFF);
    pack[pos + 6] = 0x80; pack[pos + 7] = 0xC0; pack[pos + 8] = 10; /* PTS + DTS */
    encode_pts(pack + pos + 9, 0x3, 90000u);
    encode_pts(pack + pos + 14, 0x1, 87000u);
    memcpy(pack + pos + 19, vpayload, sizeof vpayload);
    pos += 6 + vpes_len;

    /* Audio PES 0xBD: 4-byte subheader + 8-byte 0x0F 0xD0 header (frame_words=2 -> 2*8+16 = 32 bytes total) */
    uint8_t apayload[4 + 32];
    memset(apayload, 0x42, sizeof apayload);
    apayload[0] = 0x00; apayload[1] = 0x00; apayload[2] = 0x00; apayload[3] = 0x00;
    apayload[4] = 0x0F; apayload[5] = 0xD0; apayload[6] = 0x00; apayload[7] = 0x02; /* 2*8 + 16 = 32 B */
    uint32_t apes_len = 3 + 5 + (uint32_t)sizeof apayload;
    pack[pos + 0] = 0; pack[pos + 1] = 0; pack[pos + 2] = 1; pack[pos + 3] = 0xBD;
    pack[pos + 4] = (uint8_t)(apes_len >> 8); pack[pos + 5] = (uint8_t)(apes_len & 0xFF);
    pack[pos + 6] = 0x80; pack[pos + 7] = 0x80; pack[pos + 8] = 5; /* PTS only */
    encode_pts(pack + pos + 9, 0x2, 90000u);
    memcpy(pack + pos + 14, apayload, sizeof apayload);
    pos += 6 + apes_len;

    /* Program end 0xB9 */
    pack[pos + 0] = 0; pack[pos + 1] = 0; pack[pos + 2] = 1; pack[pos + 3] = 0xB9;

    assert(hashi_psp_mpeg_demux_feed_packet(&d, pack, 5) == HASHI_PSP_MPEG_OK);
    assert(hashi_psp_mpeg_demux_video_queued(&d) == 1); /* AU 0 closed by AU 1 */
    assert(hashi_psp_mpeg_demux_audio_queued(&d) == 1);
    assert(hashi_psp_mpeg_demux_flush_video(&d) == HASHI_PSP_MPEG_OK);
    assert(hashi_psp_mpeg_demux_video_queued(&d) == 2);

    HashiPspMpegAu au;
    uint8_t out[64];
    assert(hashi_psp_mpeg_demux_pop_video(&d, &au, out, sizeof out) == HASHI_PSP_MPEG_OK);
    assert(au.pts == 90000u && au.dts == 87000u && au.es_size == 7 && au.first_packet == 5);
    assert(memcmp(out, vpayload, 7) == 0);

    assert(hashi_psp_mpeg_demux_pop_video(&d, &au, out, sizeof out) == HASHI_PSP_MPEG_OK);
    assert(au.pts == 93003u && au.dts == 90003u && au.es_size == 8);
    assert(memcmp(out, vpayload + 7, 8) == 0);

    assert(hashi_psp_mpeg_demux_pop_audio(&d, &au, out, sizeof out) == HASHI_PSP_MPEG_OK);
    assert(au.pts == 90000u && au.es_size == 32);
    assert(memcmp(out, apayload + 4, 32) == 0);

    assert(hashi_psp_mpeg_demux_oldest_packet(&d, 6) == 6);
    assert(hashi_psp_mpeg_demux_pop_video(&d, &au, out, sizeof out) == HASHI_PSP_MPEG_ERR_NODATA);
  }

  printf("hashi_psp_mpeg_demux: ok\n");
  return 0;
}
