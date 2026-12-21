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

static_assert(directTransferCompatible(0, 3),
              "horizontal segments can transfer directly");
static_assert(!directTransferCompatible(1, 0),
              "horizontal and vertical segments must use the crate");

static_assert(chooseWorkerBreakActivity(0) == WorkerBreakActivity::kSmoke,
              "break choice zero preserves the cigarette break");
static_assert(chooseWorkerBreakActivity(1) == WorkerBreakActivity::kSleep,
              "break choice one selects sleep");
static_assert(chooseWorkerBreakActivity(2) == WorkerBreakActivity::kSit,
              "break choice two selects sitting");
static_assert(chooseWorkerBreakActivity(3) == WorkerBreakActivity::kSmoke,
              "break choices wrap evenly across all three activities");
static_assert(workerBreakDurationMs(WorkerBreakActivity::kSmoke) == 6000,
              "existing cigarette break duration is preserved");
static_assert(workerBreakDurationMs(WorkerBreakActivity::kSleep) == 30000,
              "sleep is capped at thirty seconds");
static_assert(!workerBreakExpired(WorkerBreakActivity::kSleep, 29999),
              "sleep remains active just before its cap");
static_assert(workerBreakExpired(WorkerBreakActivity::kSleep, 30000),
              "sleep ends exactly at its thirty-second cap");
