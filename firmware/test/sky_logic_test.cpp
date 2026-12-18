#include "../src/sky_logic.h"
#include <assert.h>
#include <math.h>
int main() {
  using namespace worker_clock_saver;
  SolarTimes s = solarTimes(50.0755, 14.4378, 2026, 6, 21, 2.0);
  assert(s.valid && s.sunriseMinute < s.sunsetMinute);
  assert(s.sunriseMinute > 240 && s.sunriseMinute < 360);
  assert(s.sunsetMinute > 1200 && s.sunsetMinute < 1320);
  assert(sunPositionMinute(0, s.sunriseMinute, s.sunsetMinute) == 12);
  assert(sunPositionMinute(s.sunriseMinute, s.sunriseMinute, s.sunsetMinute) == 12);
  assert(sunPositionMinute(s.sunsetMinute, s.sunriseMinute, s.sunsetMinute) == 308);
  assert(sunPositionMinute(1439, s.sunriseMinute, s.sunsetMinute) == 308);
  SolarTimes polar = solarTimes(89.0, 0, 2026, 6, 21, 0);
  assert(!polar.valid);

  SolarTimes winter = solarTimes(50.0755, 14.4378, 2026, 12, 21, 1.0);
  assert(winter.valid);
  assert(winter.sunriseMinute > 450 && winter.sunriseMinute < 570);
  assert(winter.sunsetMinute > 900 && winter.sunsetMinute < 1050);

  SolarTimes newYork = solarTimes(40.7128, -74.0060, 2026, 6, 21, -4.0);
  assert(newYork.valid);
  assert(newYork.sunriseMinute > 270 && newYork.sunriseMinute < 420);
  assert(newYork.sunsetMinute > 1110 && newYork.sunsetMinute < 1260);

  int previousSun = -1;
  for (int minute = s.sunriseMinute; minute <= s.sunsetMinute; minute += 30) {
    const int x = sunPositionMinute(minute, s.sunriseMinute, s.sunsetMinute);
    assert(x >= previousSun && x >= 12 && x <= 308);
    previousSun = x;
  }
  assert(moonPositionMinute(s.sunsetMinute, s.sunsetMinute, (s.sunriseMinute + 1440) % 1440) == 12);
  assert(moonPositionMinute((s.sunsetMinute + ((s.sunriseMinute + 1440 - s.sunsetMinute) % 1440) / 2) % 1440,
                            s.sunsetMinute, (s.sunriseMinute + 1440) % 1440) == 160);
  assert(moonPositionMinute((s.sunriseMinute + 1440) % 1440,
                            s.sunsetMinute, (s.sunriseMinute + 1440) % 1440) == 308);

  assert(celestialArcY(0.0) == 58);
  assert(celestialArcY(0.5) == 18);
  assert(celestialArcY(1.0) == 58);
  for (int step = 0; step <= 100; ++step) {
    const int y = celestialArcY(step / 100.0);
    assert(y >= 18 && y <= 58);
    assert(y + 10 < 70);
  }

  assert(smoothStep01(0.0) == 0.0);
  assert(smoothStep01(1.0) == 1.0);
  assert(fabs(smoothStep01(0.5) - 0.5) < 1e-12);
  assert(twilightWeight(300.0, 360, 60.0) == 0.0);
  assert(fabs(twilightWeight(330.0, 360, 60.0) - 0.5) < 1e-12);
  assert(twilightWeight(360.0, 360, 60.0) == 1.0);
  assert(fabs(twilightWeight(390.0, 360, 60.0) - 0.5) < 1e-12);
  assert(twilightWeight(420.0, 360, 60.0) == 0.0);
  assert(blendRgb565(0x0000, 0xFFFF, 0.0) == 0x0000);
  assert(blendRgb565(0x0000, 0xFFFF, 1.0) == 0xFFFF);
  assert(blendRgb565(0x0000, 0xFFFF, 0.5) == 0x8410);
}
