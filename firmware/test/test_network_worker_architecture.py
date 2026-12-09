import re
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "firmware" / "src" / "main.cpp").read_text(encoding="utf-8")


def function_body(signature):
    start = SOURCE.index(signature)
    opening = SOURCE.index("{", start)
    depth = 0
    for index in range(opening, len(SOURCE)):
        if SOURCE[index] == "{":
            depth += 1
        elif SOURCE[index] == "}":
            depth -= 1
            if depth == 0:
                return SOURCE[opening + 1:index]
    raise AssertionError(f"unterminated function: {signature}")


class NetworkWorkerArchitectureTests(unittest.TestCase):
    def test_ui_loop_never_waits_for_http_operations(self):
        loop = function_body("void loop()")
        for blocking_call in (
            ".GET()", "fetchSelectedSport()", "refreshSkyLocation()",
            "checkRemoteFirmwareUpdate("
        ):
            self.assertNotIn(blocking_call, loop)
        self.assertIn("processNetworkResults()", loop)
        self.assertIn("serviceNetworkRequests()", loop)

    def test_network_worker_does_not_touch_the_display(self):
        worker = function_body("void networkWorkerTask(")
        self.assertIn(".GET()", worker)
        self.assertIn("checkRemoteFirmwareUpdate(", worker)
        for display_access in ("drawScreen(", "tft.", "worker_clock_saver::draw"):
            self.assertNotIn(display_access, worker)
        self.assertRegex(SOURCE, r"xTaskCreatePinnedToCore\s*\(\s*networkWorkerTask")
        self.assertIn("NETWORK_WORKER_CORE = 0", SOURCE)

    def test_boot_prints_the_compiled_firmware_version_to_serial(self):
        setup = function_body("void setup()")
        self.assertRegex(
            setup,
            r'Serial\.begin\(115200\);\s*Serial\.printf\("Firmware version: %s\\n",\s*TFT_FIRMWARE_VERSION\);',
        )


if __name__ == "__main__":
    unittest.main()
