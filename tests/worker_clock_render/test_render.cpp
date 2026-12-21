#include "worker_clock_saver.h"
#include "worker_clock_saver_logic.h"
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
static int maxRgb565ChannelStep(uint16_t a,uint16_t b) {
 return std::max({std::abs(static_cast<int>((a>>11)&31)-static_cast<int>((b>>11)&31)),
                  std::abs(static_cast<int>((a>>5)&63)-static_cast<int>((b>>5)&63)),
                  std::abs(static_cast<int>(a&31)-static_cast<int>(b&31))});
}
static void requireSmoothSkyColumn(const Adafruit_ILI9341& d,int x,int rows) {
 unsigned unique=0; uint16_t previous=0;
 for(int y=0;y<rows;++y) {
  const uint16_t color=d.pixels[y*320+x];
  if(y==0||color!=previous) ++unique;
  if(y>0) require(maxRgb565ChannelStep(previous,color)<=1,
                  "dawn/dusk sky changes smoothly between adjacent rows");
  previous=color;
 }
 require(unique>=20,"dawn/dusk sky contains a smooth multi-color gradient");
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
static_assert(worker_clock_saver::chooseWorkerBreakActivity(0) ==
                  worker_clock_saver::WorkerBreakActivity::kSleep &&
              worker_clock_saver::chooseWorkerBreakActivity(1) ==
                  worker_clock_saver::WorkerBreakActivity::kSleep,
              "two of ten break buckets select sleep");
static_assert(worker_clock_saver::chooseWorkerBreakActivity(2) ==
                  worker_clock_saver::WorkerBreakActivity::kSmoke &&
              worker_clock_saver::chooseWorkerBreakActivity(5) ==
                  worker_clock_saver::WorkerBreakActivity::kSmoke,
              "four of ten break buckets select smoking");
static_assert(worker_clock_saver::chooseWorkerBreakActivity(6) ==
                  worker_clock_saver::WorkerBreakActivity::kSit &&
              worker_clock_saver::chooseWorkerBreakActivity(9) ==
                  worker_clock_saver::WorkerBreakActivity::kSit,
              "four of ten break buckets select sitting");
static_assert(worker_clock_saver::workerBreakDurationMs(
                  worker_clock_saver::WorkerBreakActivity::kSmoke) == 20000,
              "smoking remains visible for at least twenty seconds");
static_assert(worker_clock_saver::workerBreakDurationMs(
                  worker_clock_saver::WorkerBreakActivity::kSit) == 20000,
              "sitting remains visible for at least twenty seconds");
static_assert(worker_clock_saver::workerBreakDurationMs(
                  worker_clock_saver::WorkerBreakActivity::kSleep) == 0,
              "sleep waits for the next minute rather than a timeout");

static void segmentTransferPlannerTest() {
 const worker_clock_saver::SegmentTransferPlan compatible=
     worker_clock_saver::buildSegmentTransferPlan(
         worker_clock_saver::ClockMasks{0x01,0x00,0x00,0x00},
         worker_clock_saver::ClockMasks{0x08,0x00,0x00,0x00});
 require(compatible.count==2 && compatible.directPairCount==1 &&
         compatible.slots[0]==0 && compatible.slots[1]==3 &&
         compatible.directAfter[0],
         "same-orientation segments use a direct transfer");
 const worker_clock_saver::SegmentTransferPlan incompatible=
     worker_clock_saver::buildSegmentTransferPlan(
         worker_clock_saver::ClockMasks{0x02,0x00,0x00,0x00},
         worker_clock_saver::ClockMasks{0x01,0x00,0x00,0x00});
 require(incompatible.count==2 && incompatible.directPairCount==0 &&
         !incompatible.directAfter[0],
         "different segment orientations return through the crate");
 const worker_clock_saver::SegmentTransferPlan rollover=
     worker_clock_saver::buildSegmentTransferPlan(
         worker_clock_saver::masksForTime(19,59),
         worker_clock_saver::masksForTime(20,0));
 require(rollover.directPairCount==4 &&
         worker_clock_saver::directTransferTargetsKeepOrientation(rollover),
         "rollover plan keeps all direct transfers orientation-compatible");
 const worker_clock_saver::ClockMasks mixedOrientation={0x06,0x01,0x00,0x00};
 require(worker_clock_saver::pickVisibleSegmentSlot(mixedOrientation,0)==7,
         "rest placement prefers a visible horizontal segment over vertical segments");
 const worker_clock_saver::ClockMasks sparse={0x01,0x00,0x08,0x00};
 require(worker_clock_saver::pickVisibleSegmentSlot(sparse,0)==0,
         "first visible segment can be selected as a rest seat");
 require(worker_clock_saver::pickVisibleSegmentSlot(sparse,1)==17,
         "random location selection can choose another visible segment");
 require(worker_clock_saver::pickVisibleSegmentSlot(
             worker_clock_saver::ClockMasks{0,0,0,0},0)==0xFF,
         "empty clock falls back to the existing smoke animation");
}
static uint16_t expectedTwilightTopColor(const tm& t) {
 const worker_clock_saver::SolarTimes solar=worker_clock_saver::solarTimes(
     50.0755,14.4378,t.tm_year+1900,t.tm_mon+1,t.tm_mday,2.0);
 const double minute=t.tm_hour*60+t.tm_min+t.tm_sec/60.0;
 const bool daytime=minute>=solar.sunriseMinute && minute<solar.sunsetMinute;
 const double dawn=worker_clock_saver::twilightWeight(
     minute,solar.sunriseMinute,60.0);
 const double dusk=worker_clock_saver::twilightWeight(
     minute,solar.sunsetMinute,60.0);
 const double weight=dawn>dusk?dawn:dusk;
 return worker_clock_saver::blendRgb565(daytime?0x3BF3:0x1106,0x18C9,weight);
}
static void solarFrame(Adafruit_ILI9341& actual, tm t, const char* name,
                       uint16_t expectedTopColor, uint32_t now,
                       bool expectUniformSky=true, int smoothColumnX=-1) {
 worker_clock_saver::reset(); reference_clock::reset();
 actual.target=nullptr; actual.fillScreen(0x1234); actual.counters();
 worker_clock_saver::setSolarLocation(50.0755,14.4378);
 worker_clock_saver::setLocalUtcOffsetSeconds(7200);
 worker_clock_saver::draw(actual,&t,true,now);
 require(actual.clears==0,"solar saver must not clear the physical display");
 require(actual.blackouts==0,"solar saver must not blank the display");
 require(actual.bitmaps==30,"solar first frame updates through bounded strips");
 require(actual.pixels[0]==expectedTopColor || !expectUniformSky,
         "uniform solar phase selects the expected sky");
 require(actual.pixels[190*320+313]==0x5AEB,
         "segment crate is placed at the right side of the scene");
 int sunMinX=320, sunMaxX=-1, sunMaxY=-1;
 for(int y=0;y<240;++y) for(int x=0;x<320;++x)
  if(actual.pixels[y*320+x]==0xFE62) {
   sunMinX=std::min(sunMinX,x); sunMaxX=std::max(sunMaxX,x);
   sunMaxY=std::max(sunMaxY,y);
  }
 if(sunMaxX>=0) {
  const worker_clock_saver::SolarTimes solar=worker_clock_saver::solarTimes(
      50.0755,14.4378,t.tm_year+1900,t.tm_mon+1,t.tm_mday,2.0);
  const int localMinute=t.tm_hour*60+t.tm_min;
  const int expectedSunX=worker_clock_saver::sunPositionMinute(localMinute,
                                           solar.sunriseMinute,
                                           solar.sunsetMinute);
  require(sunMaxY<=67,"sun stays fully above the clock digits");
  require((sunMinX+sunMaxX+1)/2==expectedSunX,
          "sun rises at the left, crosses above the digits, and sets at the right");
 }

 if(expectedTopColor==0x1106) {
  const worker_clock_saver::SolarTimes today=worker_clock_saver::solarTimes(
      50.0755,14.4378,t.tm_year+1900,t.tm_mon+1,t.tm_mday,2.0);
  const worker_clock_saver::SolarTimes tomorrow=worker_clock_saver::solarTimes(
      50.0755,14.4378,t.tm_year+1900,t.tm_mon+1,t.tm_mday+1,2.0);
  const int duration=worker_clock_saver::positiveMinuteModulo(
      tomorrow.sunriseMinute-today.sunsetMinute);
  double elapsed=fmod(t.tm_hour*60+t.tm_min-today.sunsetMinute,1440.0);
  if(elapsed<0.0) elapsed+=1440.0;
  const double progress=duration>0 ? elapsed/duration : 0.0;
  const int moonX=worker_clock_saver::moonPositionMinute(
      t.tm_hour*60+t.tm_min,today.sunsetMinute,tomorrow.sunriseMinute);
  const int moonY=worker_clock_saver::celestialArcY(progress);
  require(moonY+7<70,"moon stays fully above the clock digits");
  require(actual.pixels[moonY*320+moonX-6]==0xFFFF,
          "moon crescent is drawn at the upper night-path position");
  require(actual.pixels[(moonY-3)*320+moonX+4]==0x1106,
          "moon crescent is clipped with the current night-sky color");
 }

 if (expectUniformSky) {
  require(actual.pixels[0]==actual.pixels[86*320] &&
          actual.pixels[0]==actual.pixels[196*320],
          "uniform solar phases keep one color through the lowered horizon");
 } else {
  require(smoothColumnX>=0,"twilight test selects an unobscured sky column");
  requireSmoothSkyColumn(actual,smoothColumnX,197);
  require(actual.pixels[0]==expectedTwilightTopColor(t),
          "twilight top color blends continuously with the current phase");
  require(std::find(actual.pixels.begin(),actual.pixels.end(),0xFE62)!=
          actual.pixels.end(),"twilight sun uses warm gold");
  require(sunMaxX>=0,"twilight sun remains visible above the clock digits");
 }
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
   0x3BF3,0x98A9,0x1106,0x2146,0x4AAB,0x5B0D,0x6B8F,0xFE62,0xCE79,
   0x18C9,0xFB82};
 bool hasMortar=false;
 size_t pixelIndex=0;
 for(uint16_t color:actual.pixels) {
  if(pixelIndex/320>=197)
   require(std::find(allowed,allowed+sizeof(allowed)/sizeof(allowed[0]),color)!=
           allowed+sizeof(allowed)/sizeof(allowed[0]),
           "ground scene uses only registered palette colors");
  hasMortar=hasMortar||color==0x2146;
  ++pixelIndex;
 }
 require(hasMortar,"fine cobblestone mortar is present");
 preview(actual,name);
 std::vector<uint16_t> expected=actual.pixels;
 actual.target=&expected; actual.counters();
 worker_clock_saver::draw(actual,&t,true,now);
 require(actual.clears==0 && actual.writes==0 && actual.intermediate==0,
         "identical solar frame sends no pixels and has no intermediate colors");
}

