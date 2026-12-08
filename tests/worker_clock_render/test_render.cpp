#include "worker_clock_saver.h"
#include <cstdio>
#include <cstdlib>
namespace reference_clock {
void reset();
void draw(Adafruit_ILI9341&, const struct tm*, bool, uint32_t);
}
static unsigned frames=0, maxBitmaps=0, maxWrites=0;
static unsigned long long totalWrites=0;
static void require(bool b,const char* s) {
 if(!b) { fprintf(stderr,"FAIL at frame %u: %s\n",frames,s); exit(1); }
}
static void preview(const Adafruit_ILI9341& d,const char* name) {
 FILE* f=fopen(name,"wb"); require(f!=nullptr,"create pixel preview");
 fprintf(f,"P6\n320 240\n255\n");
 for(uint16_t c:d.pixels) {
  unsigned char rgb[]={static_cast<unsigned char>(((c>>11)&31)*255/31),
    static_cast<unsigned char>(((c>>5)&63)*255/63),static_cast<unsigned char>((c&31)*255/31)};
  fwrite(rgb,1,3,f);
 }
 fclose(f);
}
static void reset(Adafruit_ILI9341& actual) {
 worker_clock_saver::reset(); reference_clock::reset();
 actual.target=nullptr;
 actual.fillScreen(0x1234);
}
static void frame(Adafruit_ILI9341& actual, Adafruit_ILI9341& expected,
                  const tm* t,bool valid,uint32_t now,bool first=false) {
 reference_clock::draw(expected,t,valid,now);
 actual.target=&expected.pixels;
 actual.counters();
 worker_clock_saver::draw(actual,t,valid,now);
 ++frames;
 require(actual.pixels==expected.pixels,"all 76,800 final pixels equal legacy (no trails)");
 require(actual.clears==0,"animation must not clear the physical display");
 require(actual.intermediate==0,"every transmitted pixel must already be its final color");
 if(!first) require(actual.blackouts==0,"animation must not blank the physical display");
 require(actual.bitmaps<=30,"at most one bitmap transaction per 8-row strip");
 if(first) require(actual.writes==320*240,"reset must replace entire stale UI");
 else { maxBitmaps=std::max(maxBitmaps,actual.bitmaps); maxWrites=std::max(maxWrites,actual.writes); totalWrites+=actual.writes; }
}
int main() {
 Adafruit_ILI9341 actual, expected;
 tm t={}; t.tm_year=126; t.tm_yday=341; t.tm_hour=23; t.tm_min=59;
 reset(actual);
 frame(actual,expected,&t,true,1000,true);
 preview(actual,"preview-2359.ppm");
 frame(actual,expected,&t,true,1140);
 require(actual.bitmaps>0,"moving worker sends pixels");
 printf("Moving frame: %u bitmap transactions, %u pixel writes\n",actual.bitmaps,actual.writes);
 frame(actual,expected,&t,true,1140);
 require(actual.writes==0,"identical frame sends no pixels");
 // Patrol reaches both horizontal bounds, crossing strip boundaries.
 for(unsigned i=1;i<=200;++i) { t.tm_sec=(i*140/1000)%60; frame(actual,expected,&t,true,1140+i*140); }
 // Initial invalid time, recovery, loss after valid time, and null pointer.
 reset(actual);
 for(unsigned i=0;i<80;++i) frame(actual,expected,nullptr,false,30000+i*140,i==0);
 preview(actual,"preview-invalid.ppm");
 frame(actual,expected,&t,true,42000);
 frame(actual,expected,&t,false,42140);
 frame(actual,expected,nullptr,true,42280);
 reset(actual); frame(actual,expected,&t,true,42280,true);
 // Carry, climb, hammer, remove/add, crate inventory, interrupted transitions.
 const int changes[][2]={{0,0},{12,34},{8,8},{23,59},{0,0},{11,11},{22,22}};
 uint32_t now=42420;
 for(unsigned change=0;change<sizeof(changes)/sizeof(changes[0]);++change) {
  t.tm_hour=changes[change][0]; t.tm_min=changes[change][1];
  if(change==0) ++t.tm_yday;
  for(unsigned i=0;i<1000;++i) {
   t.tm_sec=(i*140/1000)%60;
   frame(actual,expected,&t,true,now); now+=140;
   if(change==0 && (i==10||i==100||i==300||i==900)) {
    char name[64]; snprintf(name,sizeof(name),"preview-transition-%u.ppm",i); preview(actual,name);
   }
  }
 }
 for(unsigned i=0;i<100;++i) { t.tm_min=i%60; frame(actual,expected,&t,true,now); now+=139+(i%3); }
 // Frame selection boundaries, zero delta, long gaps, uint32 millis wrap.
 reset(actual);
 const uint32_t times[]={0,1,139,140,141,279,280,281,100000,0xFFFFFF00U,0xFFFFFF8CU,24,164};
 for(unsigned i=0;i<sizeof(times)/sizeof(times[0]);++i) frame(actual,expected,&t,true,times[i],i==0);
 for(unsigned i=0;i<12;++i) { reset(actual); t.tm_hour=i; frame(actual,expected,&t,true,1000,true); }
 printf("PASS: %u differential frames; zero physical clears/intermediate-color writes; max steady bitmaps=%u, max steady pixel writes=%u, total steady pixel writes=%llu\n",frames,maxBitmaps,maxWrites,totalWrites);
}
