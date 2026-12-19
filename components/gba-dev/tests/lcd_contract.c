// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
#include "hashi/gba_lcd.h"
#include <assert.h>
#include <stdio.h>
static unsigned starts,blank_edges;static uint64_t vblank_cycle;
static void edge(void* u,uint64_t cycle,unsigned line,int hblank,int vblank){(void)u;if(hblank)++blank_edges;else++starts;if(line==160 && !hblank){assert(vblank);vblank_cycle=cycle;}if(line==227)assert(!vblank);}
int main(void){
  HashiGbaLcd lcd;hashi_gba_lcd_init(&lcd,edge,0);
  assert(hashi_gba_lcd_advance(&lcd,1005) && !blank_edges);
  assert(hashi_gba_lcd_advance(&lcd,1006) && blank_edges==1 && lcd.hblank);
  assert(hashi_gba_lcd_advance(&lcd,1232) && lcd.line==1 && !lcd.hblank);
  assert(hashi_gba_lcd_advance(&lcd,280896));assert(starts==228 && blank_edges==228 && lcd.frames==1 && lcd.line==0);
  assert(vblank_cycle==197120);assert(!hashi_gba_lcd_advance(&lcd,0));
  // seek: line 127, 552 clocks in (the measured BIOS hand-over point); the next edge is that line's HBlank, then line 128
  HashiGbaLcd s;hashi_gba_lcd_init(&s,edge,0);starts=blank_edges=0;
  assert(!hashi_gba_lcd_seek(&s,280896) && hashi_gba_lcd_seek(&s,127*1232+552) && s.line==127 && !s.hblank && s.next==1006-552);
  assert(hashi_gba_lcd_advance(&s,1006-552) && blank_edges==1 && s.line==127 && s.hblank);
  assert(hashi_gba_lcd_advance(&s,1232-552) && starts==1 && s.line==128);
  assert(hashi_gba_lcd_seek(&s,1010) && s.line==0 && s.hblank && s.next==s.now+222);
  puts("PASS native LCD HBlank edges,228-line frame,VBlank boundaries and monotonic event time");
}
