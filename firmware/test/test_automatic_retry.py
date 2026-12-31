from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "firmware" / "src" / "main.cpp").read_text(encoding="utf-8")


def body(signature):
    start = SOURCE.index(signature)
    opening = SOURCE.index("{", start)
    depth = 0
    for pos in range(opening, len(SOURCE)):
        depth += SOURCE[pos] == "{"
        depth -= SOURCE[pos] == "}"
        if depth == 0:
            return SOURCE[opening + 1:pos]
    raise AssertionError(f"unterminated function: {signature}")


class AutomaticRetryTests(unittest.TestCase):
    def test_clock_saver_wake_fetches_without_second_touch(self):
        wake = body("void handleTouch()")
        wake = wake.split("if (clockSaverActive) {", 1)[1].split("\n  if (screen == HOME)", 1)[0]
        self.assertIn("fetchSelectedSport()", wake)
        self.assertIn("lastPoll = millis()", wake)
        self.assertIn("needsRedraw = true", wake)

    def test_incomplete_response_queues_bounded_retry(self):
        apply = body("void applySportFetch(")
        self.assertIn('match.statusText == "ZKUSIM ZNOVU"', apply)
        self.assertIn("scheduleIncompleteHockeyRetry()", apply)
        self.assertIn("kIncompleteRetryMaxAttempts", SOURCE)

    def test_retry_has_separate_five_second_schedule(self):
        service = body("void serviceNetworkRequests()")
        self.assertIn("incompleteRetryPending", service)
        self.assertIn("incompleteRetryDueAt", service)
        schedule = body("void scheduleIncompleteHockeyRetry()")
        self.assertIn("kIncompleteRetryDelayMs", schedule)


if __name__ == "__main__":
    unittest.main()
