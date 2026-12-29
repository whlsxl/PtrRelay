"""Exercise the compiled hub with a fake ADB CLI and two loopback peers."""
import ctypes as c
import socket
import struct
import sys
import tempfile
import time
from pathlib import Path

hub = c.CDLL(sys.argv[1])
if not hub.hub_test_adb_only():
    raise RuntimeError("Use test.sh to build the isolated test library")
hub.hub_log.restype = c.c_char_p
hub.hub_id.restype = c.c_char_p
hub.hub_status.restype = c.c_char_p


def wait_for(predicate):
    until = time.monotonic() + 6
    while time.monotonic() < until:
        hub.hub_tick()
        if predicate():
            return
        time.sleep(.004)
    raise AssertionError((hub.hub_log(), hub.hub_status(0)))


def frame(data):
    return struct.pack(">I", len(data)) + data


def read(peer):
    buf = bytearray()

    def complete():
        try:
            left = 4 - len(buf) if len(buf) < 4 else 4 + int.from_bytes(buf[:4], 'big') - len(buf)
            if left == 0:
                return True
            data = peer.recv(left)
            assert data, "unexpected EOF"
            buf.extend(data)
        except BlockingIOError:
            pass
        return False

    wait_for(complete)
    return bytes(buf[4:])


with tempfile.TemporaryDirectory() as root, socket.socket() as server, socket.socket() as phone:
    adb = Path(root) / "adb"
    adb.write_text("""#!/bin/sh
case "$1" in
 devices) printf 'List of devices attached\\nsim\\tdevice\\nlocked\\tunauthorized\\n' ;;
 -s) if [ "$3" = shell ]; then touch "$(dirname "$0")/ready"; sleep 2; fi ;;
esac
""")
    adb.chmod(0o700)
    server.bind(("127.0.0.1", 0))
    server.listen()
    server.setblocking(False)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    hub.hub_init(root.encode(), root.encode())
    hub.hub_start(1)
    assert not hub.hub_running() and "缺少本地服务" in hub.hub_log().decode()
    (Path(root) / "PtrRelay.jar").touch()
    hub.hub_set(b"host", b"127.0.0.1")
    hub.hub_set(b"port", str(server.getsockname()[1]).encode())
    hub.hub_set(b"uhid", str(port).encode())
    hub.hub_start(1)
    wait_for(lambda: (Path(root) / "ready").exists())
    assert hub.hub_count() == 2 and "授权" in hub.hub_status(1).decode()
    phone.connect(("127.0.0.1", port))
    phone.setblocking(False)
    phone.sendall(b"device_id:sim\ndisplay:1080 2400 400\ndisplay:1 2 0\n")
    assert read(phone)[:2] == b"\x01\x01"

    def connect():
        import select
        wait_for(lambda: select.select([server], [], [], 0)[0])
        peer, _ = server.accept()
        peer.setblocking(False)
        greeting = frame(b"Synergy\0\1\0\6")
        peer.sendall(greeting[:3])
        hub.hub_tick()
        peer.sendall(greeting[3:] + frame(b"QINF"))
        assert read(peer).endswith(b"Left")
        info = read(peer)
        assert info.startswith(b"DINF") and struct.unpack(">HH", info[8:12]) == (432, 960)
        peer.sendall(frame(b"CIAK") + frame(b"CALV"))
        assert read(peer) == b"CALV" and hub.hub_ready(0)
        return peer

    with connect() as peer:
        peer.sendall(frame(b"DKDN" + struct.pack(">HHH", 97, 0, 1)))
        assert read(phone) == bytes([2, 1, 1, 0, 0, 4, 0, 0, 0, 0, 0])
        text = "你好🙂\nAA".encode()
        assert hub.hub_send(0, text)
        for _ in range(3):
            assert read(phone)[0] == 2
        assert read(phone) == b"\x05\x01" + text
        phone.sendall(b"paste:ok\n")
        wait_for(lambda: "粘贴" in hub.hub_log().decode())
    wait_for(lambda: not hub.hub_ready(0))
    with connect():
        phone.sendall(b"display:2400 1080 400\n")
        wait_for(lambda: hub.hub_width(0) == 960 and hub.hub_height(0) == 432)
        assert not hub.hub_ready(0)
        hub.hub_enable(0, 0)
        assert not hub.hub_ready(0) and not hub.hub_enabled(0)
    hub.hub_start(0)
    # A harmless local process exercises service reload with no OS input capture.
    service = Path(root) / "synergy-server"
    service.write_text("#!/bin/sh\ntrap '' TERM\nexec sleep 30\n")
    service.chmod(0o700)
    hub.hub_set(b"host", b"")
    hub.hub_display(1920, 1080)
    hub.hub_start(1)
    hub.hub_ble(b"screen", 1, None)
    assert hub.hub_dock(2, 1, 108)
    conf = Path(root) / "synergy.conf"
    wait_for(lambda: "right(10,84) = Top(0,100)" in conf.read_text())
    assert "left(0,100) = PtrRelay(10,84)" in conf.read_text()
    hub.hub_ble(b"tail", 1, None)
    assert hub.hub_drop(3, c.c_double(3120), c.c_double(508))
    wait_for(lambda: "right(0,100) = Bottom(0,100)" in conf.read_text())
    assert "left(0,100) = Top(0,100)" in conf.read_text()
    hub.hub_ble(b"screen", 0, None)
    wait_for(lambda: "right(10,84)" not in conf.read_text())
    assert "= Bottom(" not in conf.read_text() and "= Top(" not in conf.read_text()
    hub.hub_shutdown()
    # Re-open the same settings with a fresh process, in a different discovery order.
    import subprocess
    subprocess.run([sys.executable, "-c", """
import ctypes as c, sys
hub = c.CDLL(sys.argv[1])
root = sys.argv[2].encode()
hub.hub_init(root, root)
hub.hub_display(1920, 1080)
class Rect(c.Structure):
    _fields_ = [(k,c.c_int) for k in ("x","y","w","h","attached")]
hub.hub_rect.restype = Rect
hub.hub_ble(b"tail", 1, None)
assert not hub.hub_rect(0).attached
hub.hub_ble(b"screen", 1, None)
assert hub.hub_side(1) == 1 and hub.hub_offset(1) == 108
tail = hub.hub_rect(0)
assert tail.attached and (tail.x,tail.y) == (2720,108)
hub.hub_shutdown()
""", sys.argv[1], root], check=True)
    print("PASS: ADB, handshake, HID, Unicode, reconnect, pause, routing and layout restore")
