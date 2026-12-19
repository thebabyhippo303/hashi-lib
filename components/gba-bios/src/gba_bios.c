// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 The Nimbus Recompilation Project.
//
// Hashi GBA BIOS: clean-room services implemented from documented GBA BIOS contracts.
#include "hashi/gba_bios.h"
#include <stddef.h>
#include <limits.h>
static int64_t signed32(uint32_t v) { return v & 0x80000000u ? (int64_t)v - 0x100000000ll : v; }
static uint32_t isqrt32(uint32_t value) {
  uint32_t root=0, bit=1u<<30;
  while (bit>value) bit>>=2;
  while (bit) {
    if (value>=root+bit) { value-=root+bit; root=(root>>1)+bit; }
    else root>>=1;
    bit>>=2;
  }
  return root;
}
/* ARM-style low-word multiplication and arithmetic shifts are explicit, so
 * host signed overflow and implementation-defined right shifts cannot affect
 * the fixed-point BIOS polynomial. Inputs are documented signed 16-bit. */
static uint32_t asr(uint32_t x, unsigned n) {
  return (x>>n) | ((x&0x80000000u)?(~0u<<(32-n)):0);
}
static uint32_t arctan(uint32_t x) {
  uint32_t a=0u-asr(x*x,14), b=0xa9;
  const uint32_t coefficients[]={0x390,0x91c,0xfb6,0x16aa,0x2081,0x3651,0xa2f9};
  for(unsigned i=0;i<7;i++) b=asr(b*a,14)+coefficients[i];
  return asr(x*b,16);
}
static uint32_t arctan2(uint32_t xv,uint32_t yv) {
  const int64_t x=signed32(xv), y=signed32(yv);
  if(!y)return x<0?0x8000:0;
  if(!x)return y<0?0xc000:0x4000;
  const uint64_t ax=x<0?(uint64_t)-x:(uint64_t)x, ay=y<0?(uint64_t)-y:(uint64_t)y;
  uint32_t angle;
  if(ax>=ay) {
    angle=arctan((uint32_t)((y*16384)/x));
    if(x<0)angle+=0x8000;
    else if(y<0)angle+=0x10000;
  } else {
    angle=0x4000-arctan((uint32_t)((x*16384)/y));
    if(y<0)angle+=0x8000;
  }
  return angle;
}
static HashiGbaBiosResult copy(unsigned fast, uint32_t* r, const HashiGbaBiosBus* b) {
  uint32_t source=r[0], destination=r[1], count=r[2]&0x1fffffu;
  const unsigned width=fast || (r[2]&(1u<<26)) ? 4 : 2;
  const int fill=(r[2]&(1u<<24))!=0;
  if (fast) count=(count+7u)&~7u;
  const uint64_t bytes=(uint64_t)count*width;
  /* BIOS block transfers ignore low address bits (including Thumb code
   * pointers copied into RAM). This is not an alignment argument error. */
  source&=~(width-1u);destination&=~(width-1u);
  if (source+bytes>UINT32_MAX || destination+bytes>UINT32_MAX)
    return HASHI_GBA_BIOS_BAD_ARGUMENT;
  // GBA protects BIOS-region source accesses, including the source end.
  if (source<0x02000000u || source+bytes<0x02000000u || !count) return HASHI_GBA_BIOS_OK;
  uint32_t fixed=0;
  if (fill && !b->read(b->user,source,width,&fixed)) return HASHI_GBA_BIOS_MEMORY_FAULT;
  while (count) {
    const unsigned batch=fast?8:1;
    uint32_t values[8];
    // CpuFastSet loads the entire 32-byte block before storing it. This matters
    // for overlapping regions; neither memcpy nor memmove expresses its contract.
    for (unsigned i=0;i<batch;++i) {
      values[i]=fixed;
      if (!fill && !b->read(b->user,source+i*width,width,&values[i])) return HASHI_GBA_BIOS_MEMORY_FAULT;
    }
    for (unsigned i=0;i<batch;++i)
      if (!b->write(b->user,destination+i*width,width,values[i])) return HASHI_GBA_BIOS_MEMORY_FAULT;
    if (!fill) source+=batch*width;
    destination+=batch*width; count-=batch;
  }
  return HASHI_GBA_BIOS_OK;
}
static HashiGbaBiosResult lz77(unsigned vram, uint32_t* r, const HashiGbaBiosBus* b) {
  uint32_t source=r[0], destination=r[1], header;
  if ((source&3) || (vram && (destination&1))) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  if (!b->read(b->user,source,4,&header)) return HASHI_GBA_BIOS_MEMORY_FAULT;
  if ((header&255)!=0x10) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  const uint32_t size=header>>8;
  if ((uint64_t)destination+size+1>UINT32_MAX || source>UINT32_MAX-4) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  source+=4;
  uint32_t produced=0, pending=0;
  while (produced<size) {
    uint32_t flags;
    if (source==UINT32_MAX || !b->read(b->user,source++,1,&flags)) return HASHI_GBA_BIOS_MEMORY_FAULT;
    for (unsigned bit=0;bit<8 && produced<size;++bit) {
      uint32_t length=1, distance=0, value=0;
      if (flags&(0x80u>>bit)) {
        uint32_t a,c;
        if (source>UINT32_MAX-2 || !b->read(b->user,source++,1,&a) || !b->read(b->user,source++,1,&c)) return HASHI_GBA_BIOS_MEMORY_FAULT;
        length=(a>>4)+3; distance=((a&15)<<8)+c+1;
        if (distance>produced || length>size-produced) return HASHI_GBA_BIOS_BAD_ARGUMENT;
      } else if (source==UINT32_MAX || !b->read(b->user,source++,1,&value)) return HASHI_GBA_BIOS_MEMORY_FAULT;
      while (length--) {
        if (distance && !b->read(b->user,destination+produced-distance,1,&value)) return HASHI_GBA_BIOS_MEMORY_FAULT;
        value&=255;
        if (!vram) {
          if (!b->write(b->user,destination+produced,1,value)) return HASHI_GBA_BIOS_MEMORY_FAULT;
        } else if (!(produced&1)) pending=value;
        else if (!b->write(b->user,destination+produced-1,2,pending|(value<<8))) return HASHI_GBA_BIOS_MEMORY_FAULT;
        ++produced;
      }
    }
  }
  // VRAM streams should have even length. Preserve the pending halfword behavior
  // explicitly instead of silently performing a forbidden byte write.
  if (vram && (produced&1)) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  return HASHI_GBA_BIOS_OK;
}
static HashiGbaBiosResult huffman(uint32_t* r, const HashiGbaBiosBus* b) {
  uint32_t header, tree_size;
  if ((r[0]&3) || (r[1]&3) || r[0]>UINT32_MAX-520) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  if (!b->read(b->user,r[0],4,&header) || !b->read(b->user,r[0]+4,1,&tree_size)) return HASHI_GBA_BIOS_MEMORY_FAULT;
  const unsigned unit=header&15; const uint32_t size=header>>8;
  if ((header&0xf0)!=0x20 || (unit!=4 && unit!=8) || (size&3) || (uint64_t)r[1]+size>UINT32_MAX) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  const uint32_t root=r[0]+5, stream_start=r[0]+4+((tree_size&255)+1)*2;
  uint32_t source=stream_start, input=0, output=0, done=0;
  unsigned remaining=0, used=0;
  while (done<size) {
    uint32_t node=root, value;
    for (;;) {
      uint32_t descriptor;
      if (node<root || node>=stream_start) return HASHI_GBA_BIOS_BAD_ARGUMENT;
      if (!b->read(b->user,node,1,&descriptor)) return HASHI_GBA_BIOS_MEMORY_FAULT;
      if (!remaining) {
        if (source>UINT32_MAX-4 || !b->read(b->user,source,4,&input)) return HASHI_GBA_BIOS_MEMORY_FAULT;
        source+=4; remaining=32;
      }
      const unsigned side=input>>31; input<<=1; --remaining;
      node=(node&~1u)+(descriptor&63)*2+2+side;
      if (node>=stream_start) return HASHI_GBA_BIOS_BAD_ARGUMENT;
      if (descriptor&(side?0x40:0x80)) {
        if (!b->read(b->user,node,1,&value)) return HASHI_GBA_BIOS_MEMORY_FAULT;
        break;
      }
    }
    output|=(value&((1u<<unit)-1))<<used; used+=unit;
    if (used==32) {
      if (!b->write(b->user,r[1]+done,4,output)) return HASHI_GBA_BIOS_MEMORY_FAULT;
      done+=4; used=0; output=0;
    }
  }
  return HASHI_GBA_BIOS_OK;
}
/* Mathematical sine samples in signed Q14, independently generated as
 * trunc(sin(index*pi/128)*16384); not extracted from any BIOS image. */