static bool containsColor(const Adafruit_ILI9341& display, uint16_t color) {
 return std::find(display.pixels.begin(), display.pixels.end(), color) !=
        display.pixels.end();
}

static size_t countColor(const Adafruit_ILI9341& display, uint16_t color) {
 return static_cast<size_t>(std::count(
     display.pixels.begin(), display.pixels.end(), color));
}

static size_t countColorInRows(const Adafruit_ILI9341& display,
                               uint16_t color, int firstY, int lastY) {
 size_t count=0;
 for (int y=firstY; y<lastY; ++y)
  for (int x=0; x<320; ++x)
   if (display.pixels[y*320+x] == color) ++count;
 return count;
}

static int workerLeftmostWhiteX(const Adafruit_ILI9341& display) {
 int left = 320;
 for (int y=164; y<184; ++y)
  for (int x=48; x<320; ++x)
   if (display.pixels[y*320+x] == 0xFFFF) left = std::min(left,x);
 return left;
}

static void ladderPlacementTest(Adafruit_ILI9341& actual) {
 worker_clock_saver::reset();
 actual.target=nullptr; actual.fillScreen(0x1234);
 worker_clock_saver::setSolarLocation(50.0755,14.4378);
 worker_clock_saver::setLocalUtcOffsetSeconds(7200);
 tm t={}; t.tm_year=126; t.tm_mon=5; t.tm_mday=21; t.tm_yday=171;
 t.tm_isdst=1; t.tm_hour=12; t.tm_min=0;
 uint32_t now=60000;
 worker_clock_saver::draw(actual,&t,true,now);
 t.tm_min=1; now+=140;
 worker_clock_saver::draw(actual,&t,true,now);
 bool sawRight=actual.pixels[68*320+281]==0x7BEF;
 bool sawLeft=false;
 for(unsigned i=0;i<300 && !sawLeft;++i) {
  now+=140; actual.counters();
  worker_clock_saver::draw(actual,&t,true,now);
  sawRight=sawRight || actual.pixels[68*320+281]==0x7BEF;
  sawLeft=actual.pixels[68*320+236]==0x7BEF;
 }
 require(sawRight,"ladder is placed beside a right-side segment");
 if (!sawLeft) fprintf(stderr,"ladder samples left=%04X right=%04X now=%u\\n",
                        actual.pixels[68*320+236],actual.pixels[68*320+281],now);
 require(sawLeft,"ladder moves beside the left-side segment being handled");
 for (unsigned i=0;i<3;++i) {
  now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 }
 preview(actual,"preview-worker-ladder.ppm");
}

