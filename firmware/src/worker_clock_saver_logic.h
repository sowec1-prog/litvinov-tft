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

}  // namespace worker_clock_saver
