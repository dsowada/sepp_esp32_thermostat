"""Read-only availability check for one SEPP thermostat. No settings are changed."""
import argparse
from collections import Counter, defaultdict
import gzip
import http.client
import ipaddress
import json
import time

def fetch(ip, port, path, session=None):
    conn = session if session is not None else http.client.HTTPConnection(ip, port, timeout=3)
    reuse = conn.sock is not None
    headers = {"Accept-Encoding": "gzip"}
    if session is not None:
        headers["X-SEPP-Poll"] = "1"
    start = time.monotonic()
    stage = "connect"
    data = bytearray()
    expected = None
    try:
        if not reuse:
            conn.connect()
        sock = conn.sock

        def apply_budget():
            remaining = 3 - (time.monotonic() - start)
            if remaining <= 0:
                raise TimeoutError("deadline")
            sock.settimeout(remaining)

        stage = "request"
        apply_budget()
        conn.request("GET", path, headers=headers)
        stage = "headers"
        apply_budget()
        with conn.getresponse() as response:
            if response.status != 200:
                raise ValueError(f"HTTP {response.status}")
            stage = "body"
            expected = response.length
            while not response.isclosed():
                apply_budget()
                chunk = response.read1(8192)
                if not chunk:
                    break
                data.extend(chunk)
            if expected is not None and len(data) != expected:
                raise EOFError("incomplete body")
        stage = "validate"
        encoded = response.getheader("Content-Encoding") == "gzip"
        body = gzip.decompress(data) if encoded else data
        if path == "/":
            if b"Smart Heating Control" not in body:
                raise ValueError("Unexpected HTML")
            return f"{len(data)} bytes, gzip={encoded}"
        status = json.loads(body)
        if path == "/api/status":
            return f"uptime={status['uptime']}s reused={reuse}"
        if status["device_name"] != "SEPP-SmartThermostat":
            raise ValueError("Unexpected device")
        return " ".join(f"{key}={value}" for key, value in status.items()
                        if key in ("firmware_version", "boot_id", "service_starts", "free_heap_bytes")
                        or key.startswith(("wifi_", "web_")))
    except (OSError, http.client.HTTPException, EOFError) as error:
        detail = f" bytes={len(data)}/{expected}" if stage == "body" else ""
        raise OSError(f"{stage}{detail}: {error}") from error
    finally:
        if session is None:
            conn.close()

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ip", type=ipaddress.IPv4Address)
    parser.add_argument("--samples", type=int, default=60)
    parser.add_argument("--reuse", action="store_true",
                        help="Reuse consecutive status connections like the mobile UI")
    args = parser.parse_args()
    if args.samples < 1:
        parser.error("--samples must be positive")
    counts = defaultdict(Counter)
    interrupted = False
    session = http.client.HTTPConnection(str(args.ip), 80, timeout=3) if args.reuse else None
    reused = 0
    try:
        for i in range(args.samples):
            port, path = (8080, "/status") if i % 10 == 0 or i == args.samples - 1 else (
                (80, "/") if i % 10 == 1 else (80, "/api/status"))
            poll = path == "/api/status"
            if session and not poll:
                session.close()
            start = time.monotonic()
            try:
                was_open = poll and session is not None and session.sock is not None
                result = fetch(str(args.ip), port, path, session if poll else None)
                reused += int(was_open)
                elapsed = time.monotonic() - start
                outcome = "SLOW" if elapsed >= 3 else "OK"
            except (OSError, ValueError, KeyError) as error:
                if session:
                    session.close()
                elapsed = time.monotonic() - start
                outcome, result = "ERROR", str(error)
            counts[f"{port}{path}"][outcome] += 1
            print(f"{i+1} {port}{path} {elapsed:.3f}s {outcome} {result}", flush=True)
            if i + 1 < args.samples:
                time.sleep(max(0, 2 - elapsed))
    except KeyboardInterrupt:
        interrupted = True
        print("\nInterrupted. Completed requests only.")
    finally:
        if session:
            session.close()
    if args.reuse:
        print(f"Completed status requests on existing connections: {reused}")
    errors = 0
    for endpoint, totals in counts.items():
        errors += totals["ERROR"] + totals["SLOW"]
        print(f"{endpoint}: OK={totals['OK']} SLOW={totals['SLOW']} ERROR={totals['ERROR']}")
    completed = sum(sum(t.values()) for t in counts.values())
    print(f"{errors}/{completed} failed or >=3s")
    return 130 if interrupted else int(errors > 0)

if __name__ == "__main__":
    raise SystemExit(main())
