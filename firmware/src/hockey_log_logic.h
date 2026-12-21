#pragma once

#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace hockey_log_logic {

inline void appendHockeyLogField(char* buffer, size_t bufferSize,
                                 const char* label, const char* value) {
  if (buffer == nullptr || bufferSize == 0 || value == nullptr || value[0] == '\0') return;
  const size_t used = strlen(buffer);
  if (used >= bufferSize - 1) return;
  snprintf(buffer + used, bufferSize - used, " %s%s",
           label != nullptr ? label : "", value);
}

inline void formatHockeySerialLog(char* buffer, size_t bufferSize,
                                  const char* state, const char* home,
                                  const char* away, int scoreHome, int scoreAway,
                                  const char* periodText, const char* statusText,
                                  const char* liveEvent, const char* penaltyText) {
  if (buffer == nullptr || bufferSize == 0) return;
  snprintf(buffer, bufferSize, "hockey: %s %s-%s %d:%d",
           state != nullptr ? state : "",
           home != nullptr ? home : "",
           away != nullptr ? away : "", scoreHome, scoreAway);
  appendHockeyLogField(buffer, bufferSize, "", periodText);
  appendHockeyLogField(buffer, bufferSize, "", statusText);
  appendHockeyLogField(buffer, bufferSize, "event=", liveEvent);
  appendHockeyLogField(buffer, bufferSize, "penalty=", penaltyText);
}

}  // namespace hockey_log_logic
