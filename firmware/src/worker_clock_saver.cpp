#include "worker_clock_saver.h"

#include <pgmspace.h>
#include <string.h>
#include "worker_clock_frames.h"
#include "worker_clock_saver_logic.h"

namespace worker_clock_saver {
namespace {

constexpr uint8_t kDigitCount = 4;
constexpr uint8_t kSegmentsPerDigit = 7;
constexpr uint8_t kBuildSlotCount = kDigitCount * kSegmentsPerDigit;
constexpr uint8_t kWorkerDisplayWidth = 20;
constexpr uint8_t kWorkerDisplayHeight = 20;
constexpr uint8_t kDigitWidth = 38;
constexpr int16_t kDigitTopY = 58;
constexpr float kWorkerGroundY = 164.0f;
constexpr float kWorkerMinX = 48.0f;
constexpr float kWorkerMaxX = 297.0f;
constexpr float kWorkerSpeedPxPerSecond = 120.0f;
constexpr uint8_t kHammerCyclesPerSegment = 1;
constexpr int16_t kCrateX = 4;
constexpr int16_t kCrateTopY = 164;
constexpr int16_t kCrateWidth = 42;
constexpr int16_t kCrateHeight = 20;
constexpr float kCrateWorkerX = 48.0f;
constexpr uint8_t kCrateInitialInventory = 20;
constexpr uint8_t kCrateCapacity = 40;
constexpr uint8_t kCrateColumns = 6;
constexpr uint8_t kCrateVisibleSlots = 24;
constexpr uint32_t kCrateActionDurationMs = 560;
constexpr uint32_t kWorkDurationMs =
    WORKER_WORK_FRAME_COUNT * WORKER_FRAME_MS * kHammerCyclesPerSegment;
constexpr uint16_t kBackground = ILI9341_BLACK;
constexpr uint16_t kSegmentColor = ILI9341_WHITE;
constexpr uint16_t kLadderColor = ILI9341_DARKGREY;
constexpr uint16_t kCrateColor = 0x5AEB;
constexpr uint16_t kAccentColor = 0xC800;
constexpr uint8_t kDigitX[kDigitCount] = {31, 82, 202, 253};
constexpr bool kLadderOnLeft[kDigitCount] = {false, false, true, false};
constexpr int16_t kSegmentRects[kSegmentsPerDigit][4] = {
    {7, 0, 24, 6}, {33, 8, 5, 39}, {33, 57, 5, 39}, {7, 98, 24, 6},
    {0, 57, 5, 39}, {0, 8, 5, 39}, {7, 49, 24, 6}};

static_assert(WORKER_FRAME_WIDTH == 32 && WORKER_FRAME_HEIGHT == 32,
              "Worker source frames must remain 32x32");
static_assert(kWorkerDisplayWidth == 20 && kWorkerDisplayHeight == 20,
              "Keep the worker at the approved 20x20 logical size");
static_assert(kDigitTopY + 104 < kWorkerGroundY + kWorkerDisplayHeight,
              "Clock digits must fit above the worker floor");

using TaskPhase = TransferPhase;

uint32_t gMinuteKey = 0;
uint32_t gLastMotionAt = 0;
uint32_t gWorkStartedAt = 0;
bool gHasMinuteKey = false;
bool gWorkerWorking = false;
float gWorkerX = kWorkerMinX;
float gWorkerY = kWorkerGroundY;
int8_t gWorkerDirection = 1;
bool gWorkerAtLadder = false;
bool gWorkerFacingLeft = false;
int8_t gWorkerLadderDigit = -1;
uint8_t gVisibleMasks[kDigitCount] = {0, 0, 0, 0};
uint8_t gTargetMasks[kDigitCount] = {0, 0, 0, 0};
uint8_t gChangeSlots[kBuildSlotCount] = {};
uint8_t gChangeCount = 0;
uint8_t gChangeIndex = 0;
TaskPhase gTaskPhase = TaskPhase::kIdle;
bool gCarryingSegment = false;
uint8_t gCarriedSegment = 0;
uint8_t gCrateInventory = kCrateInitialInventory;

int16_t segmentCenterX(uint8_t slot) {
  const uint8_t digit = slot / kSegmentsPerDigit;
  const uint8_t segment = slot % kSegmentsPerDigit;
  const int16_t x = kDigitX[digit];
  switch (segment) {
    case 0:
    case 3:
    case 6: return x + 19;
    case 1:
    case 2: return x + 35;
    case 4:
    case 5: return x + 2;
    default: return x + 19;
  }
}

int16_t workerLadderX(uint8_t digit) {
  return kLadderOnLeft[digit]
      ? kDigitX[digit] - 5
      : kDigitX[digit] + kDigitWidth + 2;
}

int16_t workerLeftForSlot(uint8_t slot) {
  const uint8_t digit = slot / kSegmentsPerDigit;
  const uint8_t segment = slot % kSegmentsPerDigit;
  if (segment == 3) return segmentCenterX(slot) - kWorkerDisplayWidth / 2;
  if (kLadderOnLeft[digit]) {
    return workerLadderX(digit) - kWorkerDisplayWidth - 2;
  }
  return digit == 3 ? workerLadderX(digit) + 4 : workerLadderX(digit) - 12;
}

int16_t workerTopForSlot(uint8_t slot) {
  const uint8_t segment = slot % kSegmentsPerDigit;
  const int16_t* rect = kSegmentRects[segment];
  const int16_t centerY = kDigitTopY + rect[1] + rect[3] / 2;
  const int16_t targetY = centerY - 5;
  return targetY < kDigitTopY - 2 ? kDigitTopY - 2 : targetY;
}

void beginTransition(const uint8_t targetMasks[kDigitCount], uint32_t minuteKey,
                     uint32_t nowMs) {
  gMinuteKey = minuteKey;
  gHasMinuteKey = true;
  gChangeCount = 0;
  gChangeIndex = 0;
  gWorkerWorking = false;
  gTaskPhase = TaskPhase::kIdle;
  if (gCarryingSegment && gCrateInventory < kCrateCapacity) ++gCrateInventory;
  gCarryingSegment = false;
  gLastMotionAt = nowMs;

  for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
    gTargetMasks[digit] = targetMasks[digit];
  }
  for (uint8_t pass = 0; pass < 2; ++pass) {
    for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
      for (uint8_t segment = 0; segment < kSegmentsPerDigit; ++segment) {
        const bool changed = pass == 0
            ? segmentNeedsRemoval(gVisibleMasks[digit], gTargetMasks[digit], segment)
            : segmentNeedsAddition(gVisibleMasks[digit], gTargetMasks[digit], segment);
        if (changed) {
          gChangeSlots[gChangeCount++] = digit * kSegmentsPerDigit + segment;
        }
      }
    }
  }
}

