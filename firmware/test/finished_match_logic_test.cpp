#include "../src/hockey_poll_logic.h"
using namespace hockey_poll_logic;

static_assert(kFinishedHoldMs == 5UL * 60UL * 1000UL, "hold result for five minutes");
static_assert(!finishedRefreshDue(false, true, kFinishedHoldMs), "only finished hockey triggers refresh");
static_assert(!finishedRefreshDue(true, false, kFinishedHoldMs), "no uninitialized timer");
static_assert(!finishedRefreshDue(true, true, kFinishedHoldMs - 1), "do not refresh early");
static_assert(finishedRefreshDue(true, true, kFinishedHoldMs), "fetch next match at expiry");
static_assert(finishedRefreshDue(true, true, kFinishedHoldMs + 1), "late loop still fetches");
static_assert(finishedRefreshDue(true, true, uint32_t(0x10U - 0xfff00000U)),
              "millis rollover uses unsigned elapsed arithmetic");
static_assert(!finishedPollDue(true, true, 299999, true, 999999, 30000), "hold blocks polls");
static_assert(finishedPollDue(true, true, 300000, true, 30000, 30000), "first refresh at five minutes");
static_assert(!finishedPollDue(true, true, 300001, true, 0, 30000), "retry is rate-limited");
static_assert(finishedPollDue(true, true, 330000, true, 30000, 30000), "retry after 30 seconds");
static_assert(finishedPollDue(false, false, 0, true, 30000, 30000), "regular polling unaffected");
int main() { return 0; }

static_assert(hockey_poll_logic::finishedElapsedMs(1000, 1300) == 0, "fresh finish");
static_assert(hockey_poll_logic::finishedElapsedMs(1150, 1300) == 150000, "late arrival");
static_assert(hockey_poll_logic::finishedElapsedMs(1300, 1300) == 300000, "expired");
static_assert(hockey_poll_logic::finishedElapsedMs(0, 0) == 0, "legacy API");
