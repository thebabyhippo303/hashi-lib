// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// GBATEK DISPSTAT:1232clocks/line, HBlankstarts1006, VBlankflaglines160..226.
// Native event scheduling only; rendering belongs to the shared GPU backend.
#include "hashi/gba_lcd.h"
#include <string.h>
void hashi_gba_lcd_init(HashiGbaLcd* lcd,void (*edge)(void*,uint64_t,unsigned,int,int),void* user){
  memset(lcd,0,sizeof *lcd);lcd->next=HASHI_GBA_HBLANK_START;lcd->edge=edge;lcd->user=user;
}
int hashi_gba_lcd_advance(HashiGbaLcd* lcd,uint64_t until){
  if(!lcd || until<lcd->now || until>UINT64_MAX-HASHI_GBA_LINE_CLOCKS)return 0;
  while(lcd->next<=until){
    lcd->now=lcd->next;
    if(!lcd->hblank){lcd->hblank=1;lcd->next+=HASHI_GBA_LINE_CLOCKS-HASHI_GBA_HBLANK_START;}
    else {lcd->hblank=0;if(++lcd->line==228){lcd->line=0;++lcd->frames;}lcd->next+=HASHI_GBA_HBLANK_START;}
    if(lcd->edge)lcd->edge(lcd->user,lcd->now,lcd->line,lcd->hblank,lcd->line>=160 && lcd->line<227);
  }
  lcd->now=until;return 1;
}
int hashi_gba_lcd_seek(HashiGbaLcd* lcd,uint32_t scan_clock){
  if(!lcd || scan_clock>=HASHI_GBA_FRAME_CLOCKS)return 0;
  const uint32_t within=scan_clock%HASHI_GBA_LINE_CLOCKS;
  lcd->line=(uint16_t)(scan_clock/HASHI_GBA_LINE_CLOCKS);
  lcd->hblank=within>=HASHI_GBA_HBLANK_START;
  lcd->next=lcd->now+(lcd->hblank?HASHI_GBA_LINE_CLOCKS-within:HASHI_GBA_HBLANK_START-within);
  return 1;
}
