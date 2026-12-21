#include "../src/hockey_log_logic.h"

#include <stdio.h>
#include <string.h>

int main() {
  char line[320];
  hockey_log_logic::formatHockeySerialLog(
      line, sizeof(line), "live", "VIT", "LIT", 2, 1,
      "3. TRETINA", "12:34", "GOOL: Petan", "2 min. Pláněk");
  const char* liveExpected =
      "hockey: live VIT-LIT 2:1 3. TRETINA 12:34 "
      "event=GOOL: Petan penalty=2 min. Pláněk";
  if (strcmp(line, liveExpected) != 0) {
    fprintf(stderr, "live log mismatch: <%s>\n", line);
    return 1;
  }

  hockey_log_logic::formatHockeySerialLog(
      line, sizeof(line), "scheduled", "LIT", "KOM", 0, 0,
      "", "18:00", "", "");
  const char* scheduledExpected = "hockey: scheduled LIT-KOM 0:0 18:00";
  if (strcmp(line, scheduledExpected) != 0) {
    fprintf(stderr, "scheduled log mismatch: <%s>\n", line);
    return 1;
  }

  puts("PASS: live and scheduled hockey logs include only populated fields");
  return 0;
}
