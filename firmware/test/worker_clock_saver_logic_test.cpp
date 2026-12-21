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

static_assert(chooseWorkerBreakActivity(0) == WorkerBreakActivity::kSleep,
              "the first two of ten buckets select sleep");
static_assert(chooseWorkerBreakActivity(1) == WorkerBreakActivity::kSleep,
              "sleep occupies twenty percent of break choices");
static_assert(chooseWorkerBreakActivity(2) == WorkerBreakActivity::kSmoke,
              "smoking starts at the third bucket");
static_assert(chooseWorkerBreakActivity(5) == WorkerBreakActivity::kSmoke,
              "smoking occupies forty percent of break choices");
static_assert(chooseWorkerBreakActivity(6) == WorkerBreakActivity::kSit,
              "sitting starts after the smoking buckets");
static_assert(chooseWorkerBreakActivity(9) == WorkerBreakActivity::kSit,
              "sitting occupies forty percent of break choices");
static_assert(chooseWorkerBreakActivity(10) == WorkerBreakActivity::kSleep,
              "break choice buckets repeat every ten values");
static_assert(workerBreakDurationMs(WorkerBreakActivity::kSmoke) == 20000,
              "cigarette break lasts at least twenty seconds");
static_assert(workerBreakDurationMs(WorkerBreakActivity::kSleep) == 0,
              "sleep has no timer and waits for a minute change");
static_assert(workerBreakDurationMs(WorkerBreakActivity::kSit) == 20000,
              "sitting lasts at least twenty seconds");
static_assert(!workerBreakExpired(WorkerBreakActivity::kSmoke, 19999),
              "smoking remains active just before twenty seconds");
static_assert(workerBreakExpired(WorkerBreakActivity::kSmoke, 20000),
              "smoking ends at twenty seconds");
static_assert(!workerBreakExpired(WorkerBreakActivity::kSit, 19999),
              "sitting remains active just before twenty seconds");
static_assert(workerBreakExpired(WorkerBreakActivity::kSit, 20000),
              "sitting ends at twenty seconds");
static_assert(!workerBreakExpired(WorkerBreakActivity::kSleep, 30000),
              "sleep does not end at the former thirty-second timeout");
static_assert(!workerBreakExpired(WorkerBreakActivity::kSleep, 3600000),
              "sleep remains until a minute change even after an hour");