float moveToward(float current, float target, float step) {
  if (current < target) return target - current <= step ? target : current + step;
  if (current > target) return current - target <= step ? target : current - step;
  return target;
}

void patrolWorker(uint32_t deltaMs) {
  const float step = kWorkerSpeedPxPerSecond * deltaMs / 1000.0f;
  gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
  if (gWorkerX >= kWorkerMaxX && gWorkerDirection > 0) gWorkerDirection = -1;
  if (gWorkerX <= kWorkerMinX && gWorkerDirection < 0) gWorkerDirection = 1;
  gWorkerX += gWorkerDirection * step;
  if (gWorkerX >= kWorkerMaxX) {
    gWorkerX = kWorkerMaxX;
    gWorkerDirection = -1;
  } else if (gWorkerX <= kWorkerMinX) {
    gWorkerX = kWorkerMinX;
    gWorkerDirection = 1;
  }
  gWorkerFacingLeft = gWorkerDirection < 0;
}

void completeCurrentTask(TaskPhase nextPhase) {
  ++gChangeIndex;
  gWorkerWorking = false;
  gTaskPhase = nextPhase;
}

void finishCurrentSegment() {
  const uint8_t slot = gChangeSlots[gChangeIndex];
  const uint8_t digit = slot / kSegmentsPerDigit;
  const uint8_t segment = slot % kSegmentsPerDigit;
  const uint8_t bit = 1U << segment;
  const bool segmentTurnsOn = segmentTargetIsOn(gTargetMasks[digit], segment);
  gTaskPhase = afterSegmentWork(segmentTurnsOn);
  if (segmentTurnsOn) {
    gVisibleMasks[digit] |= bit;
    gCarryingSegment = false;
    completeCurrentTask(gTaskPhase);
  } else {
    gVisibleMasks[digit] &= static_cast<uint8_t>(~bit);
    gCarryingSegment = true;
    gCarriedSegment = segment;
    gWorkerWorking = false;
  }
}

void startSegmentWork(uint32_t nowMs) {
  gTaskPhase = TaskPhase::kWorkAtSegment;
  gWorkerWorking = true;
  gWorkStartedAt = nowMs;
}

