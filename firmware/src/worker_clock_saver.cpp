#include "worker_clock_saver.h"

#include <pgmspace.h>
#include <string.h>
#ifndef WORKER_CLOCK_RENDER_TEST
#include <Arduino.h>
#include <esp_system.h>
#endif
#include "worker_clock_frames.h"
#include "worker_clock_saver_logic.h"
#include "sky_logic.h"

namespace worker_clock_saver {
namespace {

constexpr uint8_t kDigitCount = 4;
constexpr uint8_t kSegmentsPerDigit = 7;
constexpr uint8_t kBuildSlotCount = kDigitCount * kSegmentsPerDigit;
constexpr uint8_t kWorkerDisplayWidth = 20;
constexpr uint8_t kWorkerDisplayHeight = 20;
constexpr uint8_t kDigitWidth = 38;
constexpr int16_t kDigitTopY = 58;
constexpr int16_t kSolarSceneYOffset = 12;
constexpr int16_t kSolarRoadTopY = 197;
constexpr int16_t kSolarRoadHeight = 43;
constexpr float kWorkerGroundY = 164.0f;
constexpr float kWorkerMinX = 48.0f;
constexpr float kWorkerMaxX = 252.0f;
constexpr float kWorkerPatrolSpeedPxPerSecond = 32.0f;
constexpr float kWorkerTaskSpeedPxPerSecond = 120.0f;
constexpr uint16_t kWorkerPatrolFrameMs = 280;
constexpr uint16_t kWorkerRunFrameMs = 90;
constexpr uint8_t kHammerCyclesPerSegment = 1;
constexpr int16_t kCrateX = 274;
constexpr int16_t kCrateTopY = 164;
constexpr int16_t kCrateWidth = 42;
constexpr int16_t kCrateHeight = 20;
constexpr float kCrateWorkerX = 252.0f;
constexpr uint8_t kCrateInitialInventory = 20;
constexpr uint8_t kCrateCapacity = 40;
constexpr uint8_t kCrateColumns = 6;
constexpr uint8_t kCrateVisibleSlots = 24;
constexpr uint32_t kCrateActionDurationMs = 560;
constexpr uint32_t kWorkDurationMs =
    WORKER_WORK_FRAME_COUNT * WORKER_FRAME_MS * kHammerCyclesPerSegment;
constexpr uint32_t kWorkerBreakIntervalMinMs = 240000;
constexpr uint16_t kBackground = ILI9341_BLACK;
constexpr uint16_t kSegmentColor = ILI9341_WHITE;
constexpr uint16_t kLadderColor = ILI9341_DARKGREY;
constexpr uint16_t kCrateColor = 0x5AEB;
constexpr uint16_t kAccentColor = 0xC800;
constexpr uint16_t kSkyDayColor = 0x3BF3;
constexpr uint16_t kSkyTwilightColor = 0x98A9;
constexpr uint16_t kSkyNightColor = 0x1106;
constexpr uint16_t kDawnUpperColor = 0x18C9;
constexpr uint16_t kDawnHorizonColor = 0xFB82;
constexpr uint16_t kRoadMortar = 0x2146;
constexpr uint16_t kCobbleDark = 0x4AAB;
constexpr uint16_t kCobbleMid = 0x5B0D;
constexpr uint16_t kCobbleLight = 0x6B8F;
constexpr uint16_t kSunColor = 0xFE62;
constexpr uint16_t kBreakSmokeColor = 0xCE79;
constexpr uint8_t kDigitX[kDigitCount] = {31, 82, 202, 253};
constexpr uint8_t kSolarDigitX[kDigitCount] = {43, 94, 190, 241};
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

static_assert(kSolarDigitTopY == kDigitTopY + kSolarSceneYOffset,
              "Keep the celestial clearance tied to the solar clock layout");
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
bool gWorkerLadderOnLeft = false;
int8_t gWorkerLadderDigit = -1;
bool gWorkerBreakActive = false;
bool gWorkerBreakScheduleSet = false;
#ifdef WORKER_CLOCK_RENDER_TEST
bool gWorkerBreaksEnabled = true;
bool gSegmentAwareLadders = true;
bool gTaskAwareMotion = true;
bool gDirectTransfersEnabled = true;
#else
constexpr bool gWorkerBreaksEnabled = true;
constexpr bool gSegmentAwareLadders = true;
constexpr bool gTaskAwareMotion = true;
constexpr bool gDirectTransfersEnabled = true;
#endif
uint32_t gWorkerBreakStartedAt = 0;
uint32_t gWorkerBreakDueAt = 0;
WorkerBreakActivity gWorkerBreakActivity = WorkerBreakActivity::kNone;
int16_t gWorkerBreakX = 0;
int16_t gWorkerBreakY = 0;
uint8_t gWorkerBreakSegmentSlot = 0xFF;
#ifdef WORKER_CLOCK_RENDER_TEST
uint32_t gTestBreakRandomValue = 0;
bool gTestBreakRandomValueSet = false;
#endif
uint8_t gVisibleMasks[kDigitCount] = {0, 0, 0, 0};
uint8_t gTargetMasks[kDigitCount] = {0, 0, 0, 0};
uint8_t gChangeSlots[kBuildSlotCount] = {};
bool gDirectTransferAfter[kBuildSlotCount] = {};
uint8_t gChangeCount = 0;
uint8_t gChangeIndex = 0;
TaskPhase gTaskPhase = TaskPhase::kIdle;
bool gCarryingSegment = false;
uint8_t gCarriedSegment = 0;
uint8_t gCrateInventory = kCrateInitialInventory;
bool gSolarLayoutActive = false;

uint8_t digitXForLayout(uint8_t digit) {
  return gSolarLayoutActive ? kSolarDigitX[digit] : kDigitX[digit];
}

int16_t segmentCenterX(uint8_t slot) {
  const uint8_t digit = slot / kSegmentsPerDigit;
  const uint8_t segment = slot % kSegmentsPerDigit;
  const int16_t x = digitXForLayout(digit);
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

bool ladderOnLeftForSlot(uint8_t slot) {
  const uint8_t digit = slot / kSegmentsPerDigit;
  const uint8_t segment = slot % kSegmentsPerDigit;
  if (!gSegmentAwareLadders && !gSolarLayoutActive)
    return kLadderOnLeft[digit];
  if (segment == 1 || segment == 2) return false;
  if (segment == 4 || segment == 5) return true;
  return kLadderOnLeft[digit];
}

int16_t workerLadderX(uint8_t digit, bool onLeft) {
  return onLeft
      ? digitXForLayout(digit) - 5
      : digitXForLayout(digit) + kDigitWidth + 2;
}

int16_t workerLeftForSlot(uint8_t slot) {
  const uint8_t digit = slot / kSegmentsPerDigit;
  const uint8_t segment = slot % kSegmentsPerDigit;
  if (segment == 3) return segmentCenterX(slot) - kWorkerDisplayWidth / 2;
  const bool onLeft = ladderOnLeftForSlot(slot);
  const int16_t ladderX = workerLadderX(digit, onLeft);
  if (!gSolarLayoutActive) {
    if (onLeft) return ladderX - kWorkerDisplayWidth - 2;
    return digit == 3 ? ladderX + 4 : ladderX - 12;
  }
  return onLeft ? ladderX + 4 : ladderX - kWorkerDisplayWidth - 2;
}

int16_t workerTopForSlot(uint8_t slot) {
  const uint8_t segment = slot % kSegmentsPerDigit;
  const int16_t* rect = kSegmentRects[segment];
  const int16_t centerY = kDigitTopY + rect[1] + rect[3] / 2;
  const int16_t targetY = centerY - 5;
  return targetY < kDigitTopY - 2 ? kDigitTopY - 2 : targetY;
}

uint32_t workerBreakIntervalMs() {
  return kWorkerBreakIntervalMinMs + (gMinuteKey % 4U) * 60000UL;
}

const char* workerBreakName(WorkerBreakActivity activity) {
  switch (activity) {
    case WorkerBreakActivity::kSmoke: return "smoke";
    case WorkerBreakActivity::kSleep: return "sleep";
    case WorkerBreakActivity::kSit: return "sit";
    default: return "none";
  }
}

bool deadlineReached(uint32_t nowMs, uint32_t deadline) {
  return static_cast<int32_t>(nowMs - deadline) >= 0;
}

uint32_t nextBreakRandomValue() {
#ifdef WORKER_CLOCK_RENDER_TEST
  if (gTestBreakRandomValueSet) {
    gTestBreakRandomValueSet = false;
    return gTestBreakRandomValue;
  }
  return 0;
#else
  return esp_random();
#endif
}

void setSittingRestAnchor(uint32_t randomValue) {
  const ClockMasks visible = {gVisibleMasks[0], gVisibleMasks[1],
                               gVisibleMasks[2], gVisibleMasks[3]};
  const uint8_t slot = pickVisibleSegmentSlot(visible, randomValue >> 2);
  gWorkerBreakSegmentSlot = slot;
  if (slot == 0xFF ||
      (slot % kSegmentsPerDigit != 0 && slot % kSegmentsPerDigit != 3 &&
       slot % kSegmentsPerDigit != 6)) {
    gWorkerBreakActivity = WorkerBreakActivity::kSmoke;
    gWorkerBreakSegmentSlot = 0xFF;
    return;
  }

  const uint8_t segment = slot % kSegmentsPerDigit;
  const int16_t* rect = kSegmentRects[segment];
  const int16_t sceneYOffset = gSolarLayoutActive ? kSolarSceneYOffset : 0;
  const int16_t segmentCenterY = kDigitTopY + sceneYOffset + rect[1] + rect[3] / 2;
  gWorkerBreakX = segmentCenterX(slot) - kWorkerDisplayWidth / 2;
  gWorkerBreakY = segmentCenterY - 15;
}

void restoreWorkerFromBreakPosition() {
  if (gWorkerBreakActivity == WorkerBreakActivity::kSleep ||
      gWorkerBreakActivity == WorkerBreakActivity::kSit) {
    gWorkerX = static_cast<float>(gWorkerBreakX);
    gWorkerY = kWorkerGroundY;
    gWorkerAtLadder = false;
    gWorkerLadderDigit = -1;
    gWorkerLadderOnLeft = false;
    gWorkerFacingLeft = gWorkerDirection < 0;
  }
}

void finishWorkerBreak(uint32_t nowMs) {
#ifndef WORKER_CLOCK_RENDER_TEST
  Serial.printf("[WORKER] pause=end kind=%s elapsed_ms=%lu\n",
                workerBreakName(gWorkerBreakActivity),
                static_cast<unsigned long>(nowMs - gWorkerBreakStartedAt));
#endif

  restoreWorkerFromBreakPosition();
  gWorkerBreakActive = false;
  gWorkerBreakActivity = WorkerBreakActivity::kNone;
  gWorkerBreakScheduleSet = true;
  gWorkerBreakDueAt = nowMs + workerBreakIntervalMs();
}

void beginTransition(const uint8_t targetMasks[kDigitCount], uint32_t minuteKey,
                     uint32_t nowMs) {
  gMinuteKey = minuteKey;
  gHasMinuteKey = true;
  if (gWorkerBreakActive) {
#ifndef WORKER_CLOCK_RENDER_TEST
    Serial.printf("[WORKER] pause=interrupted kind=%s elapsed_ms=%lu reason=minute-change\n",
                  workerBreakName(gWorkerBreakActivity),
                  static_cast<unsigned long>(nowMs - gWorkerBreakStartedAt));
#endif
    restoreWorkerFromBreakPosition();
    gWorkerBreakActive = false;
    gWorkerBreakActivity = WorkerBreakActivity::kNone;
    gWorkerBreakSegmentSlot = 0xFF;
    gWorkerBreakScheduleSet = true;
    gWorkerBreakDueAt = nowMs + workerBreakIntervalMs();
  }
  gChangeCount = 0;
  memset(gDirectTransferAfter, 0, sizeof(gDirectTransferAfter));
  gChangeIndex = 0;
  gWorkerWorking = false;
  gTaskPhase = TaskPhase::kIdle;
  if (gCarryingSegment && gCrateInventory < kCrateCapacity) ++gCrateInventory;
  gCarryingSegment = false;
  gLastMotionAt = nowMs;

  for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
    gTargetMasks[digit] = targetMasks[digit];
  }
  if (gDirectTransfersEnabled) {
    const SegmentTransferPlan plan = buildSegmentTransferPlan(
        ClockMasks{gVisibleMasks[0], gVisibleMasks[1],
                   gVisibleMasks[2], gVisibleMasks[3]},
        ClockMasks{gTargetMasks[0], gTargetMasks[1],
                   gTargetMasks[2], gTargetMasks[3]});
    gChangeCount = plan.count;
    for (uint8_t index = 0; index < gChangeCount; ++index) {
      gChangeSlots[index] = plan.slots[index];
      gDirectTransferAfter[index] = plan.directAfter[index];
    }
  } else {
    for (uint8_t pass = 0; pass < 2; ++pass) {
      for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
        for (uint8_t segment = 0; segment < kSegmentsPerDigit; ++segment) {
          const bool changed = pass == 0
              ? segmentNeedsRemoval(gVisibleMasks[digit], gTargetMasks[digit], segment)
              : segmentNeedsAddition(gVisibleMasks[digit], gTargetMasks[digit], segment);
          if (changed)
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
  const float speed = gTaskAwareMotion
      ? kWorkerPatrolSpeedPxPerSecond : kWorkerTaskSpeedPxPerSecond;
  const double span = static_cast<double>(kWorkerMaxX - kWorkerMinX);
  const double cycle = 2.0 * span;
  double phase = gWorkerX - kWorkerMinX;
  if (gWorkerDirection < 0) phase = cycle - phase;
  phase = fmod(phase + speed * deltaMs / 1000.0, cycle);
  if (phase < 0.0) phase += cycle;

  if (phase < span) {
    gWorkerX = static_cast<float>(kWorkerMinX + phase);
    gWorkerDirection = 1;
  } else {
    gWorkerX = static_cast<float>(kWorkerMaxX - (phase - span));
    gWorkerDirection = -1;
  }
  const float verticalStep = speed * deltaMs / 1000.0f;
  gWorkerY = moveToward(gWorkerY, kWorkerGroundY, verticalStep);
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
  const bool directTransfer = !segmentTurnsOn &&
      gDirectTransferAfter[gChangeIndex];
  gTaskPhase = afterSegmentWork(segmentTurnsOn, directTransfer);
  if (segmentTurnsOn) {
    gVisibleMasks[digit] |= bit;
    gCarryingSegment = false;
    completeCurrentTask(gTaskPhase);
  } else {
    gVisibleMasks[digit] &= static_cast<uint8_t>(~bit);
    gCarryingSegment = true;
    gCarriedSegment = segment;
    gWorkerWorking = false;
    if (directTransfer) ++gChangeIndex;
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
      gWorkerLadderOnLeft = false;
    }
    return;
  }

  gWorkerLadderDigit = -1;
  gWorkerLadderOnLeft = false;
  gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
  if (gWorkerY != kWorkerGroundY) return;
  gWorkerFacingLeft = gWorkerX > kCrateWorkerX;
  gWorkerX = moveToward(gWorkerX, kCrateWorkerX, step);
  if (gWorkerX == kCrateWorkerX) {
    gWorkerFacingLeft = kCrateX < kCrateWorkerX;
    gTaskPhase = arrivalPhase;
    gWorkerWorking = true;
    gWorkStartedAt = nowMs;
  }
}

void advanceWorker(uint32_t nowMs) {
  if (gLastMotionAt == 0) gLastMotionAt = nowMs;
  uint32_t deltaMs = nowMs - gLastMotionAt;
  gLastMotionAt = nowMs;
  const bool segmentTaskActive = gChangeIndex < gChangeCount;
  const float speed = !gTaskAwareMotion || segmentTaskActive
      ? kWorkerTaskSpeedPxPerSecond : kWorkerPatrolSpeedPxPerSecond;
  const float step = speed * deltaMs / 1000.0f;

  if (gWorkerBreakActive) {
    if (!workerBreakExpired(gWorkerBreakActivity,
                            nowMs - gWorkerBreakStartedAt)) {
      return;
    }
    finishWorkerBreak(nowMs);
  }

  if (gChangeIndex >= gChangeCount) {
    gTaskPhase = TaskPhase::kIdle;
    gWorkerWorking = false;
    if (gWorkerAtLadder) {
      gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
      if (gWorkerY == kWorkerGroundY) {
        gWorkerAtLadder = false;
        gWorkerFacingLeft = false;
        gWorkerLadderDigit = -1;
        gWorkerLadderOnLeft = false;
        if (gWorkerX >= kWorkerMaxX) gWorkerDirection = -1;
      }
      return;
    }
    gWorkerLadderDigit = -1;
    gWorkerLadderOnLeft = false;
    if (gWorkerBreaksEnabled) {
      if (!gWorkerBreakScheduleSet) {
        gWorkerBreakScheduleSet = true;
        gWorkerBreakDueAt = nowMs + workerBreakIntervalMs();
      } else if (deadlineReached(nowMs, gWorkerBreakDueAt)) {
        const uint32_t randomValue = nextBreakRandomValue();
        gWorkerBreakActivity = chooseWorkerBreakActivity(randomValue);
        gWorkerBreakX = static_cast<int16_t>(gWorkerX + 0.5f);
        gWorkerBreakY = static_cast<int16_t>(gWorkerY + 0.5f);
        gWorkerBreakSegmentSlot = 0xFF;
        if (gWorkerBreakActivity == WorkerBreakActivity::kSleep) {
          const int16_t sceneYOffset =
              gSolarLayoutActive ? kSolarSceneYOffset : 0;
          gWorkerBreakSegmentSlot = 0xFF;
          gWorkerBreakY = static_cast<int16_t>(
              kWorkerGroundY + sceneYOffset + 4);
        } else if (gWorkerBreakActivity == WorkerBreakActivity::kSit) {
          setSittingRestAnchor(randomValue);
        }
        gWorkerBreakActive = true;
        gWorkerBreakStartedAt = nowMs;
#ifndef WORKER_CLOCK_RENDER_TEST
        if (gWorkerBreakActivity == WorkerBreakActivity::kSleep) {
          Serial.println("[WORKER] pause=start kind=sleep duration=until-minute-change");
        } else {
          Serial.printf("[WORKER] pause=start kind=%s duration_ms=%lu\n",
                        workerBreakName(gWorkerBreakActivity),
                        static_cast<unsigned long>(workerBreakDurationMs(gWorkerBreakActivity)));
        }
#endif
        return;
      }
    }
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
  const bool desiredLadderOnLeft = ladderOnLeftForSlot(slot);
  const int16_t targetX = workerLeftForSlot(slot);
  const int16_t targetY = workerTopForSlot(slot);

  const bool ladderSideChanged = gSegmentAwareLadders
      ? desiredLadderOnLeft != gWorkerLadderOnLeft
      : gSolarLayoutActive && desiredLadderOnLeft != gWorkerLadderOnLeft;
  if (gWorkerAtLadder &&
      (!needsLadder || digit != gWorkerLadderDigit || ladderSideChanged)) {
    gWorkerY = moveToward(gWorkerY, kWorkerGroundY, step);
    if (gWorkerY == kWorkerGroundY) {
      gWorkerAtLadder = false;
      gWorkerFacingLeft = false;
      gWorkerLadderDigit = -1;
      gWorkerLadderOnLeft = false;
      if (gWorkerX >= kWorkerMaxX) gWorkerDirection = -1;
    }
    return;
  }

  if (needsLadder) {
    gWorkerLadderDigit = digit;
    if (!gWorkerAtLadder) {
      gWorkerLadderOnLeft = desiredLadderOnLeft;
      gWorkerFacingLeft = targetX < gWorkerX;
      gWorkerX = moveToward(gWorkerX, targetX, step);
      if (gWorkerX == targetX) {
        gWorkerAtLadder = true;
        gWorkerFacingLeft = !gWorkerLadderOnLeft;
      }
      return;
    }
    gWorkerFacingLeft = !gWorkerLadderOnLeft;
    gWorkerY = moveToward(gWorkerY, targetY, step);
    if (gWorkerY == targetY) startSegmentWork(nowMs);
    return;
  }

  gWorkerLadderDigit = -1;
  gWorkerLadderOnLeft = false;
  gWorkerFacingLeft = targetX < gWorkerX;
  gWorkerX = moveToward(gWorkerX, targetX, step);
  gWorkerY = moveToward(gWorkerY, targetY, step);
  if (gWorkerX == targetX && gWorkerY == targetY) startSegmentWork(nowMs);
}

void drawSegment(Adafruit_GFX& display, int16_t x, uint8_t segment,
                 int16_t yOffset) {
  const int16_t* rect = kSegmentRects[segment];
  display.fillRect(x + rect[0], kDigitTopY + yOffset + rect[1], rect[2], rect[3],
                   kSegmentColor);
}

void drawSevenSegmentDigit(Adafruit_GFX& display, uint8_t digit, uint8_t mask,
                           int16_t yOffset) {
  const int16_t x = digitXForLayout(digit);
  for (uint8_t segment = 0; segment < kSegmentsPerDigit; ++segment) {
    if (mask & (1U << segment)) drawSegment(display, x, segment, yOffset);
  }
}

void drawSegmentCrate(Adafruit_GFX& display, int16_t yOffset) {
  const int16_t top = kCrateTopY + yOffset;
  display.fillRect(kCrateX, top, kCrateWidth, kCrateHeight, kCrateColor);
  display.drawRect(kCrateX, top, kCrateWidth, kCrateHeight, kAccentColor);
  display.drawFastHLine(kCrateX + 1, top + 1, kCrateWidth - 2, kAccentColor);
  for (uint8_t item = 0; item < gCrateInventory && item < kCrateVisibleSlots; ++item) {
    const int16_t x = kCrateX + 2 + (item % kCrateColumns) * 6;
    const int16_t y = top + 3 + (item / kCrateColumns) * 4;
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

void drawWorkerLadder(Adafruit_GFX& display, uint8_t digit, bool onLeft,
                     int16_t yOffset) {
  const int16_t x = workerLadderX(digit, onLeft);
  const int16_t top = kDigitTopY - 2 + yOffset;
  const int16_t bottom = static_cast<int16_t>(
      kWorkerGroundY + kWorkerDisplayHeight + yOffset);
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

uint8_t poseX(uint8_t localX, bool mirrorHorizontally) {
  return mirrorHorizontally ? kWorkerDisplayWidth - 1 - localX : localX;
}

void drawWorkerLying(Adafruit_GFX& display, int16_t x, int16_t y,
                     bool mirrorHorizontally) {
  const uint16_t color = kBreakSmokeColor;
  display.fillCircle(x + poseX(3, mirrorHorizontally), y + 13, 3, color);
  display.fillRect(x + 6, y + 10, 7, 6, color);
  display.drawLine(x + poseX(7, mirrorHorizontally), y + 11,
                   x + poseX(11, mirrorHorizontally), y + 8, color);
  display.drawLine(x + poseX(7, mirrorHorizontally), y + 14,
                   x + poseX(11, mirrorHorizontally), y + 17, color);
  display.drawLine(x + poseX(12, mirrorHorizontally), y + 10,
                   x + poseX(18, mirrorHorizontally), y + 9, color);
  display.drawLine(x + poseX(12, mirrorHorizontally), y + 14,
                   x + poseX(18, mirrorHorizontally), y + 16, color);
}

void drawWorkerSitting(Adafruit_GFX& display, int16_t x, int16_t y,
                       bool mirrorHorizontally, uint32_t nowMs) {
  static const int8_t kLegSwing[4] = {0, 1, 0, -1};
  const int8_t swing = kLegSwing[(nowMs / kFrameIntervalMs) % 4U];
  display.fillCircle(x + poseX(10, mirrorHorizontally), y + 3, 3,
                     kBreakSmokeColor);
  display.fillRect(x + 6, y + 6, 8, 7, kBreakSmokeColor);
  display.drawLine(x + poseX(7, mirrorHorizontally), y + 8,
                   x + poseX(4, mirrorHorizontally), y + 12,
                   kBreakSmokeColor);
  display.drawLine(x + poseX(13, mirrorHorizontally), y + 8,
                   x + poseX(16, mirrorHorizontally), y + 12,
                   kBreakSmokeColor);
  display.drawFastHLine(x + 6, y + 13, 9, kBreakSmokeColor);
  display.drawLine(x + poseX(8, mirrorHorizontally), y + 13,
                   x + poseX(static_cast<uint8_t>(8 + swing), mirrorHorizontally),
                   y + 19, kBreakSmokeColor);
  display.drawLine(x + poseX(13, mirrorHorizontally), y + 13,
                   x + poseX(static_cast<uint8_t>(13 - swing), mirrorHorizontally),
                   y + 19, kBreakSmokeColor);
}

void drawSleepZzz(Adafruit_GFX& display, int16_t x, int16_t y,
                  uint32_t nowMs) {
  const uint8_t phase = static_cast<uint8_t>((nowMs / 700U) % 4U);
  const int8_t drift = phase == 0 ? 0 : (phase == 1 ? 1 : (phase == 2 ? 2 : 1));
  display.setTextColor(kBreakSmokeColor);
  display.setTextSize(1);
  display.setTextWrap(false);
  display.setCursor(x + 10 + drift, y - 10 - phase);
  display.print("Zzz");
}

void drawCigaretteBreak(Adafruit_GFX& display, int16_t x, int16_t y,
                        bool mirrorHorizontally, uint32_t nowMs) {
  const int16_t handX = mirrorHorizontally ? x + 1 : x + 14;
  const int16_t cigaretteY = y + 7;
  const int16_t emberX = mirrorHorizontally ? handX : handX + 3;
  const int8_t drift = mirrorHorizontally ? -1 : 1;
  display.drawFastHLine(handX, cigaretteY, 4, kSegmentColor);
  display.fillRect(emberX - 1, cigaretteY - 1, 2, 2, kSunColor);

  const int16_t smokeX = mirrorHorizontally ? handX : emberX;
  const int16_t smokeBase = cigaretteY - 1;
  const uint8_t phase = static_cast<uint8_t>((nowMs / 350U) % 3U);
  const int8_t sway = phase == 0 ? 0 : (phase == 1 ? 1 : -1);
  display.fillCircle(smokeX + sway * drift, smokeBase - 5, 3,
                     kBreakSmokeColor);
  display.fillCircle(smokeX + (sway + 1) * drift, smokeBase - 12, 3,
                     kBreakSmokeColor);
  display.fillCircle(smokeX + (sway - 1) * drift, smokeBase - 19, 2,
                     kBreakSmokeColor);
}

void prepareInitialTime(const uint8_t targetMasks[kDigitCount], uint32_t minuteKey,
                        uint32_t nowMs) {
  gMinuteKey = minuteKey;
  gHasMinuteKey = true;
  gChangeCount = 0;
  gChangeIndex = 0;
  gWorkerWorking = false;
  gWorkerBreakActive = false;
  gWorkerBreakScheduleSet = false;
  gWorkerBreakStartedAt = 0;
  gWorkerBreakDueAt = 0;
  gWorkerBreakActivity = WorkerBreakActivity::kNone;
  gWorkerBreakX = 0;
  gWorkerBreakY = 0;
  gWorkerBreakSegmentSlot = 0xFF;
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
// bytes of exact palette history, a 9,600-byte dynamic-sky bit mask, one
// 5,120-byte RGB565 strip, and small per-row color tables. No heap or PSRAM.
constexpr int16_t kCanvasWidth = 320;
constexpr int16_t kCanvasHeight = 240;
constexpr int16_t kStripHeight = 8;
constexpr uint16_t kDynamicSkyFillMarker = 0x0001;
constexpr uint16_t kPalette[] = {
    kBackground, kSegmentColor, kLadderColor, kCrateColor, kAccentColor,
    kSkyDayColor, kSkyTwilightColor, kSkyNightColor, kRoadMortar, kCobbleDark,
    kCobbleMid, kCobbleLight, kSunColor, kBreakSmokeColor,
    kDawnUpperColor, kDawnHorizonColor};
static_assert(sizeof(kPalette) / sizeof(kPalette[0]) <= 16,
              "Four-bit previous-pixel palette has a maximum of 16 colors");
uint8_t gPreviousPixels[kCanvasWidth * kCanvasHeight / 2] = {};
uint8_t gPreviousDynamicSky[kCanvasWidth * kCanvasHeight / 8] = {};
bool gFrameValid = false;
Adafruit_ILI9341* gFrameDisplay = nullptr;
bool gSolarLocationValid = false;
double gSolarLatitude = 0.0;
double gSolarLongitude = 0.0;
int32_t gLocalUtcOffsetSeconds = 0;
struct SolarSceneData {
  bool valid;
  bool daytime;
  bool twilight;
  bool moonVisible;
  double minute;
  int sunrise;
  int sunset;
  int nextSunrise;
};
SolarSceneData gSolarScene = {};
bool gSkyGradientActive = false;
uint16_t gCurrentSkyRowColors[kSolarRoadTopY] = {};
uint16_t gPreviousSkyRowColors[kSolarRoadTopY] = {};
bool gCachedSolarValid = false;
int gCachedDateKey = -1;
int32_t gCachedOffsetSeconds = 0;
double gCachedLatitude = 1000.0;
double gCachedLongitude = 1000.0;
SolarTimes gCachedToday = {false, 0, 0};
SolarTimes gCachedTomorrow = {false, 0, 0};

// Coordinates remain those of the full scene; drawing is clipped to the
// current strip. The marker lets the canvas retain exact, dynamic row colors.
class StripCanvas : public Adafruit_GFX {
 public:
  StripCanvas() : Adafruit_GFX(kCanvasWidth, kCanvasHeight) {}
  int16_t top = 0;
  uint16_t pixels[kCanvasWidth * kStripHeight] = {};
  uint8_t dynamicPixels[kCanvasWidth * kStripHeight / 8] = {};

  void clearDynamic() { memset(dynamicPixels, 0, sizeof(dynamicPixels)); }

  bool dynamicAt(int16_t x, int16_t localY) const {
    const uint16_t pos = localY * kCanvasWidth + x;
    return (dynamicPixels[pos / 8] & (1U << (pos & 7U))) != 0;
  }

  void setDynamicAt(int16_t x, int16_t localY, bool dynamic) {
    const uint16_t pos = localY * kCanvasWidth + x;
    const uint8_t bit = static_cast<uint8_t>(1U << (pos & 7U));
    if (dynamic) dynamicPixels[pos / 8] |= bit;
    else dynamicPixels[pos / 8] &= static_cast<uint8_t>(~bit);
  }

  void drawPixel(int16_t x, int16_t y, uint16_t color) override {
    if (x >= 0 && x < kCanvasWidth && y >= top && y < top + kStripHeight) {
      const int16_t localY = y - top;
      pixels[localY * kCanvasWidth + x] = color;
      setDynamicAt(x, localY, false);
    }
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                uint16_t color) override {
    const bool dynamic = color == kDynamicSkyFillMarker;
    int16_t right = x + w;
    int16_t bottom = y + h;
    if (x < 0) x = 0;
    if (y < top) y = top;
    if (right > kCanvasWidth) right = kCanvasWidth;
    if (bottom > top + kStripHeight) bottom = top + kStripHeight;
    for (int16_t row = y; row < bottom; ++row) {
      const int16_t localY = row - top;
      const bool dynamicRow = dynamic && row < kSolarRoadTopY;
      const uint16_t rowColor = dynamicRow ? gCurrentSkyRowColors[row] : color;
      for (int16_t col = x; col < right; ++col) {
        pixels[localY * kCanvasWidth + col] = rowColor;
        setDynamicAt(col, localY, dynamicRow);
      }
    }
  }
};
StripCanvas gCanvas;

bool previousDynamicAt(uint32_t pos) {
  return (gPreviousDynamicSky[pos / 8] & (1U << (pos & 7U))) != 0;
}

void setPreviousDynamicAt(uint32_t pos, bool dynamic) {
  const uint8_t bit = static_cast<uint8_t>(1U << (pos & 7U));
  if (dynamic) gPreviousDynamicSky[pos / 8] |= bit;
  else gPreviousDynamicSky[pos / 8] &= static_cast<uint8_t>(~bit);
}

uint8_t paletteIndex(uint16_t color) {
  // Unknown colors are never equated with black; callers force their refresh.
  for (uint8_t i = 0; i < sizeof(kPalette) / sizeof(kPalette[0]); ++i)
    if (kPalette[i] == color) return i;
  return 0xFF;
}

int64_t civilSeconds(const struct tm& value) {
  int year = value.tm_year + 1900;
  const int month = value.tm_mon + 1;
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
  const unsigned shiftedMonth = static_cast<unsigned>(month + (month > 2 ? -3 : 9));
  const unsigned dayOfYear = (153 * shiftedMonth + 2) / 5 +
                             static_cast<unsigned>(value.tm_mday - 1);
  const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 -
                            yearOfEra / 100 + dayOfYear;
  const int64_t days = static_cast<int64_t>(era) * 146097 + dayOfEra;
  return days * 86400 + value.tm_hour * 3600 + value.tm_min * 60 + value.tm_sec;
}

bool safeLocaltime(time_t epoch, struct tm* output) {
#if defined(_WIN32)
  return localtime_s(output, &epoch) == 0;
#else
  return localtime_r(&epoch, output) != nullptr;
#endif
}

bool safeGmtime(time_t epoch, struct tm* output) {
#if defined(_WIN32)
  return gmtime_s(output, &epoch) == 0;
#else
  return gmtime_r(&epoch, output) != nullptr;
#endif
}

SolarSceneData calculateSolarScene(const struct tm* localTime, bool timeValid) {
  SolarSceneData scene = {};
  if (!gSolarLocationValid || !timeValid || localTime == nullptr) return scene;

  scene.minute = localTime->tm_hour * 60.0 + localTime->tm_min +
                 localTime->tm_sec / 60.0;
  const int year = localTime->tm_year + 1900;
  const int month = localTime->tm_mon + 1;
  const int day = localTime->tm_mday;
  const int dateKey = year * 512 + month * 32 + day;

  if (!gCachedSolarValid || dateKey != gCachedDateKey ||
      gCachedOffsetSeconds != gLocalUtcOffsetSeconds ||
      gCachedLatitude != gSolarLatitude || gCachedLongitude != gSolarLongitude) {
    gCachedDateKey = dateKey;
    gCachedOffsetSeconds = gLocalUtcOffsetSeconds;
    gCachedLatitude = gSolarLatitude;
    gCachedLongitude = gSolarLongitude;
    const double todayOffset = gLocalUtcOffsetSeconds / 3600.0;
    gCachedToday = solarTimes(gSolarLatitude, gSolarLongitude, year, month, day,
                              todayOffset);

    struct tm nextNoon = *localTime;
    nextNoon.tm_hour = 12;
    nextNoon.tm_min = 0;
    nextNoon.tm_sec = 0;
    ++nextNoon.tm_mday;
    nextNoon.tm_isdst = -1;
    const time_t nextNoonEpoch = mktime(&nextNoon);
    struct tm nextLocal = {};
    struct tm nextUtc = {};
    double tomorrowOffset = todayOffset;
    if (nextNoonEpoch != static_cast<time_t>(-1) &&
        safeLocaltime(nextNoonEpoch, &nextLocal) &&
        safeGmtime(nextNoonEpoch, &nextUtc)) {
      const int64_t offset = civilSeconds(nextLocal) - civilSeconds(nextUtc);
      if (offset >= -14 * 3600 && offset <= 14 * 3600)
        tomorrowOffset = offset / 3600.0;
    }
    gCachedTomorrow = solarTimes(gSolarLatitude, gSolarLongitude,
        nextLocal.tm_year > 0 ? nextLocal.tm_year + 1900 : year,
        nextLocal.tm_year > 0 ? nextLocal.tm_mon + 1 : (month == 12 ? 1 : month + 1),
        nextLocal.tm_year > 0 ? nextLocal.tm_mday : (day == 31 ? 1 : day + 1),
        tomorrowOffset);
    gCachedSolarValid = gCachedToday.valid;
  }

  if (!gCachedSolarValid) return scene;
  scene.valid = true;
  scene.sunrise = gCachedToday.sunriseMinute;
  scene.sunset = gCachedToday.sunsetMinute;
  scene.nextSunrise = gCachedTomorrow.valid ? gCachedTomorrow.sunriseMinute
                                            : scene.sunrise;
  const int minute = static_cast<int>(scene.minute);
  scene.daytime = minute >= scene.sunrise && minute < scene.sunset;
  const int riseDistance = abs(minute - scene.sunrise);
  const int setDistance = abs(minute - scene.sunset);
  scene.twilight = riseDistance <= 60 || setDistance <= 60;
  scene.moonVisible = !scene.daytime && gCachedTomorrow.valid;
  return scene;
}

uint16_t skyColorForScene(const SolarSceneData& scene) {
  return scene.daytime ? kSkyDayColor : kSkyNightColor;
}

uint16_t verticalTwilightColor(int16_t y) {
  static const int16_t stopY[] = {0, 52, 102, 151, kSolarRoadTopY - 1};
  static const uint16_t stopColor[] = {
      kDawnUpperColor, kSkyTwilightColor, kAccentColor,
      kDawnHorizonColor, kDawnHorizonColor};
  for (uint8_t stop = 0; stop < 4; ++stop) {
    if (y <= stopY[stop + 1]) {
      const double progress = static_cast<double>(y - stopY[stop]) /
          (stopY[stop + 1] - stopY[stop]);
      return blendRgb565(stopColor[stop], stopColor[stop + 1],
                         smoothStep01(progress));
    }
  }
  return stopColor[4];
}

void prepareSkyRowColors(const SolarSceneData& scene) {
  const uint16_t baseColor = scene.valid
      ? skyColorForScene(scene) : kBackground;
  double twilightWeight = 0.0;
  if (scene.valid) {
    const double dawnWeight = worker_clock_saver::twilightWeight(
        scene.minute, scene.sunrise, 60.0);
    const double duskWeight = worker_clock_saver::twilightWeight(
        scene.minute, scene.sunset, 60.0);
    twilightWeight = dawnWeight > duskWeight ? dawnWeight : duskWeight;
  }
  gSkyGradientActive = scene.valid && twilightWeight > 0.0;
  for (int16_t y = 0; y < kSolarRoadTopY; ++y) {
    gCurrentSkyRowColors[y] = blendRgb565(
        baseColor, verticalTwilightColor(y), twilightWeight);
  }
}

void drawStars(Adafruit_GFX& display) {
  static const int16_t stars[][2] = {
      {15, 17}, {39, 38}, {61, 13}, {84, 31}, {108, 19}, {131, 43},
      {154, 14}, {177, 34}, {201, 20}, {224, 42}, {246, 12}, {271, 29},
      {296, 18}, {307, 47}, {73, 51}, {260, 53}};
  for (uint8_t i = 0; i < sizeof(stars) / sizeof(stars[0]); ++i)
    display.drawPixel(stars[i][0], stars[i][1], kSegmentColor);
}

void drawSkyAndCelestial(Adafruit_GFX& display, const SolarSceneData& scene) {
  const uint16_t skyColor = skyColorForScene(scene);
  const bool dawn = scene.twilight && fabs(scene.minute - scene.sunrise) <= 60.0;
  const bool dusk = scene.twilight && fabs(scene.minute - scene.sunset) <= 60.0;
  if (gSkyGradientActive) {
    display.fillRect(0, 0, 320, kSolarRoadTopY, kDynamicSkyFillMarker);
  } else {
    display.fillRect(0, 0, 320, kSolarRoadTopY, skyColor);
  }
  if (!scene.daytime && !scene.twilight) drawStars(display);

  if (scene.daytime || dawn || dusk) {
    const double dayLength = scene.sunset - scene.sunrise;
    double progress = dayLength > 0.0
        ? (scene.minute - scene.sunrise) / dayLength : 0.0;
    if (progress < 0.0) progress = 0.0;
    if (progress > 1.0) progress = 1.0;
    const int x = sunPositionMinute(scene.minute, scene.sunrise, scene.sunset);
    const int y = celestialArcY(progress);
    display.drawFastHLine(x - 10, y, 20, kSunColor);
    display.drawFastVLine(x, y - 10, 20, kSunColor);
    display.fillCircle(x, y, 7, kSunColor);
    display.fillCircle(x, y, 3, kSegmentColor);
  } else if (scene.moonVisible) {
    const int duration = positiveMinuteModulo(scene.nextSunrise - scene.sunset);
    double elapsed = fmod(scene.minute - scene.sunset, 1440.0);
    if (elapsed < 0.0) elapsed += 1440.0;
    double progress = duration > 0 ? elapsed / duration : 0.0;
    if (progress > 1.0) progress = 1.0;
    const int x = moonPositionMinute(scene.minute, scene.sunset, scene.nextSunrise);
    const int y = celestialArcY(progress);
    display.fillCircle(x, y, 7, kSegmentColor);
    display.fillCircle(x + 4, y - 3, 7, skyColor);
  }
}

void drawCobblestoneRoad(Adafruit_GFX& display) {
  display.fillRect(0, kSolarRoadTopY, 320, kSolarRoadHeight, kRoadMortar);
  for (int16_t row = 0; row < 5; ++row) {
    const int16_t y = kSolarRoadTopY + 1 + row * 10;
    const int16_t offset = (row & 1) ? -10 : 0;
    for (int16_t x = offset; x < 320; x += 20) {
      const uint8_t shade = static_cast<uint8_t>((row * 3 + (x + 320) / 20) % 3);
      const uint16_t color = shade == 0 ? kCobbleDark
                             : shade == 1 ? kCobbleMid : kCobbleLight;
      display.fillRoundRect(x + 1, y + 1, 18, 8, 3, color);
      display.drawFastHLine(x + 5, y + 2, 9, kLadderColor);
    }
  }
  display.drawFastHLine(8, kSolarRoadTopY, 304, kLadderColor);
}

void drawScene(Adafruit_GFX& display, const struct tm* localTime, bool timeValid,
               uint32_t nowMs);

void presentFrame(Adafruit_ILI9341& display, const struct tm* localTime,
                  bool timeValid, uint32_t nowMs) {
  gSolarScene = calculateSolarScene(localTime, timeValid);
  gSolarLayoutActive = gSolarScene.valid;
  prepareSkyRowColors(gSolarScene);
  const bool force = !gFrameValid || gFrameDisplay != &display;
  for (int16_t top = 0; top < kCanvasHeight; top += kStripHeight) {
    gCanvas.top = top;
    gCanvas.clearDynamic();
    drawScene(gCanvas, localTime, timeValid, nowMs);
    int16_t left = kCanvasWidth;
    int16_t right = -1;
    for (int16_t y = 0; y < kStripHeight; ++y) {
      const int16_t absoluteY = top + y;
      for (int16_t x = 0; x < kCanvasWidth; ++x) {
        const uint32_t pos = absoluteY * kCanvasWidth + x;
        const uint8_t shift = (pos & 1U) * 4;
        uint8_t& packed = gPreviousPixels[pos / 2];
        const bool currentDynamic = gCanvas.dynamicAt(x, y);
        const bool oldDynamic = previousDynamicAt(pos);
        const uint16_t pixelColor = gCanvas.pixels[y * kCanvasWidth + x];
        const uint8_t color = currentDynamic ? 0 : paletteIndex(pixelColor);
        const uint8_t storedColor = color == 0xFF ? 0 : color;
        const uint8_t oldColor = (packed >> shift) & 0x0F;
        bool changed = force || currentDynamic != oldDynamic;
        if (!changed) {
          changed = currentDynamic
              ? gPreviousSkyRowColors[absoluteY] != pixelColor
              : (color == 0xFF || oldColor != color);
        }
        if (changed) {
          if (x < left) left = x;
          if (x > right) right = x;
        }
        packed = (packed & ~(0x0FU << shift)) | (storedColor << shift);
        setPreviousDynamicAt(pos, currentDynamic);
      }
      if (absoluteY < kSolarRoadTopY)
        gPreviousSkyRowColors[absoluteY] = gCurrentSkyRowColors[absoluteY];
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
  gSolarLayoutActive = false;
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
  gWorkerLadderOnLeft = false;
  gWorkerBreakActive = false;
  gWorkerBreakScheduleSet = false;
  gWorkerBreakStartedAt = 0;
  gWorkerBreakDueAt = 0;
  gWorkerBreakActivity = WorkerBreakActivity::kNone;
  gWorkerBreakX = 0;
  gWorkerBreakY = 0;
  gWorkerBreakSegmentSlot = 0xFF;
#ifdef WORKER_CLOCK_RENDER_TEST
  gTestBreakRandomValue = 0;
  gTestBreakRandomValueSet = false;
#endif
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

#ifdef WORKER_CLOCK_RENDER_TEST
void setBreaksEnabledForTest(bool enabled) {
  gWorkerBreaksEnabled = enabled;
}

void setSegmentAwareLaddersForTest(bool enabled) {
  gSegmentAwareLadders = enabled;
}

void setTaskAwareMotionForTest(bool enabled) {
  gTaskAwareMotion = enabled;
}

void setDirectTransfersEnabledForTest(bool enabled) {
  gDirectTransfersEnabled = enabled;
}

void setBreakRandomValueForTest(uint32_t randomValue) {
  gTestBreakRandomValue = randomValue;
  gTestBreakRandomValueSet = true;
}

bool workerBreakActiveForTest() {
  return gWorkerBreakActive;
}

uint8_t workerBreakActivityForTest() {
  return static_cast<uint8_t>(gWorkerBreakActivity);
}

bool workerSegmentTransitionActiveForTest() {
  return gChangeIndex < gChangeCount;
}

float workerXForTest() {
  return gWorkerX;
}

float workerYForTest() {
  return gWorkerY;
}
#endif

void setSolarLocation(double latitude, double longitude) {
  const bool valid = isfinite(latitude) && isfinite(longitude) &&
      latitude >= -90.0 && latitude <= 90.0 &&
      longitude >= -180.0 && longitude <= 180.0;
  if (valid == gSolarLocationValid &&
      (!valid || (latitude == gSolarLatitude && longitude == gSolarLongitude)))
    return;
  gSolarLocationValid = valid;
  if (valid) {
    gSolarLatitude = latitude;
    gSolarLongitude = longitude;
  }
  gCachedSolarValid = false;
  gFrameValid = false;
}

void setLocalUtcOffsetSeconds(int32_t offsetSeconds) {
  if (offsetSeconds < -14 * 3600 || offsetSeconds > 14 * 3600) return;
  if (offsetSeconds != gLocalUtcOffsetSeconds) {
    gLocalUtcOffsetSeconds = offsetSeconds;
    gCachedSolarValid = false;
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
  const int16_t sceneYOffset = gSolarLayoutActive ? kSolarSceneYOffset : 0;
  display.fillScreen(kBackground);
  if (gSolarScene.valid) {
    drawSkyAndCelestial(display, gSolarScene);
    drawCobblestoneRoad(display);
  }
  if (gHasMinuteKey) {
    for (uint8_t digit = 0; digit < kDigitCount; ++digit) {
      drawSevenSegmentDigit(display, digit, gVisibleMasks[digit], sceneYOffset);
    }
  } else {
    display.setTextColor(kSegmentColor);
    display.setTextSize(3);
    display.setTextWrap(false);
    display.setCursor(115, 105);
    display.print("--:--");
  }

  if (!timeValid || localTime == nullptr || localTime->tm_sec % 2 == 0) {
    display.fillCircle(160, 91 + sceneYOffset, 4, kAccentColor);
    display.fillCircle(160, 130 + sceneYOffset, 4, kAccentColor);
  }
  if (gWorkerLadderDigit >= 0 && (!gSolarLayoutActive || gWorkerAtLadder)) {
    drawWorkerLadder(display, static_cast<uint8_t>(gWorkerLadderDigit),
                     gWorkerLadderOnLeft, sceneYOffset);
  }
  if (!gSolarScene.valid) display.drawFastHLine(8, 185, 304, kLadderColor);
  drawSegmentCrate(display, sceneYOffset);

  const bool runningToChange = gTaskAwareMotion &&
      gChangeIndex < gChangeCount && !gWorkerWorking;
  const bool restingPose = gWorkerBreakActive &&
      (gWorkerBreakActivity == WorkerBreakActivity::kSleep ||
       gWorkerBreakActivity == WorkerBreakActivity::kSit);
  const uint32_t walkFrameMs = !gTaskAwareMotion ? WORKER_FRAME_MS
      : (runningToChange ? kWorkerRunFrameMs : kWorkerPatrolFrameMs);
  const uint8_t frame = gWorkerBreakActive &&
          gWorkerBreakActivity == WorkerBreakActivity::kSmoke
      ? 0
      : gWorkerWorking
          ? WORKER_WALK_FRAME_COUNT +
                ((nowMs - gWorkStartedAt) / WORKER_FRAME_MS) % WORKER_WORK_FRAME_COUNT
          : (nowMs / walkFrameMs) % WORKER_WALK_FRAME_COUNT;
  const int16_t workerX = restingPose
      ? gWorkerBreakX : static_cast<int16_t>(gWorkerX + 0.5f);
  const int16_t workerY = restingPose
      ? gWorkerBreakY
      : static_cast<int16_t>(gWorkerY + 0.5f) + sceneYOffset;
  if (gWorkerBreakActive &&
      gWorkerBreakActivity == WorkerBreakActivity::kSleep) {
    drawWorkerLying(display, workerX, workerY, gWorkerFacingLeft);
    drawSleepZzz(display, workerX, workerY, nowMs);
  } else if (gWorkerBreakActive &&
             gWorkerBreakActivity == WorkerBreakActivity::kSit) {
    drawWorkerSitting(display, workerX, workerY, gWorkerFacingLeft, nowMs);
  } else {
    drawWorkerScaled(display, workerX, workerY, frame, gWorkerFacingLeft);
  }
  if (gWorkerBreakActive &&
      gWorkerBreakActivity == WorkerBreakActivity::kSmoke) {
    drawCigaretteBreak(display, workerX, workerY, gWorkerFacingLeft, nowMs);
  }
  drawCarriedSegment(display, workerX, workerY);
}

}  // namespace
}  // namespace worker_clock_saver