static const int16_t sine_q14[256]={
0,402,803,1205,1605,2005,2404,2801,3196,3589,3980,4369,4756,5139,5519,5896,
6269,6639,7005,7366,7723,8075,8423,8765,9102,9434,9759,10079,10393,10701,11002,11297,
11585,11866,12139,12406,12665,12916,13159,13395,13622,13842,14053,14255,14449,14634,14810,14978,
15136,15286,15426,15557,15678,15790,15892,15985,16069,16142,16206,16260,16305,16339,16364,16379,
16384,16379,16364,16339,16305,16260,16206,16142,16069,15985,15892,15790,15678,15557,15426,15286,
15136,14978,14810,14634,14449,14255,14053,13842,13622,13395,13159,12916,12665,12406,12139,11866,
11585,11297,11002,10701,10393,10079,9759,9434,9102,8765,8423,8075,7723,7366,7005,6639,
6269,5896,5519,5139,4756,4369,3980,3589,3196,2801,2404,2005,1605,1205,803,402,
0,-402,-803,-1205,-1605,-2005,-2404,-2801,-3196,-3589,-3980,-4369,-4756,-5139,-5519,-5896,
-6269,-6639,-7005,-7366,-7723,-8075,-8423,-8765,-9102,-9434,-9759,-10079,-10393,-10701,-11002,-11297,
-11585,-11866,-12139,-12406,-12665,-12916,-13159,-13395,-13622,-13842,-14053,-14255,-14449,-14634,-14810,-14978,
-15136,-15286,-15426,-15557,-15678,-15790,-15892,-15985,-16069,-16142,-16206,-16260,-16305,-16339,-16364,-16379,
-16384,-16379,-16364,-16339,-16305,-16260,-16206,-16142,-16069,-15985,-15892,-15790,-15678,-15557,-15426,-15286,
-15136,-14978,-14810,-14634,-14449,-14255,-14053,-13842,-13622,-13395,-13159,-12916,-12665,-12406,-12139,-11866,
-11585,-11297,-11002,-10701,-10393,-10079,-9759,-9434,-9102,-8765,-8423,-8075,-7723,-7366,-7005,-6639,
-6269,-5896,-5519,-5139,-4756,-4369,-3980,-3589,-3196,-2801,-2404,-2005,-1605,-1205,-803,-402};
static int32_t signed16(uint32_t value) {return (value&0x8000u)?(int32_t)(value&0xffffu)-65536:(int32_t)(value&0xffffu);}
static uint32_t affine_product(int32_t trig,int32_t scale) {return asr((uint32_t)trig*(uint32_t)scale,14);}
static HashiGbaBiosResult affine(unsigned object,uint32_t* r,const HashiGbaBiosBus* b) {
 const uint32_t source_stride=object?8:20;
 if(object && r[3]>UINT32_MAX/4)return HASHI_GBA_BIOS_BAD_ARGUMENT;
 const uint32_t destination_stride=object?r[3]*4u:16;
 if((r[0]&(object?1u:3u)) || (r[1]&(object?1u:3u)) || (uint64_t)r[0]+(uint64_t)r[2]*source_stride>UINT32_MAX || (uint64_t)r[1]+(uint64_t)r[2]*destination_stride>UINT32_MAX)return HASHI_GBA_BIOS_BAD_ARGUMENT;
 uint32_t source=r[0],destination=r[1];
 for(uint32_t index=0;index<r[2];index++) {
  uint32_t sx,sy,angle,ox=0,oy=0,dx=0,dy=0;
  if(!object && (!b->read(b->user,source,4,&ox) || !b->read(b->user,source+4,4,&oy) || !b->read(b->user,source+8,2,&dx) || !b->read(b->user,source+10,2,&dy)))return HASHI_GBA_BIOS_MEMORY_FAULT;
  uint32_t scale_at=source+(object?0:12);
  if(!b->read(b->user,scale_at,2,&sx) || !b->read(b->user,scale_at+2,2,&sy) || !b->read(b->user,scale_at+4,2,&angle))return HASHI_GBA_BIOS_MEMORY_FAULT;
  const unsigned theta=(angle>>8)&255;
  int32_t sine=sine_q14[theta],cosine=sine_q14[(theta+64)&255];
  uint32_t pa=affine_product(cosine,signed16(sx)),pb=0u-affine_product(sine,signed16(sx));
  uint32_t pc=affine_product(sine,signed16(sy)),pd=affine_product(cosine,signed16(sy));
  uint32_t stride=object?r[3]:2;
  if(!b->write(b->user,destination,2,pa) || !b->write(b->user,destination+stride,2,pb) || !b->write(b->user,destination+stride*2,2,pc) || !b->write(b->user,destination+stride*3,2,pd))return HASHI_GBA_BIOS_MEMORY_FAULT;
  if(!object) {
   uint32_t x=ox-pa*(uint32_t)signed16(dx)-pb*(uint32_t)signed16(dy);
   uint32_t y=oy-pc*(uint32_t)signed16(dx)-pd*(uint32_t)signed16(dy);
   if(!b->write(b->user,destination+8,4,x) || !b->write(b->user,destination+12,4,y))return HASHI_GBA_BIOS_MEMORY_FAULT;
  }
  source+=source_stride;destination+=destination_stride;
 }
 return HASHI_GBA_BIOS_OK;
}
/* Byte-producing services share the physical write-width contract. */
typedef struct Output { const HashiGbaBiosBus* bus; uint32_t at, pending; unsigned half, used; } Output;
static int output_byte(Output* o,uint32_t value) {
 value&=255;
 if(!o->half) {if(!o->bus->write(o->bus->user,o->at++,1,value))return 0;}
 else if(!o->used) {o->pending=value;o->used=1;}
 else {if(!o->bus->write(o->bus->user,o->at,2,o->pending|(value<<8)))return 0;o->at+=2;o->used=0;}
 return 1;
}
static HashiGbaBiosResult run_length(unsigned vram,uint32_t* r,const HashiGbaBiosBus* b) {
 uint32_t header,source=r[0];
 if((source&3) || (vram && (r[1]&1)))return HASHI_GBA_BIOS_BAD_ARGUMENT;
 if(!b->read(b->user,source,4,&header))return HASHI_GBA_BIOS_MEMORY_FAULT;
 uint32_t size=header>>8;
 if((header&255)!=0x30 || (vram && (size&1)) || (uint64_t)r[1]+size>UINT32_MAX || source>UINT32_MAX-4)return HASHI_GBA_BIOS_BAD_ARGUMENT;
 source+=4;Output out={b,r[1],0,vram,0};uint32_t done=0;
 while(done<size) {
  uint32_t flag,value=0;if(source==UINT32_MAX || !b->read(b->user,source++,1,&flag))return HASHI_GBA_BIOS_MEMORY_FAULT;
  uint32_t count=(flag&127)+((flag&128)?3:1);
  if(count>size-done)return HASHI_GBA_BIOS_BAD_ARGUMENT;
  if(flag&128) {if(source==UINT32_MAX || !b->read(b->user,source++,1,&value))return HASHI_GBA_BIOS_MEMORY_FAULT;}
  while(count--) {
   if(!(flag&128) && (source==UINT32_MAX || !b->read(b->user,source++,1,&value)))return HASHI_GBA_BIOS_MEMORY_FAULT;
   if(!output_byte(&out,value))return HASHI_GBA_BIOS_MEMORY_FAULT;
   done++;
  }
 }
 return HASHI_GBA_BIOS_OK;
}
static HashiGbaBiosResult diff_filter(unsigned service,uint32_t* r,const HashiGbaBiosBus* b) {
 uint32_t header,source=r[0],sum=0;unsigned width=service==0x18?2:1,half=service!=0x16;
 if((source&3) || (half && (r[1]&1)))return HASHI_GBA_BIOS_BAD_ARGUMENT;
 if(!b->read(b->user,source,4,&header))return HASHI_GBA_BIOS_MEMORY_FAULT;
 uint32_t size=header>>8;
 if((header&255)!=(0x80u|width) || (half && (size&1)) || (uint64_t)r[1]+size>UINT32_MAX || (uint64_t)source+4+size>UINT32_MAX)return HASHI_GBA_BIOS_BAD_ARGUMENT;
 source+=4;Output out={b,r[1],0,half,0};
 for(uint32_t done=0;done<size;done+=width) {
  uint32_t value;if(!b->read(b->user,source+done,width,&value))return HASHI_GBA_BIOS_MEMORY_FAULT;
  sum+=value;
  if(!output_byte(&out,sum))return HASHI_GBA_BIOS_MEMORY_FAULT;
  if(width==2 && !output_byte(&out,sum>>8))return HASHI_GBA_BIOS_MEMORY_FAULT;
 }
 return HASHI_GBA_BIOS_OK;
}
static HashiGbaBiosResult bit_unpack(uint32_t* r,const HashiGbaBiosBus* b) {
 uint32_t length,srcbits,dstbits,offset;
 if((r[1]&3) || r[2]>UINT32_MAX-8)return HASHI_GBA_BIOS_BAD_ARGUMENT;
 if(!b->read(b->user,r[2],2,&length) || !b->read(b->user,r[2]+2,1,&srcbits) || !b->read(b->user,r[2]+3,1,&dstbits) || !b->read(b->user,r[2]+4,4,&offset))return HASHI_GBA_BIOS_MEMORY_FAULT;
 if((srcbits!=1 && srcbits!=2 && srcbits!=4 && srcbits!=8) || (dstbits!=1 && dstbits!=2 && dstbits!=4 && dstbits!=8 && dstbits!=16 && dstbits!=32) || srcbits>dstbits)return HASHI_GBA_BIOS_BAD_ARGUMENT;
 uint64_t bits=(uint64_t)length*8/srcbits*dstbits;
 if((bits&31) || (uint64_t)r[0]+length>UINT32_MAX || (uint64_t)r[1]+bits/8>UINT32_MAX)return HASHI_GBA_BIOS_BAD_ARGUMENT;
 uint32_t output=0,destination=r[1],mask=(1u<<srcbits)-1;unsigned used=0;
 for(uint32_t i=0;i<length;i++) {
  uint32_t byte;if(!b->read(b->user,r[0]+i,1,&byte))return HASHI_GBA_BIOS_MEMORY_FAULT;
  for(unsigned bit=0;bit<8;bit+=srcbits) {
   uint32_t unit=(byte>>bit)&mask;
   if(unit || (offset&0x80000000u))unit+=offset&0x7fffffffu;
   output|=unit<<used;used+=dstbits;
   if(used==32) {if(!b->write(b->user,destination,4,output))return HASHI_GBA_BIOS_MEMORY_FAULT;destination+=4;used=0;output=0;}
  }
 }
 return HASHI_GBA_BIOS_OK;
}
HashiGbaBiosResult hashi_gba_bios_call(unsigned service, uint32_t r[16], const HashiGbaBiosBus* bus) {
  if (!r) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  if (service==6 || service==7) {
    const int64_t numerator=signed32(r[service==6?0:1]), denominator=signed32(r[service==6?1:0]);
    if (!denominator) {
      /* Division by zero on the console: the BIOS shifts the divisor up until it passes the numerator, which never happens for a zero divisor, so
       * |numerator| > 1 hangs forever (no game can reach that and keep running). For a numerator of -1, 0 or 1 the loop ends at once and the
       * routine returns the sign: r0 = -1 for a negative numerator, else 1; r1 = the numerator; r3 = 1 (the behaviour other GBA implementations
       * settled on for the only reachable cases). Anything larger stays a reported failure with its operands. */
      if (numerator<-1 || numerator>1) return HASHI_GBA_BIOS_DIVIDE_BY_ZERO;
      r[0]=numerator<0?0xffffffffu:1u; r[1]=(uint32_t)numerator; r[3]=1u;
      return HASHI_GBA_BIOS_OK;
    }
    const int64_t quotient=numerator/denominator;
    r[0]=(uint32_t)quotient; r[1]=(uint32_t)(numerator%denominator);
    r[3]=(uint32_t)(quotient<0?-quotient:quotient);
    return HASHI_GBA_BIOS_OK;
  }
  if (service==9) { r[0]=arctan(r[0]); return HASHI_GBA_BIOS_OK; }
  if (service==10) { r[0]=arctan2(r[0],r[1]); return HASHI_GBA_BIOS_OK; }
  if (service==8) { r[0]=isqrt32(r[0]); return HASHI_GBA_BIOS_OK; }
  if (service!=0xb && service!=0xc && (service<0xe || service>0x18)) return HASHI_GBA_BIOS_UNIMPLEMENTED;
  if (!bus || !bus->read || !bus->write) return HASHI_GBA_BIOS_BAD_ARGUMENT;
  if (service==0xb || service==0xc) return copy(service==0xc,r,bus);
  if (service==0xe || service==0xf) return affine(service==0xf,r,bus);
  if (service==0x10) return bit_unpack(r,bus);
  if (service==0x13) return huffman(r,bus);
  if (service==0x14 || service==0x15) return run_length(service==0x15,r,bus);
  if (service>=0x16 && service<=0x18) return diff_filter(service,r,bus);
  return lz77(service==0x12,r,bus);
}

HashiGbaBiosContract hashi_gba_bios_contract(unsigned service) {
 HashiGbaBiosContract c={0,0xb,0,0,0,0};
 if(service==6 || service==7)c.result_register_mask=0xb;
 else if(service>=8 && service<=10)c.result_register_mask=1;
 if((service>=6 && service<=12) || (service>=14 && service<=24))c.native_implemented=1;
 if(service==11 || service==12 || (service>=14 && service<=24))c.memory_output=1;
 c.undefined_scratch_mask&=~c.result_register_mask;return c;
}