void moveToCrate(float step, uint32_t nowMs, TaskPhase arrivalPhase) {
  if (gWorkerAtLadder) {
    gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
    if (gWorkerY == kWorkerGroundY) {
      gWorkerAtLadder = false;
      gWorkerFacingLeft = false;
      gWorkerLadderDigit = -1;
    }
    return;
  }

  gWorkerLadderDigit = -1;
  gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
  if (gWorkerY != kWorkerGroundY) return;
  gWorkerFacingLeft = gWorkerX > kCrateWorkerX;
  gWorkerX = moveToward(gWorkerX, kCrateWorkerX, step);
  if (gWorkerX == kCrateWorkerX) {
    gWorkerFacingLeft = true;
    gTaskPhase = arrivalPhase;
    gWorkerWorking = true;
    gWorkStartedAt = nowMs;
  }
}

void advanceWorker(uint32_t nowMs) {
  if (gLastMotionAt == 0) gLastMotionAt = nowMs;
  uint32_t deltaMs = nowMs - gLastMotionAt;
  gLastMotionAt = nowMs;
  if (deltaMs > 100) deltaMs = 100;
  const float step = kWorkerSpeedPxPerSecond * deltaMs / 1000.0f;

  if (gChangeIndex >= gChangeCount) {
    gTaskPhase = TaskPhase::kIdle;
    gWorkerWorking = false;
    if (gWorkerAtLadder) {
      gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
      if (gWorkerY == kWorkerGroundY) {
        gWorkerAtLadder = false;
        gWorkerFacingLeft = false;
        gWorkerLadderDigit = -1;
        if (gWorkerX >= kWorkerMaxX) gWorkerDirection = -1;
      }
      return;
    }
    gWorkerLadderDigit = -1;
    patrolWorker(deltaMs);
    return;
  }

  if (gTaskPhase == TaskPhase::kIdle) {
    const uint8_t slot = gChangeSlots[gChangeIndex];
    const uint8_t digit = slot / kSegmentsPerDigit;
    const uint8_t segment = slot % kSegmentsPerDigit;
    gTaskPhase = startSegmentTransfer(segmentTargetIsOn(gTargetMasks[digit], segment));
  }

  if (gWorkerWorking) {
    const uint32_t duration = gTaskPhase == TaskPhase::kWorkAtSegment
        ? kWorkDurationMs : kCrateActionDurationMs;
    if (nowMs - gWorkStartedAt < duration) return;

    if (gTaskPhase == TaskPhase::kWorkAtSegment) {
      finishCurrentSegment();
    } else if (gTaskPhase == TaskPhase::kPickupAtCrate) {
      if (gCrateInventory > 0) --gCrateInventory;
      gCarryingSegment = true;
      gCarriedSegment = gChangeSlots[gChangeIndex] % kSegmentsPerDigit;
      gWorkerWorking = false;
      gTaskPhase = afterCratePickup();
    } else if (gTaskPhase == TaskPhase::kDropAtCrate) {
      if (gCrateInventory < kCrateCapacity) ++gCrateInventory;
      gCarryingSegment = false;
      completeCurrentTask(afterCrateDropoff());
    }
    return;
  }

  if (gTaskPhase == TaskPhase::kToCrateForPickup) {
    moveToCrate(step, nowMs, TaskPhase::kPickupAtCrate);
    return;
  }
  if (gTaskPhase == TaskPhase::kReturnToCrate) {
    moveToCrate(step, nowMs, TaskPhase::kDropAtCrate);
    return;
  }

  const uint8_t slot = gChangeSlots[gChangeIndex];
  const uint8_t digit = slot / kSegmentsPerDigit;
  const uint8_t segment = slot % kSegmentsPerDigit;
  const bool needsLadder = segment != 3;
  const int16_t targetX = workerLeftForSlot(slot);
  const int16_t targetY = workerTopForSlot(slot);

  if (gWorkerAtLadder && (!needsLadder || digit != gWorkerLadderDigit)) {
    gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
    if (gWorkerY == kWorkerGroundY) {
      gWorkerAtLadder = false;
      gWorkerFacingLeft = false;
      gWorkerLadderDigit = -1;
      if (gWorkerX >= kWorkerMaxX) gWorkerDirection = -1;
    }
    return;
  }

  if (needsLadder) {
    gWorkerLadderDigit = digit;
    if (!gWorkerAtLadder) {
      gWorkerFacingLeft = targetX < gWorkerX;
      gWorkerX = moveToward(gWorkerX, targetX, step);
      if (gWorkerX == targetX) {
        gWorkerAtLadder = true;
        gWorkerFacingLeft = !kLadderOnLeft[digit];
      }
      return;
    }
    gWorkerFacingLeft = !kLadderOnLeft[digit];
    gWorkerY = moveToward(gWorkerY, targetY, step);
    if (gWorkerY == targetY) startSegmentWork(nowMs);
    return;
  }

  gWorkerLadderDigit = -1;
  gWorkerFacingLeft = targetX < gWorkerX;
  gWorkerX = moveToward(gWorkerX, targetX, step);
  gWorkerY = moveToward(gWorkerY, targetY, step);
  if (gWorkerX == targetX && gWorkerY == targetY) startSegmentWork(nowMs);
}