static void legacyLayoutLadderPlacementTest(Adafruit_ILI9341& actual) {
 worker_clock_saver::setSegmentAwareLaddersForTest(true);
 worker_clock_saver::reset();
 actual.target=nullptr; actual.fillScreen(0x1234);
 worker_clock_saver::setSolarLocation(1000.0,0.0);
 tm t={}; t.tm_year=126; t.tm_mon=5; t.tm_mday=21; t.tm_yday=171;
 t.tm_hour=12; t.tm_min=0;
 uint32_t now=60000;
 worker_clock_saver::draw(actual,&t,true,now);
 t.tm_min=1; now+=140;
 worker_clock_saver::draw(actual,&t,true,now);
 bool sawLeft=false;
 for(unsigned i=0;i<300 && !sawLeft;++i) {
  now+=140; actual.counters();
  worker_clock_saver::draw(actual,&t,true,now);
  sawLeft=actual.pixels[68*320+248]==0x7BEF;
 }
 require(sawLeft,
         "without solar data, a left vertical segment still gets a left-side ladder");
}

static void workerBreakTest(Adafruit_ILI9341& actual) {
 worker_clock_saver::setBreaksEnabledForTest(true);
 worker_clock_saver::reset();
 worker_clock_saver::setBreakRandomValueForTest(2);
 actual.target=nullptr; actual.fillScreen(0x1234);
 worker_clock_saver::setSolarLocation(1000.0,0.0);
 tm t={}; t.tm_year=126; t.tm_mon=5; t.tm_mday=21; t.tm_yday=171;
 t.tm_isdst=1; t.tm_hour=12; t.tm_min=0;
 uint32_t now=1000;
 worker_clock_saver::draw(actual,&t,true,now);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 now+=500000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(countColor(actual,0xCE79)>=12,
         "cigarette smoke forms clearly visible multi-pixel puffs");
 require(countColorInRows(actual,0xCE79,145,162)>=24,
         "smoke rises clearly above the worker instead of blending into its sprite");
 require(countColorInRows(actual,0xFE62,170,198)>=4,
         "cigarette ember is a visible warm-gold pixel cluster");
 std::vector<uint16_t> firstBreakFrame(actual.pixels.begin(),actual.pixels.end());
 preview(actual,"preview-worker-break-0.ppm");
 now+=350; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(countColor(actual,0xCE79)>=12,
         "smoke remains visible during the next pause frame");
 require(actual.pixels!=firstBreakFrame,"smoke plume drifts during the pause");
 preview(actual,"preview-worker-break-1.ppm");
 now+=19649; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(containsColor(actual,0xCE79),
         "cigarette break remains visible just before twenty seconds");
 now+=1; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(!containsColor(actual,0xCE79),"cigarette break ends at twenty seconds");
 preview(actual,"preview-worker-after-break.ppm");
}

