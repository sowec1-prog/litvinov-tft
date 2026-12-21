import re
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / "firmware" / "src" / "main.cpp").read_text(encoding="utf-8")
STREAM_LOGIC = (ROOT / "firmware" / "src" / "ota_stream_logic.h").read_text(encoding="utf-8")
WORKER_SOURCE = (ROOT / "firmware" / "src" / "worker_clock_saver.cpp").read_text(encoding="utf-8")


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

    def test_boot_reports_reset_hardware_display_and_worker_status(self):
        setup = function_body("void setup()")
        self.assertIn("resetReasonName(esp_reset_reason())", setup)
        self.assertIn("ESP.getChipModel()", setup)
        self.assertIn("psramFound()", setup)
        self.assertIn("[DISPLAY]", setup)
        self.assertIn("[RTOS]", setup)
        self.assertIn("[TIME] ntp=started", setup)

    def test_runtime_reports_wifi_time_and_remote_ota_outcomes(self):
        loop = function_body("void loop()")
        ota = function_body("void checkRemoteFirmwareUpdate(")
        self.assertIn("logWifiStateChange()", loop)
        self.assertIn("logTimeSyncIfReady()", loop)
        self.assertIn("[OTA] check=started", ota)
        self.assertIn("[OTA] check=current", ota)
        self.assertIn("[OTA] sha256=verified", ota)

    def test_remote_ota_waits_for_body_and_retries_stream_failures(self):
        ota = function_body("void checkRemoteFirmwareUpdate(")
        self.assertIn("remote_ota::readStreamFully", ota)
        self.assertIn("remote_ota::runWithRetries", ota)
        self.assertIn("stream->setTimeout(", SOURCE)
        self.assertNotIn("stream->readBytes(", ota)
        self.assertIn("stream->available()", SOURCE)
        self.assertIn("stream->connected()", SOURCE)
        self.assertIn("WiFi.setSleep(false)", SOURCE)
        self.assertIn("WiFi.setSleep(true)", SOURCE)
        self.assertIn("heap_caps_malloc", SOURCE)

    def test_remote_ota_failures_report_transport_and_resource_context(self):
        for value in (
            "http=", "content_length=", "available=", "connected=",
            "elapsed_ms=", "free_heap=", "free_psram=", "reason=%s"
        ):
            self.assertIn(value, SOURCE)
        for reason in ("peer-closed", "transport-error", "no-progress-timeout", "total-deadline"):
            self.assertIn(reason, STREAM_LOGIC)
        ota = function_body("void checkRemoteFirmwareUpdate(")
        self.assertIn("expected=%s actual=%s", ota)
        finalize = ota.index("if (!Update.end(true))")
        error_capture = ota.index("Update.errorString()", finalize)
        abort = ota.index("Update.abort()", finalize)
        self.assertLess(error_capture, abort)

    def test_worker_pause_transitions_are_serial_visible(self):
        self.assertIn('[WORKER] pause=start kind=%s duration_ms=%lu', WORKER_SOURCE)
        self.assertIn('[WORKER] pause=end kind=%s elapsed_ms=%lu', WORKER_SOURCE)
        self.assertIn(
            '[WORKER] pause=interrupted kind=%s elapsed_ms=%lu reason=minute-change',
            WORKER_SOURCE,
        )

    def test_sparta_diagnostic_bootstrap_profile_is_1_3_34(self):
        config = (ROOT / "firmware" / "platformio.ini").read_text(encoding="utf-8")
        lines = config.splitlines()
        marker = "[env:sparta-diagnostic-bootstrap]"
        self.assertIn(marker, lines, "missing diagnostic bootstrap build profile")
        section_index = lines.index(marker)
        profile_lines = []
        for line in lines[section_index + 1:]:
            if line.startswith("["):
                break
            profile_lines.append(line)
        profile = "\n".join(profile_lines)
        self.assertIn("extends = env:esp32-s3-devkitc-1-n16r8", profile)
        self.assertIn("TFT_REMOTE_UPDATE_CHANNEL", profile)
        self.assertIn("sparta", profile)
        self.assertIn("TFT_FIRMWARE_VERSION", profile)
        self.assertIn("1.3.34", profile)
        self.assertIn("TFT_WORKER_CLOCK_SCREENSAVER=1", profile)

    def test_serial_diagnostics_never_print_credentials(self):
        for line in SOURCE.splitlines():
            if "Serial." in line:
                for secret_name in (
                    "savedWifiSsid.c_str()", "savedWifiPassword.c_str()",
                    "OTA_PASSWORD,", "TFT_SETUP_AP_PASSWORD,"
                ):
                    self.assertNotIn(secret_name, line)


if __name__ == "__main__":
    unittest.main()