void drawSegment(Adafruit_GFX& display, int16_t x, uint8_t segment) {
  const int16_t* rect = kSegmentRects[segment];
  display.fillRect(x + rect[0], kDigitTopY + rect[1], rect[2], rect[3], kSegmentColor);
}

void drawSevenSegmentDigit(Adafruit_GFX& display, uint8_t digit, uint8_t mask) {
  const int16_t x = kDigitX[digit];
  for (uint8_t segment = 0; segment < kSegmentsPerDigit; ++segment) {
    if (mask & (1U << segment)) drawSegment(display, x, segment);
  }
}

void drawSegmentCrate(Adafruit_GFX& display) {
  display.fillRect(kCrateX, kCrateTopY, kCrateWidth, kCrateHeight, kCrateColor);
  display.drawRect(kCrateX, kCrateTopY, kCrateWidth, kCrateHeight, kAccentColor);
  display.drawFastHLine(kCrateX + 1, kCrateTopY + 1, kCrateWidth - 2, kAccentColor);
  for (uint8_t item = 0; item < gCrateInventory && item < kCrateVisibleSlots; ++item) {
    const int16_t x = kCrateX + 2 + (item % kCrateColumns) * 6;
    const int16_t y = kCrateTopY + 3 + (item / kCrateColumns) * 4;
    if ((item & 1U) == 0) {
      display.fillRect(x, y, 4, 2, kSegmentColor);
    } else {
      display.fillRect(x + 1, y - 1, 2, 4, kSegmentColor);
    }
  }
}

void drawCarriedSegment(Adafruit_GFX& display, int16_t x, int16_t y) {
  if (!gCarryingSegment) return;
  if (gCarriedSegment == 0 || gCarriedSegment == 3 || gCarriedSegment == 6) {
    const int16_t itemX = gWorkerFacingLeft ? x - 2 : x + kWorkerDisplayWidth - 6;
    const int16_t itemY = y + 6;
    display.fillRect(itemX, itemY, 8, 3, kSegmentColor);
    display.drawRect(itemX, itemY, 8, 3, kAccentColor);
  } else {
    const int16_t itemX = gWorkerFacingLeft ? x - 3 : x + kWorkerDisplayWidth - 3;
    const int16_t itemY = y + 4;
    display.fillRect(itemX, itemY, 3, 8, kSegmentColor);
    display.drawRect(itemX, itemY, 3, 8, kAccentColor);
  }
}

void drawWorkerLadder(Adafruit_GFX& display, uint8_t digit) {
  const int16_t x = workerLadderX(digit);
  const int16_t top = kDigitTopY - 2;
  const int16_t bottom = static_cast<int16_t>(kWorkerGroundY + kWorkerDisplayHeight);
  display.drawFastVLine(x, top, bottom - top, kLadderColor);
  display.drawFastVLine(x + 3, top, bottom - top, kLadderColor);
  for (int16_t y = top + 8; y < bottom; y += 14) {
    display.drawFastHLine(x, y, 4, kLadderColor);
  }
}

void drawWorkerScaled(Adafruit_GFX& display, int16_t x, int16_t y, uint8_t frame,
                      bool mirrorHorizontally) {
  constexpr uint8_t sourceBytesPerRow = (WORKER_FRAME_WIDTH + 7) / 8;
  for (uint8_t dy = 0; dy < kWorkerDisplayHeight; ++dy) {
    const uint8_t sy = (dy * WORKER_FRAME_HEIGHT) / kWorkerDisplayHeight;
    for (uint8_t dx = 0; dx < kWorkerDisplayWidth; ++dx) {
      const uint8_t displayX = mirrorHorizontally ? kWorkerDisplayWidth - 1 - dx : dx;
      const uint8_t sx = (displayX * WORKER_FRAME_WIDTH) / kWorkerDisplayWidth;
      const uint8_t packed = pgm_read_byte(&workerFrames[frame][sy * sourceBytesPerRow + sx / 8]);
      if (packed & (0x80U >> (sx & 7))) {
        display.drawPixel(x + dx, y + dy, kSegmentColor);
      }
    }
  }
}