static void workerRestActivityTest(Adafruit_ILI9341& actual) {
 worker_clock_saver::setBreaksEnabledForTest(true);
 worker_clock_saver::setSolarLocation(1000.0,0.0);
 tm t={}; t.tm_year=126; t.tm_yday=171; t.tm_hour=12; t.tm_min=0;
 uint32_t now=1000;

 // Sleep has no wall-clock timeout; only a minute change should wake the worker.
 worker_clock_saver::reset();
 worker_clock_saver::setBreakRandomValueForTest(0);
 actual.target=nullptr; actual.fillScreen(0x1234);
 worker_clock_saver::draw(actual,&t,true,now);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 now=500000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest() &&
         worker_clock_saver::workerBreakActivityForTest()==
             static_cast<uint8_t>(worker_clock_saver::WorkerBreakActivity::kSleep),
         "random break choice can start sleeping");
 require(containsColor(actual,0xCE79),"sleep draws its small Zzz marker");
 require(countColorInRows(actual,0xCE79,170,184)>0,
         "sleeping worker lies on the ground below the clock segments");
 std::vector<uint16_t> sleepFrame(actual.pixels.begin(),actual.pixels.end());
 preview(actual,"preview-worker-sleep.ppm");
 now+=120000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest() &&
         containsColor(actual,0xCE79),
         "sleep remains active without a timer while the displayed minute is unchanged");
 require(countColorInRows(actual,0xCE79,170,184)>0,
         "sleep remains on the ground beyond the former thirty-second timeout");
 require(actual.clears==0 && actual.blackouts==0 && actual.intermediate==0,
         "sleep frames update without clearing, blanking, or intermediate colors");

 // Sitting keeps the worker on a segment and animates the hanging legs.
 worker_clock_saver::reset();
 worker_clock_saver::setBreakRandomValueForTest(6);
 actual.target=nullptr; actual.fillScreen(0x1234);
 now=1000; worker_clock_saver::draw(actual,&t,true,now);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 now=500000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest() &&
         worker_clock_saver::workerBreakActivityForTest()==
             static_cast<uint8_t>(worker_clock_saver::WorkerBreakActivity::kSit),
         "random break choice can start sitting");
 std::vector<uint16_t> sitFrame(actual.pixels.begin(),actual.pixels.end());
 preview(actual,"preview-worker-sit-0.ppm");
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(actual.pixels!=sitFrame,"sitting legs swing between frames");
 require(actual.clears==0 && actual.blackouts==0 && actual.intermediate==0,
         "sitting frames update without flicker or intermediate colors");
 preview(actual,"preview-worker-sit-1.ppm");
 now+=19859; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest(),
         "sitting remains active just before twenty seconds");
 now+=1; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(!worker_clock_saver::workerBreakActiveForTest(),
         "sitting ends at twenty seconds");

 // A sit selection must not land on vertical-only digits.
 worker_clock_saver::reset();
 worker_clock_saver::setBreakRandomValueForTest(6);
 actual.target=nullptr; actual.fillScreen(0x1234);
 t.tm_hour=11; t.tm_min=11; now=1000;
 worker_clock_saver::draw(actual,&t,true,now);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 now=500000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest() &&
         worker_clock_saver::workerBreakActivityForTest()==
             static_cast<uint8_t>(worker_clock_saver::WorkerBreakActivity::kSmoke),
         "sitting falls back to the existing smoke break when no horizontal segment is lit");

 // The next minute cancels sleep before any further rest frame is drawn.
 worker_clock_saver::reset();
 worker_clock_saver::setBreakRandomValueForTest(0);
 actual.target=nullptr; actual.fillScreen(0x1234);
 now=1000; t.tm_hour=12; t.tm_min=0; worker_clock_saver::draw(actual,&t,true,now);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 now=500000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest(),"sleep starts before minute boundary");
 now+=5000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest(),"sleep remains active before minute boundary");
 const float xBeforeWake=worker_clock_saver::workerXForTest();
 t.tm_min=1; now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(!worker_clock_saver::workerBreakActiveForTest(),
         "minute change cancels sleep on its first render tick");
 require(worker_clock_saver::workerSegmentTransitionActiveForTest(),
         "minute change queues segment work without a rest delay");
 require(worker_clock_saver::workerYForTest()==164.0f,
         "worker stands on the floor when the minute changes");
 require(!containsColor(actual,0xCE79),"Zzz disappears on the wake frame");
 const float xAfterWake=worker_clock_saver::workerXForTest();
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(xAfterWake!=xBeforeWake && worker_clock_saver::workerXForTest()!=xAfterWake,
         "worker stands immediately and moves toward the new minute next frame");
 require(actual.clears==0 && actual.blackouts==0 && actual.intermediate==0,
         "wake and transition frames remain flicker-free");
 preview(actual,"preview-worker-wake.ppm");

 // Waking from the segment also clears the old pose before moving to work.
 worker_clock_saver::reset();
 worker_clock_saver::setBreakRandomValueForTest(6);
 actual.target=nullptr; actual.fillScreen(0x1234);
 t.tm_hour=12; t.tm_min=0; now=1000;
 worker_clock_saver::draw(actual,&t,true,now);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 now=500000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest() &&
         worker_clock_saver::workerBreakActivityForTest()==
             static_cast<uint8_t>(worker_clock_saver::WorkerBreakActivity::kSit),
         "sitting break is active before the minute changes");
 t.tm_min=1; now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(!worker_clock_saver::workerBreakActiveForTest() &&
         worker_clock_saver::workerSegmentTransitionActiveForTest() &&
         worker_clock_saver::workerYForTest()==164.0f,
         "minute change wakes the seated worker and starts segment work immediately");
 require(!containsColor(actual,0xCE79) && actual.clears==0 &&
         actual.blackouts==0 && actual.intermediate==0,
         "waking from a segment leaves no rest pixels or flicker");
 preview(actual,"preview-worker-sit-wake.ppm");

 // Smoking also ends on a minute-driven segment change, before its timer.
 worker_clock_saver::reset();
 worker_clock_saver::setBreakRandomValueForTest(2);
 actual.target=nullptr; actual.fillScreen(0x1234);
 t.tm_hour=12; t.tm_min=0; now=1000;
 worker_clock_saver::draw(actual,&t,true,now);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 now=500000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest() &&
         worker_clock_saver::workerBreakActivityForTest()==
             static_cast<uint8_t>(worker_clock_saver::WorkerBreakActivity::kSmoke),
         "smoking break starts before the minute changes");
 now+=5000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(worker_clock_saver::workerBreakActiveForTest(),
         "smoking remains active before its twenty-second timer");
 t.tm_min=1; now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 require(!worker_clock_saver::workerBreakActiveForTest() &&
         worker_clock_saver::workerSegmentTransitionActiveForTest() &&
         worker_clock_saver::workerYForTest()==164.0f,
         "minute change interrupts smoking and starts segment work immediately");
 require(!containsColor(actual,0xCE79),
         "minute change clears the smoke pose before moving the worker");
}

