"""Opt-in test for one authorized Android device. No typing or clipboard use."""
import argparse
from contextlib import ExitStack
from pathlib import Path
import re
import socket
import statistics
import struct
import subprocess
import time
import uuid


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--server-port", type=int, default=5037)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--model", required=True)
    parser.add_argument("--lease", action="store_true", help="Stop heartbeats and verify autonomous release")
    parser.add_argument("--motion", action="store_true",
                        help="Test motion bursts and reversal on the foreground PtrRelay Pad screen")
    parser.add_argument("--edge", action="store_true",
                        help="Measure landing replies on the foreground PtrRelay Pad screen")
    args = parser.parse_args()
    adb = [args.adb, "-P", str(args.server_port)]
    target = adb + ["-s", args.serial]

    def run(*cmd):
        result = subprocess.run(cmd, capture_output=True, timeout=15, text=True)
        if result.returncode:
            raise SystemExit("ADB command failed")
        return result.stdout.strip()

    def device(*cmd):
        return run(*target, *cmd)

    rows = run(*adb, "devices", "-l").splitlines()
    if not any(row.split()[:2] == [args.serial, "device"] for row in rows):
        raise SystemExit("Target is not authenticated")
    if device("shell", "getprop", "ro.product.model") != args.model:
        raise SystemExit("Unexpected model")

    def registered():
        listing = device("shell", "cat", "/proc/bus/input/devices")
        return set(re.findall(r'^N: Name="(PtrRelay(?: [^"]*)?)"$', listing, re.M))

    if registered():
        raise SystemExit("PtrRelay input already active")
    root = Path(__file__).resolve().parents[2]
    jar = (root / "runtime/PtrRelay.jar").resolve(strict=True)
    desc = (root / "native/core/descriptor.inc").read_text()
    descriptor = bytes.fromhex("".join(re.findall(r"0x([0-9a-fA-F]{2})", desc)))
    token = uuid.uuid4().hex
    remote = f"/data/local/tmp/ptrrelay-{token}.jar"
    reverse = "localabstract:ptrrelay"
    with ExitStack() as cleanup:
        server = cleanup.enter_context(socket.socket())
        server.bind(("127.0.0.1", 0))
        server.settimeout(12)
        server.listen(1)
        device("reverse", "--no-rebind", reverse, f"tcp:{server.getsockname()[1]}")
        cleanup.callback(device, "reverse", "--remove", reverse)
        cleanup.callback(device, "shell", "rm", "-f", remote)
        device("push", str(jar), remote)
        device("shell", "chmod", "444", remote)
        proc = cleanup.enter_context(subprocess.Popen(
            target + ["shell", f"CLASSPATH={remote}", "app_process", "/", "PtrRelay", token],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
        cleanup.callback(proc.kill)
        conn = cleanup.enter_context(server.accept()[0])
        conn.settimeout(6)
        reader = cleanup.enter_context(conn.makefile("rb"))
        if reader.readline(128) != f"device_id:{token}\n".encode():
            raise SystemExit("Unexpected handshake")
        display = reader.readline(128)
        if not re.fullmatch(rb"display:[1-9]\d* [1-9]\d* [1-9]\d*\n", display):
            raise SystemExit("Missing display metrics")

        def send(op, payload=b""):
            conn.sendall(struct.pack(">IBB", len(payload) + 2, op, 1) + payload)

        send(1, descriptor)
        for _ in range(20):
            names = registered()
            if "PtrRelay" in names or {"PtrRelay Keyboard", "PtrRelay Mouse"} <= names:
                break
            time.sleep(0.1)
        else:
            raise SystemExit("UHID registration not observed")
        send(2, b"\x01" + bytes(8))
        send(2, b"\x02" + bytes(4))
        if args.motion or args.lease or args.edge:
            assert reader.readline(128) == b"pong\n"
        if args.motion or args.edge:
            if "io.github.whlsxl.ptrrelay/" not in device("shell", "dumpsys window | grep mCurrentFocus= | tail -1"):
                raise SystemExit("Bring the PtrRelay test screen to the foreground")
        if args.edge:
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            px, py, dpi = map(int, display[8:].split())
            w, h = round(px * 160 / dpi), round(py * 160 / dpi)
            for side, x, y in [("left", 0, h//2), ("right", w-1, h//2),
                               ("top", w//2, 0), ("bottom", w//2, h-1)]:
                send(8, struct.pack(">HHHH", x, y, w, h))
                response = reader.readline(128).strip()
                assert response in (b"cursor:ok", b"cursor:relative")
                print(f"Edge {side} aligned={response == b'cursor:ok'}")
                send(10, struct.pack(">HHHH", x, y, w, h))
                time.sleep(.06)
            # Exercise both a stationary landing and input queued during alignment.
            # Measure the acknowledgement, not rendering time or cursor accuracy.
            for moving in (False, True):
                samples = []
                exact = 0
                for offset in (316, 516, 516, 510, 123, 788, 641, 641, 456, 465) * 2:
                    start = time.monotonic()
                    send(8, struct.pack(">HHHH", w - 1, round(offset * (h - 1) / 913), w, h))
                    if moving:
                        time.sleep(.004)
                        send(2, bytes([2, 0, 248, 0, 0]))
                    response = reader.readline(128).strip()
                    samples.append(1000 * (time.monotonic() - start))
                    assert response in (b"cursor:ok", b"cursor:relative")
                    exact += response == b"cursor:ok"
                    time.sleep(.055)
                print(f"Landing moving={moving} aligned={exact}/{len(samples)} "
                      f"median={statistics.median(samples):.2f}ms p95={sorted(samples)[18]:.2f}ms")
        if args.motion:
            listing = device("shell", "cat", "/proc/bus/input/devices")
            nodes = re.findall(r'Name="PtrRelay Mouse"[^"]*?Handlers=[^\n]*?(event\d+)', listing)
            if len(nodes) != 1:
                raise SystemExit("Expected one PtrRelay mouse")
            monitor = cleanup.enter_context(subprocess.Popen(
                target + ["shell", "timeout", "4", "getevent", "-lt", "/dev/input/" + nodes[0]],
                stdout=subprocess.PIPE, text=True))
            cleanup.callback(monitor.kill)
            time.sleep(0.4)
            def packet(op, data):
                return struct.pack(">IBB", len(data) + 2, op, 1) + data
            # Measure split reports in the kernel clock domain. Alternate
            # signs so adjacent bursts cannot be mistaken for a single pair.
            for i in range(20):
                conn.sendall(packet(2, bytes([2, 0, 0, 4 if i % 2 else 252, 0])) * 3)
                time.sleep(.09)
            # Same-direction samples may merge, but an immediate reversal
            # must not cancel to zero or eat the following heartbeat.
            for _ in range(3):
                conn.sendall(b"".join(packet(2, bytes([2, 0, dx, 0, 0])) for dx in (3, 3, 253, 253))
                             + packet(9, b""))
                assert reader.readline(128) == b"pong\n"
                time.sleep(.05)
            events = monitor.communicate(timeout=6)[0]
            motion = [(float(t) * 1000, int(v, 16) >= 2**31) for t, v in
                      re.findall(r"\[\s*([\d.]+)\].*REL_Y\s+([0-9a-fA-F]+)", events)]
            gaps = sorted(t2 - t1 for (t1, a), (t2, b) in zip(motion, motion[1:]) if a == b)
            if gaps:
                print(f"Split reports n={len(gaps)} median={statistics.median(gaps):.2f}ms "
                      f"p95={gaps[(95 * len(gaps) - 1) // 100]:.2f}ms")
            else:
                print("No split reports observed, burst timing unavailable")
            values = [int(v, 16) for v in re.findall(r"REL_X\s+([0-9a-fA-F]+)", events)]
            assert sum(0 < v < 2**31 for v in values) >= 3 and sum(v >= 2**31 for v in values) >= 3
            print("PASS: motion bursts, reversal and heartbeat boundary")
        if args.lease:
            send(9, b"\x01")
            assert reader.readline(128) == b"pong\n"
            start = time.monotonic()
            # Hold the connection open without heartbeats, simulating a hung host.
            proc.wait(timeout=4)
            elapsed = time.monotonic() - start
            if not 1.2 <= elapsed <= 3.5:
                raise SystemExit("Unexpected lease duration")
            print(f"Bridge released after {elapsed:.2f}s")
        else:
            send(3)
        if not args.lease and proc.wait(timeout=6):
            raise SystemExit("Bridge exited with an error")
    for _ in range(20):
        if not registered():
            break
        time.sleep(0.1)
    else:
        raise SystemExit("UHID device still active")
    print("PASS: display, UHID registration, neutral reports and teardown")


if __name__ == "__main__":
    main()