void prepareInitialTime(const uint8_t targetMasks[kDigitCount], uint32_t minuteKey,
                        uint32_t nowMs) {
  gMinuteKey = minuteKey;
  gHasMinuteKey = true;
  gChangeCount = 0;
  gChangeIndex = 0;
  gWorkerWorking = false;
  gTaskPhase = TaskPhase::kIdle;
  gCarryingSegment = false;
  gLastMotionAt = nowMs;
  for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
    gVisibleMasks[digit] = targetMasks[digit];
    gTargetMasks[digit] = targetMasks[digit];
  }
}

void updateTime(const struct tm& localTime, uint32_t nowMs) {
  const ClockMasks masks = masksForTime(static_cast<uint8_t>(localTime.tm_hour),
                                        static_cast<uint8_t>(localTime.tm_min));
  const uint8_t targetMasks[kDigitCount] = {
      masks.digit0, masks.digit1, masks.digit2, masks.digit3};
  const uint32_t dayKey = static_cast<uint32_t>(localTime.tm_year) * 366U +
                          static_cast<uint32_t>(localTime.tm_yday);
  const uint32_t minuteKey = dayKey * 1440U +
                             static_cast<uint32_t>(localTime.tm_hour) * 60U +
                             static_cast<uint32_t>(localTime.tm_min);

  if (!gHasMinuteKey) prepareInitialTime(targetMasks, minuteKey, nowMs);
  else if (minuteKey != gMinuteKey) beginTransition(targetMasks, minuteKey, nowMs);
}

// Fixed storage instead of two 153,600-byte RGB565 framebuffers: 38,400
// bytes of lossless palette history + one 5,120-byte RGB565 strip. No heap,
// PSRAM dependency, allocation failure, or large task-stack allocation.
constexpr int16_t kCanvasWidth = 320;
constexpr int16_t kCanvasHeight = 240;
constexpr int16_t kStripHeight = 8;
constexpr uint16_t kPalette[] = {
    kBackground, kSegmentColor, kLadderColor, kCrateColor, kAccentColor};
uint8_t gPreviousPixels[kCanvasWidth * kCanvasHeight / 2] = {};
bool gFrameValid = false;
Adafruit_ILI9341* gFrameDisplay = nullptr;

// Coordinates remain those of the full scene; drawing is clipped to the
// current strip. All primitives/text still use the real Adafruit_GFX code.
class StripCanvas : public Adafruit_GFX {
 public:
  StripCanvas() : Adafruit_GFX(kCanvasWidth, kCanvasHeight) {}
  int16_t top = 0;
  uint16_t pixels[kCanvasWidth * kStripHeight] = {};

  void drawPixel(int16_t x, int16_t y, uint16_t color) override {
    if (x >= 0 && x < kCanvasWidth && y >= top && y < top + kStripHeight)
      pixels[(y - top) * kCanvasWidth + x] = color;
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                uint16_t color) override {
    int16_t right = x + w;
    int16_t bottom = y + h;
    if (x < 0) x = 0;
    if (y < top) y = top;
    if (right > kCanvasWidth) right = kCanvasWidth;
    if (bottom > top + kStripHeight) bottom = top + kStripHeight;
    for (int16_t row = y; row < bottom; ++row)
      for (int16_t col = x; col < right; ++col)
        pixels[(row - top) * kCanvasWidth + col] = color;
  }
};
StripCanvas gCanvas;

uint8_t paletteIndex(uint16_t color) {
  // Keep the palette in sync with the scene colors above. No quantization.
  for (uint8_t i = 0; i < sizeof(kPalette) / sizeof(kPalette[0]); ++i)
    if (kPalette[i] == color) return i;
  return 0;
}

void drawScene(Adafruit_GFX& display, const struct tm* localTime, bool timeValid,
               uint32_t nowMs);

