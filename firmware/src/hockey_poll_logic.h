#pragma once

#include <stdint.h>

namespace hockey_poll_logic {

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

constexpr bool sameLocalCalendarDay(int firstYear, int firstDayOfYear,
                                    int secondYear, int secondDayOfYear) {
  return firstYear == secondYear && firstDayOfYear == secondDayOfYear;
}

}  // namespace hockey_poll_logic
