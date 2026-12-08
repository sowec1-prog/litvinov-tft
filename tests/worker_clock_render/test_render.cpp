#include "worker_clock_saver.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <vector>
#include "sky_logic.h"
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
#if !defined(TEST_LEGACY_BASELINE)
static void solarFrame(Adafruit_ILI9341& actual, tm t, const char* name,
                       uint16_t expectedTopColor, uint32_t now) {
 worker_clock_saver::reset(); reference_clock::reset();
 actual.target=nullptr; actual.fillScreen(0x1234); actual.counters();
 worker_clock_saver::setSolarLocation(50.0755,14.4378);
 worker_clock_saver::setLocalUtcOffsetSeconds(7200);
 worker_clock_saver::draw(actual,&t,true,now);
 require(actual.clears==0,"solar saver must not clear the physical display");
 require(actual.blackouts==0,"solar saver must not blank the display");
 require(actual.bitmaps==30,"solar first frame updates through bounded strips");
 require(actual.pixels[0]==expectedTopColor,"solar phase selects the expected sky");
 require(actual.pixels[0]==actual.pixels[86*320] &&
         actual.pixels[0]==actual.pixels[196*320],
         "solar sky stays one color from top to lowered horizon");
 require(actual.pixels[197*320]==0x2146,
         "shorter cobblestone sidewalk begins lower in frame");
 if(expectedTopColor==0x3BF3) {
  require(actual.pixels[103*320+130]==0xFFFF,
          "inner hour digit moves toward the colon");
  require(actual.pixels[103*320+118]==expectedTopColor,
          "old wide digit position is vacated");
  require(actual.pixels[103*320+160]==0xC800 &&
          actual.pixels[103*320+172]==expectedTopColor,
          "colon is centered with a narrower digit-to-colon gap");
 }
 static const uint16_t allowed[]={0x0000,0xFFFF,0x7BEF,0x5AEB,0xC800,
   0x3BF3,0x7A4D,0x1106,0x2146,0x4AAB,0x5B0D,0x6B8F,0xFDE0};
 bool hasMortar=false;
 for(uint16_t color:actual.pixels) {
  require(std::find(allowed,allowed+sizeof(allowed)/sizeof(allowed[0]),color)!=
          allowed+sizeof(allowed)/sizeof(allowed[0]),"solar scene uses only registered palette colors");
  hasMortar=hasMortar||color==0x2146;
 }
 require(hasMortar,"fine cobblestone mortar is present");
 preview(actual,name);
 std::vector<uint16_t> expected=actual.pixels;
 actual.target=&expected; actual.counters();
 worker_clock_saver::draw(actual,&t,true,now);
 require(actual.clears==0 && actual.writes==0 && actual.intermediate==0,
         "identical solar frame sends no pixels and has no intermediate colors");
}
#endif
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
#if !defined(TEST_LEGACY_BASELINE)
 #if defined(_WIN32)
 _putenv_s("TZ","CET-1CEST,M3.5.0/2,M10.5.0/3"); _tzset();
 #endif
 tm sky={}; sky.tm_year=126; sky.tm_mon=5; sky.tm_mday=21; sky.tm_yday=171;
 sky.tm_isdst=1; sky.tm_hour=4; sky.tm_min=30;
 solarFrame(actual,sky,"preview-sky-dawn.ppm",0x7A4D,50000);
 sky.tm_hour=12; sky.tm_min=0;
 solarFrame(actual,sky,"preview-sky-noon.ppm",0x3BF3,50140);
 sky.tm_hour=21; sky.tm_min=30;
 solarFrame(actual,sky,"preview-sky-dusk.ppm",0x7A4D,50280);
 sky.tm_hour=0; sky.tm_mday=22; sky.tm_yday=172; sky.tm_min=30;
 solarFrame(actual,sky,"preview-sky-night.ppm",0x1106,50420);
 #endif
 printf("PASS: %u differential frames; zero physical clears/intermediate-color writes; max steady bitmaps=%u, max steady pixel writes=%u, total steady pixel writes=%llu\n",frames,maxBitmaps,maxWrites,totalWrites);
}
