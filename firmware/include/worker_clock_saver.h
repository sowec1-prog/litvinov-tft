#pragma once

#include <Adafruit_ILI9341.h>
#include <stdint.h>
#include <time.h>

namespace worker_clock_saver {

constexpr uint32_t kFrameIntervalMs = 140;

void reset();
void setSolarLocation(double latitude, double longitude);
void setLocalUtcOffsetSeconds(int32_t offsetSeconds);
void draw(Adafruit_ILI9341& display, const struct tm* localTime, bool timeValid,
          uint32_t nowMs);

}  // namespace worker_clock_saver
