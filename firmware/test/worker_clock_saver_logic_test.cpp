#include "../src/worker_clock_saver_logic.h"

using namespace worker_clock_saver;

static_assert(segmentMaskForDigit(0) == 0x3F, "zero uses six outer segments");
static_assert(segmentMaskForDigit(1) == 0x06, "one uses its two right segments");
static_assert(segmentMaskForDigit(8) == 0x7F, "eight uses all seven segments");
static_assert(segmentMaskForDigit(10) == 0, "invalid digits render blank");

constexpr ClockMasks sampleTime = masksForTime(23, 59);
static_assert(sampleTime.digit0 == segmentMaskForDigit(2), "hours tens are correct");
static_assert(sampleTime.digit1 == segmentMaskForDigit(3), "hours ones are correct");
static_assert(sampleTime.digit2 == segmentMaskForDigit(5), "minutes tens are correct");
static_assert(sampleTime.digit3 == segmentMaskForDigit(9), "minutes ones are correct");

static_assert(changedSegmentMask(0x7F, 0x3F) == 0x40,
              "eight to zero changes only the middle segment");
static_assert(segmentTargetIsOn(0x6D, 3), "new segments turn on after repair");
static_assert(!segmentTargetIsOn(0x6D, 1), "removed segments turn off after repair");

constexpr ClockMasks midnightMasks = masksForTime(0, 0);
static_assert(segmentNeedsRemoval(segmentMaskForDigit(2), segmentMaskForDigit(0), 6),
              "old segments are carried back to the crate");
static_assert(segmentNeedsAddition(segmentMaskForDigit(2), segmentMaskForDigit(0), 2),
              "new segments are fetched from the crate");
static_assert(transitionRemovalCount(sampleTime, midnightMasks) == 4,
              "23:59 to 00:00 returns four old segments to the crate");
static_assert(transitionAdditionCount(sampleTime, midnightMasks) == 7,
              "23:59 to 00:00 carries seven new segments from the crate");

static_assert(startSegmentTransfer(true) == TransferPhase::kToCrateForPickup,
              "new segment tasks start at the crate");
static_assert(startSegmentTransfer(false) == TransferPhase::kToSegment,
              "removed segments are collected at their display position");
static_assert(afterCratePickup() == TransferPhase::kToSegment,
              "picked-up segments travel to the display");
static_assert(afterSegmentWork(true, false) == TransferPhase::kIdle,
              "installed segments finish the task");
static_assert(afterSegmentWork(false, false) == TransferPhase::kReturnToCrate,
              "unpaired removed segments return to the crate");
static_assert(afterSegmentWork(false, true) == TransferPhase::kToSegment,
              "compatible removed segments travel straight to the next position");
static_assert(afterCrateDropoff() == TransferPhase::kIdle,
              "returned segments finish the task");

constexpr SegmentTransferPlan compatibleTransfer = buildSegmentTransferPlan(
    ClockMasks{0x01, 0x00, 0x00, 0x00},
    ClockMasks{0x08, 0x00, 0x00, 0x00});
static_assert(compatibleTransfer.count == 2 &&
              compatibleTransfer.directPairCount == 1,
              "same-orientation removed and added segments are paired");
static_assert(compatibleTransfer.slots[0] == 0 &&
              compatibleTransfer.slots[1] == 3 &&
              compatibleTransfer.directAfter[0],
              "a direct transfer places its compatible destination next");

constexpr SegmentTransferPlan incompatibleTransfer = buildSegmentTransferPlan(
    ClockMasks{0x02, 0x00, 0x00, 0x00},
    ClockMasks{0x01, 0x00, 0x00, 0x00});
static_assert(incompatibleTransfer.count == 2 &&
              incompatibleTransfer.directPairCount == 0 &&
              !incompatibleTransfer.directAfter[0],
              "horizontal and vertical segments must use the crate");

constexpr SegmentTransferPlan rolloverTransfer = buildSegmentTransferPlan(
    masksForTime(19, 59), masksForTime(20, 0));
static_assert(rolloverTransfer.directPairCount == 4,
              "19:59 to 20:00 uses four direct compatible transfers");
static_assert(directTransferTargetsKeepOrientation(rolloverTransfer),
              "every planned direct transfer preserves segment orientation");
