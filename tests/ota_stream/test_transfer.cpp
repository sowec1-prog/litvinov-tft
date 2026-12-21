#include "ota_stream_logic.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

class FakeStream {
public:
  FakeStream(const std::vector<uint8_t>& bytes, uint32_t* now,
             uint32_t readyAt, size_t maxChunk, bool connected = true,
             uint32_t gapAfterReadMs = 0)
      : bytes_(bytes), now_(now), maxChunk_(maxChunk),
        connected_(connected), gapAfterReadMs_(gapAfterReadMs),
        nextAvailableAt_(readyAt) {}

  int available() const {
    if (!connected_ || *now_ < nextAvailableAt_) return 0;
    return static_cast<int>(std::min(maxChunk_, bytes_.size() - offset_));
  }

  int read(uint8_t* out, size_t capacity) {
    const int avail = available();
    if (avail <= 0) return -1;
    const size_t count = std::min(capacity, static_cast<size_t>(avail));
    std::memcpy(out, bytes_.data() + offset_, count);
    offset_ += count;
    nextAvailableAt_ = *now_ + gapAfterReadMs_;
    return static_cast<int>(count);
  }

  bool connected() const { return connected_; }

private:
  const std::vector<uint8_t>& bytes_;
  uint32_t* now_;
  size_t maxChunk_;
  size_t offset_ = 0;
  bool connected_;
  uint32_t gapAfterReadMs_;
  uint32_t nextAvailableAt_;
};

int main() {
  const std::vector<uint8_t> payload = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
  uint32_t now = 0;
  FakeStream delayed(payload, &now, 1500, 3);
  uint8_t received[13] = {};
  auto read = remote_ota::readStreamFully(
      delayed, received, sizeof(received), 4, 4000, 7000,
      [&now]() { return now; }, [&now](uint32_t ms) { now += ms; });
  assert(read.reason == remote_ota::ReadFailure::kComplete);
  assert(read.received == payload.size());
  assert(read.elapsedMs >= 1500);
  assert(std::memcmp(received, payload.data(), payload.size()) == 0);

  now = 0;
  FakeStream disconnected(payload, &now, 0, 4, false);
  auto closed = remote_ota::readStreamFully(
      disconnected, received, sizeof(received), 4, 250, 1000,
      [&now]() { return now; }, [&now](uint32_t ms) { now += ms; });
  assert(closed.reason == remote_ota::ReadFailure::kDisconnected);
  assert(closed.received == 0);

  now = 0;
  FakeStream stalled(payload, &now, 10000, 4, true);
  auto timeout = remote_ota::readStreamFully(
      stalled, received, sizeof(received), 4, 250, 1000,
      [&now]() { return now; }, [&now](uint32_t ms) { now += ms; });
  assert(timeout.reason == remote_ota::ReadFailure::kNoProgressTimeout);
  assert(timeout.elapsedMs == 250);

  now = 0;
  FakeStream paced(payload, &now, 0, 1, true, 25);
  auto totalDeadline = remote_ota::readStreamFully(
      paced, received, sizeof(received), 4, 1000, 100,
      [&now]() { return now; }, [&now](uint32_t ms) { now += ms; });
  assert(totalDeadline.reason == remote_ota::ReadFailure::kTotalTimeout);
  assert(totalDeadline.received > 0);
  assert(totalDeadline.received < payload.size());
  assert(totalDeadline.elapsedMs == 100);

  int attempts = 0;
  int backoffs = 0;
  const bool recovered = remote_ota::runWithRetries(
      3, [&attempts](uint8_t attempt) { ++attempts; return attempt == 3; },
      [&backoffs](uint8_t failedAttempt) { backoffs += failedAttempt; });
  assert(recovered);
  assert(attempts == 3);
  assert(backoffs == 3);

  attempts = 0;
  const bool exhausted = remote_ota::runWithRetries(
      3, [&attempts](uint8_t) { ++attempts; return false; },
      [](uint8_t) {});
  assert(!exhausted);
  assert(attempts == 3);
  return 0;
}
