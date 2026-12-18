#!/usr/bin/env python3
"""Compile the actual thermostat/network modules, run against local POSIX sockets.

Wi-Fi, clock and heap have test adapters. Does not test lwIP, radio, GPIOs or display.
Uses local TCP 8080 / UDP 42223; stop other services on these ports before running.
"""
import http.client
import json
from pathlib import Path
import select
import socket
import struct
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOST = Path(__file__).resolve().parent


class ServiceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Fail before starting if another local service owns either port.
        for kind, port in [(socket.SOCK_STREAM, 8080), (socket.SOCK_DGRAM, 42223)]:
            with socket.socket(socket.AF_INET, kind) as probe:
                probe.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                probe.bind(("0.0.0.0", port))
        cls.temp = tempfile.TemporaryDirectory(prefix="sepp-host-")
        cls.addClassCleanup(cls.temp.cleanup)
        cls.binary = str(Path(cls.temp.name) / "sepp-test")
        subprocess.run([
            "g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pthread",
            '-DSEPP_WIFI_SSID="host-test"', '-DSEPP_WIFI_PASSWORD=""',
            "-I", str(HOST / "stubs"), "-I", str(ROOT / "include"), "-I", str(ROOT / "src"),
            str(HOST / "runner.cpp"), str(ROOT / "src/thermostat.cpp"),
            str(ROOT / "src/fault_simulation.cpp"),
            str(ROOT / "src/network.cpp"), str(ROOT / "src/diagnostics.cpp"), "-o", cls.binary,
        ], check=True)
        cls.server = subprocess.Popen([cls.binary], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                      text=True, bufsize=1)
        cls.addClassCleanup(cls.stop_server)
        if not select.select([cls.server.stdout], [], [], 5)[0]:
            raise RuntimeError("Host server failed to start")
        if cls.server.stdout.readline().strip() != "READY":
            raise RuntimeError("Host server exited before readiness")

    @classmethod
    def stop_server(cls):
        if cls.server.poll() is None:
            cls.server.stdin.write("q")
            cls.server.stdin.flush()
            try:
                cls.server.wait(timeout=3)
            except subprocess.TimeoutExpired:
                cls.server.kill()
                cls.server.wait()
        cls.server.stdin.close()
        cls.server.stdout.close()

    def http(self, path, method="GET"):
        connection = http.client.HTTPConnection("127.0.0.1", 8080, timeout=2)
        try:
            connection.request(method, path)
            response = connection.getresponse()
            body = response.read()
            self.assertEqual(len(body), int(response.getheader("Content-Length")))
            return response.status, body
        finally:
            connection.close()

    def raw_http(self, request):
        with socket.create_connection(("127.0.0.1", 8080), timeout=2) as client:
            client.sendall(request)
            data = b""
            while True:
                block = client.recv(4096)
                if not block:
                    return data
                data += block
                # Oversized requests may be reset on close while unread input remains.
                # Honor Content-Length rather than waiting for EOF after a complete reply.
                if b"\r\n\r\n" in data:
                    header, body = data.split(b"\r\n\r\n", 1)
                    for line in header.split(b"\r\n"):
                        if line.lower().startswith(b"content-length:"):
                            if len(body) >= int(line.split(b":", 1)[1]):
                                return data

    def udp(self, payload):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as client:
            client.settimeout(2)
            client.sendto(payload, ("127.0.0.1", 42223))
            data, peer = client.recvfrom(2048)
            self.assertEqual(peer, ("127.0.0.1", 42223))
            self.assertLessEqual(len(data), 1536)
            return data

    def status(self):
        code, data = self.http("/status")
        self.assertEqual(code, 200)
        return json.loads(data)

    def test_http_poll_reuse_framing_idle_timeout_and_cleanup(self):
        subprocess.run([self.binary, "--poll-only"], check=True, timeout=5)

    def test_control_encoder_reconnect_schedule_and_web_client_deadlines(self):
        subprocess.run([self.binary, "--logic-only"], check=True)

    def test_http_endpoints_and_methods(self):
        code, body = self.http("/")
        self.assertEqual(code, 200)
        self.assertIn(b"SEPP-SmartThermostat", body)
        self.assertEqual(self.http("/health"), (200, b"OK\n"))
        self.assertEqual(self.http("/health?probe=1"), (200, b"OK\n"))
        self.assertEqual(self.http("/missing")[0], 404)
        self.assertEqual(self.http("/status", "POST")[0], 405)

    def test_status_fields(self):
        status = self.status()
        self.assertEqual(status["device_name"], "SEPP-SmartThermostat")
        self.assertEqual(status["firmware_version"], "0.3.2")
        self.assertEqual(status["current_temperature"], 20.5)
        self.assertEqual(status["target_temperature"], 21.0)
        self.assertEqual(status["heating_state"], "HEATING")
        self.assertTrue(status["wifi_connected"])
        for key in ["uptime_s", "free_heap_bytes", "tcp_requests", "udp_packets",
                    "last_http_response_us", "max_udp_processing_us", "max_loop_us",
                    "min_free_heap_bytes", "largest_free_block_bytes", "loop_stack_min_bytes",
                    "tcp_accept_errors", "tcp_timeouts", "tcp_active", "max_network_us"]:
            self.assertIsInstance(status[key], int)
        self.assertRegex(status['boot_id'], r'^[0-9a-f]{16}$')
        self.assertEqual(status['reset_reason'], 'POWERON')
        self.assertLessEqual(status['min_free_heap_bytes'], status['free_heap_bytes'])

    def test_udp_commands_empty_and_binary_echo(self):
        self.assertEqual(self.udp(b"PING"), b"PONG\n")
        self.assertEqual(self.udp(b"PING\r\n"), b"PONG\n")
        self.assertEqual(self.udp(b""), b"SEPP UDP OK\n")
        self.assertEqual(self.udp(b"hello\x00world"), b"ECHO hello\x00world")
        self.assertEqual(json.loads(self.udp(b"STATUS\n"))["current_temperature"], 20.5)

    def test_udp_bounds_and_truncation(self):
        self.assertEqual(self.udp(b"x" * 128), b"ECHO " + b"x" * 64)
        self.assertEqual(self.udp(b"x" * 129), b"TOO_LARGE\n")
        self.assertEqual(self.udp(b"x" * 4096), b"TOO_LARGE\n")
        self.assertEqual(self.udp(b"PING"), b"PONG\n")

    def test_http_malformed_and_oversized_headers(self):
        self.assertIn(b"400 Bad Request", self.raw_http(b"garbage\r\n\r\n"))
        self.assertIn(b"400 Bad Request", self.raw_http(b"GET /\x00 HTTP/1.1\r\n\r\n"))
        self.assertIn(b"431 Request Header Fields Too Large",
                      self.raw_http(b"GET / HTTP/1.1\r\nX: " + b"x" * 750))
        self.assertEqual(self.http("/health")[0], 200)

    def test_partial_http_and_udp_concurrently(self):
        with socket.create_connection(("127.0.0.1", 8080), timeout=3) as client:
            client.sendall(b"GET /health HTTP/1.1\r\n")
            self.assertEqual(self.udp(b"PING"), b"PONG\n")
            client.sendall(b"Host: localhost\r\n\r\n")
            self.assertIn(b"200 OK", client.recv(4096))

    def test_idle_client_timeout(self):
        with socket.create_connection(("127.0.0.1", 8080), timeout=3) as client:
            client.sendall(b"GET ")
            self.assertEqual(self.http("/health")[0], 200)
            self.assertEqual(client.recv(1), b"")

    def test_counters_and_diagnostics(self):
        before = self.status()
        self.udp(b"PING")
        after = self.status()
        self.assertGreater(after["tcp_requests"], before["tcp_requests"])
        self.assertGreater(after["tcp_responses"], before["tcp_responses"])
        self.assertGreater(after["udp_packets"], before["udp_packets"])
        self.assertGreater(after["udp_responses"], before["udp_responses"])
        self.assertGreater(after["max_loop_us"], 0)

    def test_empty_clients_expire_while_udp_remains_available(self):
        before = json.loads(self.udp(b'STATUS'))
        clients = [socket.create_connection(('127.0.0.1', 8080), timeout=2) for _ in range(3)]
        try:
            time.sleep(0.05)
            during = json.loads(self.udp(b'STATUS'))
            self.assertEqual(during['tcp_active'], 3)
            self.assertEqual(self.udp(b'PING'), b'PONG\n')
            time.sleep(0.65)
            for client in clients:
                self.assertEqual(client.recv(1), b'')
            after = self.status()
            self.assertGreaterEqual(after['tcp_timeouts'], before['tcp_timeouts'] + 3)
            self.assertEqual(after['boot_id'], before['boot_id'])
            self.assertEqual(after['target_temperature'], before['target_temperature'])
        finally:
            for client in clients:
                client.close()

    def test_reset_connections_do_not_reset_thermostat_or_listener(self):
        before = self.status()
        for index in range(100):
            with socket.create_connection(('127.0.0.1', 8080), timeout=2) as client:
                client.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
            if index % 20 == 0:
                self.assertEqual(self.udp(b'PING'), b'PONG\n')
            time.sleep(0.002)
        after = self.status()
        self.assertEqual(after['boot_id'], before['boot_id'])
        self.assertEqual(after['target_temperature'], before['target_temperature'])
        self.assertEqual(after['service_starts'], before['service_starts'])
        self.assertGreaterEqual(after['uptime_s'], before['uptime_s'])

    def command(self, command):
        self.server.stdin.write(command)
        self.server.stdin.flush()
        self.assertTrue(select.select([self.server.stdout], [], [], 3)[0])
        self.assertEqual(self.server.stdout.readline().strip(), "ACK")

    def test_simulation_keeps_udp_and_local_control_available(self):
        before = self.status()
        self.command("f")
        try:
            self.command("+")
            for path in ["/", "/health", "/status"]:
                self.assertEqual(self.http(path)[0], 503)
            self.assertEqual(self.udp(b"PING"), b"PONG\n")
            during = json.loads(self.udp(b"STATUS"))
            self.assertEqual(during["target_temperature"], before["target_temperature"] + 0.5)
            self.assertTrue(during["wifi_connected"])
        finally:
            self.command("-")
            self.command("r")
        self.assertEqual(self.status()["boot_id"], before["boot_id"])

    def test_brief_disconnect_same_ip(self):
        before = self.status()
        self.command("b")
        after = self.status()
        self.assertEqual(after["boot_id"], before["boot_id"])
        self.assertEqual(after["wifi_disconnects"], before["wifi_disconnects"] + 1)
        self.assertEqual(after["wifi_last_reason"], 200)
        self.assertEqual(after["wifi_retries"], before["wifi_retries"])
        self.assertEqual(after["service_starts"], before["service_starts"] + 2)
        self.assertEqual(after["wifi_rssi_dbm"], -57)
        for key in ["web_starts", "web_reused", "web_active_ms", "web_requests", "web_timeouts",
                    "web_max_ms", "web_errors", "web_slow"]:
            self.assertIsInstance(after[key], int)
        self.assertEqual(self.udp(b"PING"), b"PONG\n")

    def test_link_loss_and_service_restart(self):
        self.command("0")
        try:
            with self.assertRaises(OSError):
                time.sleep(0.35)  # Firmware polls link/IP state every 250 ms.
                socket.create_connection(("127.0.0.1", 8080), timeout=1)
        finally:
            self.command("1")
            time.sleep(0.35)
        self.assertEqual(self.http("/health"), (200, b"OK\n"))
        self.assertEqual(self.udp(b"PING"), b"PONG\n")


if __name__ == "__main__":
    unittest.main(verbosity=2)
