#pragma once

#include <stddef.h>
#include <stdint.h>

namespace remote_ota {

enum class ReadFailure : uint8_t {
  kComplete,
  kDisconnected,
  kTransportError,
  kNoProgressTimeout,
  kTotalTimeout,
  kInvalidRead
};

struct ReadResult {
  ReadFailure reason;
  size_t received;
  int finalAvailable;
  bool connected;
  uint32_t elapsedMs;
  uint32_t noProgressMs;
};

inline const char* readFailureName(ReadFailure reason) {
  switch (reason) {
    case ReadFailure::kComplete: return "complete";
    case ReadFailure::kDisconnected: return "peer-closed";
    case ReadFailure::kTransportError: return "transport-error";
    case ReadFailure::kNoProgressTimeout: return "no-progress-timeout";
    case ReadFailure::kTotalTimeout: return "total-deadline";
    case ReadFailure::kInvalidRead: return "invalid-read";
  }
  return "unknown";
}

template <typename Stream, typename Clock, typename Yield>
ReadResult readStreamFully(Stream& stream, uint8_t* destination,
                           size_t expected, size_t chunkCapacity,
                           uint32_t noProgressTimeoutMs,
                           uint32_t totalTimeoutMs, Clock clock, Yield yield) {
  const uint32_t startedAt = clock();
  uint32_t lastProgressAt = startedAt;
  ReadResult result = {ReadFailure::kComplete, 0, 0, stream.connected(), 0, 0};

  if (destination == nullptr || chunkCapacity == 0) {
    result.reason = ReadFailure::kInvalidRead;
    result.connected = stream.connected();
    return result;
  }

  while (result.received < expected) {
    result.finalAvailable = stream.available();
    result.connected = stream.connected();
    if (result.finalAvailable < 0) {
      result.reason = ReadFailure::kTransportError;
      break;
    }
    if (result.finalAvailable > 0) {
      size_t requested = static_cast<size_t>(result.finalAvailable);
      if (requested > chunkCapacity) requested = chunkCapacity;
      const size_t remaining = expected - result.received;
      if (requested > remaining) requested = remaining;
      const int count = stream.read(destination + result.received, requested);
      if (count > 0) {
        if (static_cast<size_t>(count) > requested) {
          result.reason = ReadFailure::kInvalidRead;
          break;
        }
        result.received += static_cast<size_t>(count);
        lastProgressAt = clock();
        continue;
      }
      if (!result.connected) {
        result.reason = ReadFailure::kDisconnected;
        break;
      }
    } else if (!result.connected) {
      result.reason = ReadFailure::kDisconnected;
      break;
    }

    const uint32_t now = clock();
    if (now - startedAt >= totalTimeoutMs) {
      result.reason = ReadFailure::kTotalTimeout;
      break;
    }
    if (now - lastProgressAt >= noProgressTimeoutMs) {
      result.reason = ReadFailure::kNoProgressTimeout;
      break;
    }
    yield(5);
  }

  if (result.received == expected) result.reason = ReadFailure::kComplete;
  result.elapsedMs = clock() - startedAt;
  result.noProgressMs = clock() - lastProgressAt;
  return result;
}

template <typename Attempt, typename Backoff>
bool runWithRetries(uint8_t maxAttempts, Attempt attempt, Backoff backoff) {
  for (uint16_t index = 1; index <= maxAttempts; ++index) {
    const uint8_t attemptNumber = static_cast<uint8_t>(index);
    if (attempt(attemptNumber)) return true;
    if (index < maxAttempts) backoff(attemptNumber);
  }
  return false;
}

}  // namespace remote_ota
