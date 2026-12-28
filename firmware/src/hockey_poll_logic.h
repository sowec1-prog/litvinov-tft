#pragma once

#include <stdint.h>

namespace hockey_poll_logic {

// Keep the final score on screen before asking the server for the next fixture.
constexpr uint32_t kFinishedHoldMs = 5UL * 60UL * 1000UL;
// A late first fetch must not start a second five-minute hold.
constexpr uint32_t finishedElapsedMs(int64_t serverEpoch, int64_t untilEpoch) {
  return serverEpoch <= 0 || untilEpoch <= 0 || untilEpoch > serverEpoch + 300
      ? 0U : untilEpoch <= serverEpoch
          ? kFinishedHoldMs
          : static_cast<uint32_t>((300 - (untilEpoch - serverEpoch)) * 1000);
}

constexpr bool finishedRefreshDue(bool finished, bool timerStarted, uint32_t elapsedMs) {
  return finished && timerStarted && elapsedMs >= kFinishedHoldMs;
}

static constexpr uint32_t kLivePollIntervalMs = 5000U;
static constexpr uint32_t kMatchDayPollIntervalMs = 30000U;
static constexpr uint32_t kInitialPollIntervalMs = 30000U;
static constexpr uint32_t kIdlePollIntervalMs = 30UL * 60UL * 1000UL;

constexpr uint32_t hockeyPollIntervalMs(bool hasData, bool isLive,
                                        bool isScheduledMatchDay) {
  return !hasData ? kInitialPollIntervalMs
       : isLive ? kLivePollIntervalMs
       : isScheduledMatchDay ? kMatchDayPollIntervalMs
                            : kIdlePollIntervalMs;
}

constexpr bool sportPollDue(bool hasPreviousPoll, uint32_t elapsedMs,
                            uint32_t intervalMs) {
  return !hasPreviousPoll || elapsedMs >= intervalMs;
}

constexpr bool finishedPollDue(bool finished, bool timerStarted,
                               uint32_t elapsedSinceFinished,
                               bool hasPreviousPoll, uint32_t elapsedSincePoll,
                               uint32_t intervalMs) {
  return (!finished || finishedRefreshDue(finished, timerStarted, elapsedSinceFinished)) &&
      sportPollDue(hasPreviousPoll, elapsedSincePoll, intervalMs);
}

constexpr bool sameLocalCalendarDay(int firstYear, int firstDayOfYear,
                                    int secondYear, int secondDayOfYear) {
  return firstYear == secondYear && firstDayOfYear == secondDayOfYear;
}

}  // namespace hockey_poll_logic
