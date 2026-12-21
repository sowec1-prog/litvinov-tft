#pragma once

#include <stdint.h>

namespace worker_clock_saver {

static constexpr uint8_t kDigitSegments[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66,
    0x6D, 0x7D, 0x07, 0x7F, 0x6F};

struct ClockMasks {
  uint8_t digit0;
  uint8_t digit1;
  uint8_t digit2;
  uint8_t digit3;
};

enum class TransferPhase : uint8_t {
  kIdle,
  kToCrateForPickup,
  kPickupAtCrate,
  kToSegment,
  kWorkAtSegment,
  kReturnToCrate,
  kDropAtCrate
};

constexpr TransferPhase startSegmentTransfer(bool segmentTurnsOn) {
  return segmentTurnsOn ? TransferPhase::kToCrateForPickup
                        : TransferPhase::kToSegment;
}

constexpr TransferPhase afterCratePickup() {
  return TransferPhase::kToSegment;
}

constexpr TransferPhase afterSegmentWork(bool segmentTurnsOn) {
  return segmentTurnsOn ? TransferPhase::kIdle : TransferPhase::kReturnToCrate;
}

constexpr TransferPhase afterSegmentWork(bool segmentTurnsOn,
                                         bool directTransfer) {
  return segmentTurnsOn ? TransferPhase::kIdle
      : (directTransfer ? TransferPhase::kToSegment
                        : TransferPhase::kReturnToCrate);
}

constexpr TransferPhase afterCrateDropoff() {
  return TransferPhase::kIdle;
}

constexpr uint8_t segmentMaskForDigit(uint8_t digit) {
  return digit < 10 ? kDigitSegments[digit] : 0;
}

constexpr ClockMasks masksForTime(uint8_t hours, uint8_t minutes) {
  return ClockMasks{
      segmentMaskForDigit(hours / 10),
      segmentMaskForDigit(hours % 10),
      segmentMaskForDigit(minutes / 10),
      segmentMaskForDigit(minutes % 10)};
}

constexpr uint8_t changedSegmentMask(uint8_t before, uint8_t after) {
  return before ^ after;
}

constexpr bool segmentTargetIsOn(uint8_t targetMask, uint8_t segment) {
  return segment < 7 && (targetMask & (1U << segment)) != 0;
}

constexpr bool segmentNeedsRemoval(uint8_t before, uint8_t after, uint8_t segment) {
  return segment < 7 && (before & (1U << segment)) != 0 &&
         (after & (1U << segment)) == 0;
}

constexpr bool segmentNeedsAddition(uint8_t before, uint8_t after, uint8_t segment) {
  return segment < 7 && (before & (1U << segment)) == 0 &&
         (after & (1U << segment)) != 0;
}

constexpr uint8_t countSegments(uint8_t mask) {
  return mask == 0 ? 0 : static_cast<uint8_t>((mask & 1U) + countSegments(mask >> 1));
}

constexpr uint8_t transitionRemovalCount(ClockMasks before, ClockMasks after) {
  return static_cast<uint8_t>(
      countSegments(before.digit0 & static_cast<uint8_t>(~after.digit0)) +
      countSegments(before.digit1 & static_cast<uint8_t>(~after.digit1)) +
      countSegments(before.digit2 & static_cast<uint8_t>(~after.digit2)) +
      countSegments(before.digit3 & static_cast<uint8_t>(~after.digit3)));
}

constexpr uint8_t transitionAdditionCount(ClockMasks before, ClockMasks after) {
  return static_cast<uint8_t>(
      countSegments(after.digit0 & static_cast<uint8_t>(~before.digit0)) +
      countSegments(after.digit1 & static_cast<uint8_t>(~before.digit1)) +
      countSegments(after.digit2 & static_cast<uint8_t>(~before.digit2)) +
      countSegments(after.digit3 & static_cast<uint8_t>(~before.digit3)));
}

enum class WorkerBreakActivity : uint8_t {
  kNone,
  kSmoke,
  kSleep,
  kSit
};

constexpr WorkerBreakActivity chooseWorkerBreakActivity(uint32_t randomValue) {
  return (randomValue % 10U) < 2U ? WorkerBreakActivity::kSleep
       : (randomValue % 10U) < 6U ? WorkerBreakActivity::kSmoke
                                  : WorkerBreakActivity::kSit;
}

constexpr uint32_t workerBreakDurationMs(WorkerBreakActivity activity) {
  return activity == WorkerBreakActivity::kSmoke ||
         activity == WorkerBreakActivity::kSit ? 20000U : 0U;
}

constexpr bool workerBreakExpired(WorkerBreakActivity activity,
                                  uint32_t elapsedMs) {
  return activity != WorkerBreakActivity::kSleep &&
         activity != WorkerBreakActivity::kNone &&
         elapsedMs >= workerBreakDurationMs(activity);
}

inline uint8_t pickVisibleSegmentSlot(ClockMasks masks, uint32_t randomValue) {
  const uint8_t digits[4] = {
      masks.digit0, masks.digit1, masks.digit2, masks.digit3};
  uint8_t visibleCount = 0;
  uint8_t horizontalCount = 0;
  for (uint8_t digit = 0; digit < 4; ++digit) {
    visibleCount = static_cast<uint8_t>(visibleCount + countSegments(digits[digit]));
    horizontalCount = static_cast<uint8_t>(horizontalCount +
        ((digits[digit] & 0x01U) != 0) + ((digits[digit] & 0x08U) != 0) +
        ((digits[digit] & 0x40U) != 0));
  }
  if (visibleCount == 0) return 0xFF;

  const bool hasHorizontal = horizontalCount != 0;
  const uint8_t candidateCount = hasHorizontal ? horizontalCount : visibleCount;
  uint8_t selected = static_cast<uint8_t>(randomValue % candidateCount);
  for (uint8_t digit = 0; digit < 4; ++digit) {
    for (uint8_t segment = 0; segment < 7; ++segment) {
      const bool horizontal = segment == 0 || segment == 3 || segment == 6;
      if ((digits[digit] & (1U << segment)) == 0 ||
          (hasHorizontal && !horizontal)) continue;
      if (selected == 0) return static_cast<uint8_t>(digit * 7 + segment);
      --selected;
    }
  }
  return 0xFF;
}

constexpr uint8_t kMaxClockSegments = 4 * 7;
struct SegmentTransferPlan {
  uint8_t slots[kMaxClockSegments];
  bool directAfter[kMaxClockSegments];
  uint8_t count;
  uint8_t directPairCount;
};

constexpr bool isHorizontalSegment(uint8_t segment) {
  return segment == 0 || segment == 3 || segment == 6;
}

constexpr bool directTransferCompatible(uint8_t sourceSlot,
                                        uint8_t targetSlot) {
  return isHorizontalSegment(sourceSlot % 7) ==
         isHorizontalSegment(targetSlot % 7);
}

inline SegmentTransferPlan buildSegmentTransferPlan(ClockMasks before,
                                                   ClockMasks after) {
  SegmentTransferPlan plan = {};
  uint8_t removals[kMaxClockSegments] = {};
  uint8_t additions[kMaxClockSegments] = {};
  bool removalPaired[kMaxClockSegments] = {};
  bool additionPaired[kMaxClockSegments] = {};
  uint8_t removalCount = 0;
  uint8_t additionCount = 0;
  for (uint8_t digit = 0; digit < 4; ++digit) {
    const uint8_t beforeMask = digit == 0 ? before.digit0 :
        digit == 1 ? before.digit1 : digit == 2 ? before.digit2 : before.digit3;
    const uint8_t afterMask = digit == 0 ? after.digit0 :
        digit == 1 ? after.digit1 : digit == 2 ? after.digit2 : after.digit3;
    for (uint8_t segment = 0; segment < 7; ++segment) {
      const uint8_t slot = digit * 7 + segment;
      if (segmentNeedsRemoval(beforeMask, afterMask, segment))
        removals[removalCount++] = slot;
      if (segmentNeedsAddition(beforeMask, afterMask, segment))
        additions[additionCount++] = slot;
    }
  }

  for (uint8_t removal = 0; removal < removalCount; ++removal) {
    for (uint8_t addition = 0; addition < additionCount; ++addition) {
      if (additionPaired[addition] ||
          !directTransferCompatible(removals[removal], additions[addition]))
        continue;
      removalPaired[removal] = true;
      additionPaired[addition] = true;
      plan.slots[plan.count] = removals[removal];
      plan.directAfter[plan.count] = true;
      ++plan.count;
      plan.slots[plan.count++] = additions[addition];
      ++plan.directPairCount;
      break;
    }
  }

  for (uint8_t removal = 0; removal < removalCount; ++removal) {
    if (!removalPaired[removal])
      plan.slots[plan.count++] = removals[removal];
  }
  for (uint8_t addition = 0; addition < additionCount; ++addition) {
    if (!additionPaired[addition])
      plan.slots[plan.count++] = additions[addition];
  }
  return plan;
}

inline bool directTransferTargetsKeepOrientation(
    const SegmentTransferPlan& plan) {
  for (uint8_t index = 0; index < plan.count; ++index) {
    if (plan.directAfter[index] &&
        (index + 1 >= plan.count ||
         !directTransferCompatible(plan.slots[index], plan.slots[index + 1])))
      return false;
  }
  return true;
}

}  // namespace worker_clock_saver