static std::vector<uint16_t> workerImageAfterIntervals(
    Adafruit_ILI9341& actual, uint32_t intervalMs, unsigned intervalCount) {
 worker_clock_saver::reset();
 worker_clock_saver::setSolarLocation(0.0,181.0);
 actual.target=nullptr; actual.fillScreen(0x1234);
 tm t={}; t.tm_year=126; t.tm_yday=171; t.tm_hour=12; t.tm_min=0;
 uint32_t now=1000;
 worker_clock_saver::draw(actual,&t,true,now);
 for (unsigned i=0;i<intervalCount;++i) {
  now+=intervalMs; actual.counters();
  worker_clock_saver::draw(actual,&t,true,now);
 }
 return std::vector<uint16_t>(actual.pixels.begin(),actual.pixels.end());
}

static void workerElapsedTimeInvariantTest(Adafruit_ILI9341& actual) {
 worker_clock_saver::setTaskAwareMotionForTest(true);
 const std::vector<uint16_t> regularFrames=
     workerImageAfterIntervals(actual,140,2);
 const std::vector<uint16_t> oneMissedFrame=
     workerImageAfterIntervals(actual,280,1);
 require(regularFrames==oneMissedFrame,
         "same elapsed time must produce the same worker position after a missed frame");
}

static void taskAwareWorkerMotionTest(Adafruit_ILI9341& actual) {
 worker_clock_saver::setTaskAwareMotionForTest(true);
 worker_clock_saver::setBreaksEnabledForTest(false);
 worker_clock_saver::setSolarLocation(1000.0,0.0);
 tm t={}; t.tm_year=126; t.tm_yday=171; t.tm_hour=12; t.tm_min=0;
 uint32_t now=1000;
 worker_clock_saver::reset();
 actual.target=nullptr; actual.fillScreen(0x1234);
 worker_clock_saver::draw(actual,&t,true,now);
 const int walkStart=workerLeftmostWhiteX(actual);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 const int normalWalkDelta=workerLeftmostWhiteX(actual)-walkStart;
 preview(actual,"preview-worker-normal-walk.ppm");
 require(normalWalkDelta>=0 && normalWalkDelta<=9,
         "ordinary patrol uses a slow normal-walking pace");

 worker_clock_saver::reset(); actual.target=nullptr; actual.fillScreen(0x1234);
 now=1000; t.tm_min=0;
 worker_clock_saver::draw(actual,&t,true,now);
 now+=2000; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 t.tm_min=1; now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 const int taskStart=workerLeftmostWhiteX(actual);
 now+=140; actual.counters(); worker_clock_saver::draw(actual,&t,true,now);
 const int taskEnd=workerLeftmostWhiteX(actual);
 preview(actual,"preview-worker-segment-run.ppm");
 require(taskStart-taskEnd>=12 || taskEnd-taskStart>=12,
         "segment-change travel keeps a fast running pace");
}
#endif
int main() {
 Adafruit_ILI9341 actual, expected;
#if !defined(TEST_LEGACY_BASELINE)
 worker_clock_saver::setBreaksEnabledForTest(false);
 worker_clock_saver::setSegmentAwareLaddersForTest(false);
 worker_clock_saver::setTaskAwareMotionForTest(false);
 worker_clock_saver::setDirectTransfersEnabledForTest(false);
#endif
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
 segmentTransferPlannerTest();
 #if defined(_WIN32)
 _putenv_s("TZ","CET-1CEST,M3.5.0/2,M10.5.0/3"); _tzset();
 #endif
 tm sky={}; sky.tm_year=126; sky.tm_mon=5; sky.tm_mday=21; sky.tm_yday=171;
 sky.tm_isdst=1; sky.tm_hour=4; sky.tm_min=30;
 solarFrame(actual,sky,"preview-sky-dawn.ppm",0x18C9,50000,false,0);
 sky.tm_hour=12; sky.tm_min=0;
 solarFrame(actual,sky,"preview-sky-noon.ppm",0x3BF3,50140);
 sky.tm_hour=21; sky.tm_min=30;
 solarFrame(actual,sky,"preview-sky-dusk.ppm",0x18C9,50280,false,0);
 sky.tm_hour=0; sky.tm_mday=22; sky.tm_yday=172; sky.tm_min=30;
 solarFrame(actual,sky,"preview-sky-night.ppm",0x1106,50420);
 ladderPlacementTest(actual);
 workerBreakTest(actual);
 workerRestActivityTest(actual);
 legacyLayoutLadderPlacementTest(actual);
 taskAwareWorkerMotionTest(actual);
 workerElapsedTimeInvariantTest(actual);
 #endif
 printf("PASS: %u differential frames; zero physical clears/intermediate-color writes; max steady bitmaps=%u, max steady pixel writes=%u, total steady pixel writes=%llu\n",frames,maxBitmaps,maxWrites,totalWrites);
}
