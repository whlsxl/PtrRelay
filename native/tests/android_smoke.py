"""Opt-in test for one authorized Android device. No typing or clipboard use."""
import argparse
from contextlib import ExitStack
from pathlib import Path
import re
import socket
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
        if not re.fullmatch(rb"display:[1-9]\d* [1-9]\d* [1-9]\d*\n", reader.readline(128)):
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
        if args.lease:
            assert reader.readline(128) == b"pong\n"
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