void presentFrame(Adafruit_ILI9341& display, const struct tm* localTime,
                  bool timeValid, uint32_t nowMs) {
  const bool force = !gFrameValid || gFrameDisplay != &display;
  for (int16_t top = 0; top < kCanvasHeight; top += kStripHeight) {
    gCanvas.top = top;
    drawScene(gCanvas, localTime, timeValid, nowMs);
    int16_t left = kCanvasWidth;
    int16_t right = -1;
    for (int16_t y = 0; y < kStripHeight; ++y) {
      for (int16_t x = 0; x < kCanvasWidth; ++x) {
        const uint32_t pos = (top + y) * kCanvasWidth + x;
        const uint8_t shift = (pos & 1U) * 4;
        uint8_t& packed = gPreviousPixels[pos / 2];
        const uint8_t color = paletteIndex(gCanvas.pixels[y * kCanvasWidth + x]);
        if (force || ((packed >> shift) & 0x0F) != color) {
          if (x < left) left = x;
          if (x > right) right = x;
          packed = (packed & ~(0x0FU << shift)) | (color << shift);
        }
      }
    }
    if (right < left) continue;
    const int16_t width = right - left + 1;
    // Pack the changed bounding span in place (destination never overtakes
    // unread source rows), for one SPI bitmap transaction per dirty strip.
    for (int16_t row = 0; row < kStripHeight; ++row)
      memmove(gCanvas.pixels + row * width,
              gCanvas.pixels + row * kCanvasWidth + left,
              width * sizeof(uint16_t));
    display.drawRGBBitmap(left, top, gCanvas.pixels, width, kStripHeight);
  }
  gFrameValid = true;
  gFrameDisplay = &display;
}

}  // namespace

void reset() {
  gFrameValid = false;  // Entry/exit may have drawn a different screen.
  gFrameDisplay = nullptr;
  gMinuteKey = 0;
  gLastMotionAt = 0;
  gWorkStartedAt = 0;
  gHasMinuteKey = false;
  gWorkerWorking = false;
  gWorkerX = kWorkerMinX;
  gWorkerY = kWorkerGroundY;
  gWorkerDirection = 1;
  gWorkerAtLadder = false;
  gWorkerFacingLeft = false;
  gWorkerLadderDigit = -1;
  gChangeCount = 0;
  gChangeIndex = 0;
  gTaskPhase = TaskPhase::kIdle;
  gCarryingSegment = false;
  gCarriedSegment = 0;
  gCrateInventory = kCrateInitialInventory;
  for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
    gVisibleMasks[digit] = 0;
    gTargetMasks[digit] = 0;
  }
}

void draw(Adafruit_ILI9341& display, const struct tm* localTime, bool timeValid,
          uint32_t nowMs) {
  if (timeValid && localTime != nullptr) updateTime(*localTime, nowMs);
  advanceWorker(nowMs);
  presentFrame(display, localTime, timeValid, nowMs);
}

namespace {
void drawScene(Adafruit_GFX& display, const struct tm* localTime, bool timeValid,
               uint32_t nowMs) {
  display.fillScreen(kBackground);
  if (gHasMinuteKey) {
    for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
      drawSevenSegmentDigit(display, digit, gVisibleMasks[digit]);
    }
  } else {
    display.setTextColor(kSegmentColor);
    display.setTextSize(3);
    display.setTextWrap(false);
    display.setCursor(115, 105);
    display.print("--:--");
  }

  if (!timeValid || localTime == nullptr || localTime->tm_sec % 2 == 0) {
    display.fillCircle(160, 91, 4, kAccentColor);
    display.fillCircle(160, 130, 4, kAccentColor);
  }
  if (gWorkerLadderDigit >= 0) {
    drawWorkerLadder(display, static_cast<uint8_t>(gWorkerLadderDigit));
  }
  display.drawFastHLine(8, 185, 304, kLadderColor);
  drawSegmentCrate(display);

  const uint8_t frame = gWorkerWorking
      ? WORKER_WALK_FRAME_COUNT +
            ((nowMs - gWorkStartedAt) / WORKER_FRAME_MS) % WORKER_WORK_FRAME_COUNT
      : (nowMs / WORKER_FRAME_MS) % WORKER_WALK_FRAME_COUNT;
  const int16_t workerX = static_cast<int16_t>(gWorkerX + 0.5f);
  const int16_t workerY = static_cast<int16_t>(gWorkerY + 0.5f);
  drawWorkerScaled(display, workerX, workerY, frame, gWorkerFacingLeft);
  drawCarriedSegment(display, workerX, workerY);
}

}  // namespace
}  // namespace worker_clock_saver
