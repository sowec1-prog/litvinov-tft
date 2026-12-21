#include "../src/hockey_poll_logic.h"

using namespace hockey_poll_logic;

static_assert(hockeyPollIntervalMs(false, false, false) == kInitialPollIntervalMs,
              "missing initial hockey data is retried after thirty seconds");
static_assert(hockeyPollIntervalMs(true, true, false) == kLivePollIntervalMs,
              "live hockey keeps the existing five-second poll interval");
static_assert(hockeyPollIntervalMs(true, false, true) == kMatchDayPollIntervalMs,
              "a scheduled match is checked every thirty seconds on match day");
static_assert(hockeyPollIntervalMs(true, false, false) == kIdlePollIntervalMs,
              "days without a match and finished games use thirty minutes");
static_assert(sportPollDue(false, 0, kIdlePollIntervalMs),
              "the first data fetch is immediate even with a long idle interval");
static_assert(!sportPollDue(true, kIdlePollIntervalMs - 1, kIdlePollIntervalMs),
              "subsequent idle fetches wait for the full thirty-minute interval");
static_assert(sportPollDue(true, kIdlePollIntervalMs, kIdlePollIntervalMs),
              "subsequent idle fetches run at thirty minutes");

static_assert(sameLocalCalendarDay(126, 364, 126, 364),
              "a scheduled start on the current local date is match day");
static_assert(!sameLocalCalendarDay(126, 364, 127, 0),
              "the match-day flag changes at midnight across a year boundary");
static_assert(hockeyPollIntervalMs(
                  true, false, sameLocalCalendarDay(126, 364, 127, 0)) ==
                  kIdlePollIntervalMs,
              "the day before a match keeps the thirty-minute interval");
static_assert(hockeyPollIntervalMs(
                  true, false, sameLocalCalendarDay(127, 0, 127, 0)) ==
                  kMatchDayPollIntervalMs,
              "after midnight on match day polling changes to thirty seconds");
static_assert(!sameLocalCalendarDay(124, 59, 124, 60),
              "the match-day flag changes across consecutive local dates");
