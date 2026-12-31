from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
MAIN = (ROOT / 'firmware/src/main.cpp').read_text(encoding='utf-8')
CONFIG = (ROOT / 'firmware/platformio.ini').read_text(encoding='utf-8')


class HttpRecoveryTests(unittest.TestCase):
    def test_sport_worker_waits_for_wifi_before_each_request_without_blocking_ui(self):
        worker = MAIN.split('void networkWorkerTask(void* parameter) {', 1)[1].split('\nbool setupNetworkWorker()', 1)[0]
        self.assertIn('WiFi.status() == WL_CONNECTED', worker)
        self.assertIn('WIFI_WAIT_TIMEOUT_MS', worker)
        self.assertLess(worker.index('WiFi.status() == WL_CONNECTED'), worker.index('http.begin('))
        self.assertIn('vTaskDelay(', worker)
        self.assertIn('HTTP_REQUEST_TIMEOUT_MS', worker)
        self.assertIn('http.setConnectTimeout(HTTP_REQUEST_TIMEOUT_MS)', worker)

    def test_timeout_or_429_retries_three_times_with_two_second_pause(self):
        worker = MAIN.split('void networkWorkerTask(void* parameter) {', 1)[1].split('\nbool setupNetworkWorker()', 1)[0]
        self.assertIn('HTTP_REQUEST_ATTEMPTS', worker)
        self.assertIn('HTTP_RETRY_PAUSE_MS', worker)
        self.assertIn('HTTPC_ERROR_READ_TIMEOUT', worker)
        self.assertIn('429', worker)
        self.assertIn('http.GET()', worker)
        self.assertIn('elapsed_ms=', worker)
        self.assertIn('result=', worker)
        self.assertIn('attempt=', worker)
        self.assertRegex(MAIN, r'HTTP_REQUEST_TIMEOUT_MS\s*=\s*30000')
        self.assertRegex(MAIN, r'WIFI_WAIT_TIMEOUT_MS\s*=\s*15000')
        self.assertRegex(MAIN, r'HTTP_RETRY_PAUSE_MS\s*=\s*2000')
        self.assertRegex(MAIN, r'HTTP_REQUEST_ATTEMPTS\s*=\s*3')

    def test_wifi_failure_does_not_replace_match_with_api_error(self):
        handler = MAIN.split('void processNetworkResults() {', 1)[1].split('\nvoid serviceNetworkRequests()', 1)[0]
        self.assertIn('sportFetchPending = true', handler)
        self.assertIn('HTTP_WIFI_UNAVAILABLE', handler)

    def test_sparta_version_advances_without_replacing_other_profiles(self):
        self.assertIn('TFT_FIRMWARE_VERSION=\\"1.3.42\\"', CONFIG)
        self.assertIn('TFT_FIRMWARE_VERSION=\\"1.3.34\\"', CONFIG)
        self.assertIn('TFT_FIRMWARE_VERSION=\\"1.3.12\\"', CONFIG)


if __name__ == '__main__':
    unittest.main()
