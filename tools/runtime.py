"""Explicitly fetch pinned optional runtime components into ignored runtime/."""
import hashlib
import platform
import sys
import urllib.request
from pathlib import Path

BASE = "https://raw.githubusercontent.com/"
UPSTREAM = "rohitsangwan01/uni_control_hub/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/"
ANDROID = "whlsxl/uni_control_hub/835469f873376e2f59c4a2d712931ea221c7bc29/"
FILES = {
    "Darwin-arm64": (UPSTREAM + "macos/synergy_arm64", "synergy-server",
        "33502d4a3f9cbdc1b2188cb2c2afc83d6b9ba5b5e9758ca2ee432c6e361ef6de"),
    "Darwin-x86_64": (UPSTREAM + "macos/synergy_x64", "synergy-server",
        "f310b779dab985001853b5025ab48181ff961f637e672b42599950ce05fb65ea"),
    "Linux-x86_64": (UPSTREAM + "linux/synergy_x64", "synergy-server",
        "fb3504f38e88709171b74761b8924e78bca3194faeda2ee2639883cd090fcdb0"),
    "Windows-AMD64": (UPSTREAM + "windows/synergy_x64.dll", "synergy-server.exe",
        "b3a4c0743ca79c3f3d8596fa3ef0212a9c82f3f5ad433e7e164757e38381da35"),
    "crypto": (UPSTREAM + "windows/libcrypto-1_1-x64.dll", "libcrypto-1_1-x64.dll",
        "7fa53cfd992ddc271c758c4a32cf7c306004a93f9250e786dfd82a5c1b29a7b0"),
    "ssl": (UPSTREAM + "windows/libssl-1_1-x64.dll", "libssl-1_1-x64.dll",
        "7c2272fa7406bd336b5a571f415d4607d127ae72651b8b41d7d397ff2fd2297b"),
    "android": (ANDROID + "assets/UniHubServer_0.2.jar", "UniHubServer_0.2.jar",
        "98f65fcc2f408920ef2dbe58dbe3abd91cccd4113d76162e860aa180b8aa7a6f"),
}


def main():
    targets = []
    for option in sys.argv[1:]:
        if option == "android":
            targets.append("android")
        elif option == "server":
            host = platform.system() + "-" + platform.machine()
            if host not in FILES:
                sys.exit("No pinned server for " + host)
            targets.append(host)
            if host == "Windows-AMD64":
                targets.extend(["crypto", "ssl"])
        else:
            sys.exit("Unknown component")
    if not targets:
        sys.exit("Usage: python3 tools/runtime.py server [android]")
    root = Path(__file__).resolve().parents[1] / "runtime"
    root.mkdir(exist_ok=True)
    for key in targets:
        source, name, digest = FILES[key]
        print("Downloading", source)
        with urllib.request.urlopen(BASE + source, timeout=45) as response:
            data = response.read()
        if hashlib.sha256(data).hexdigest() != digest:
            sys.exit("Checksum mismatch: " + name)
        tmp = root / (name + ".part")
        tmp.write_bytes(data)
        tmp.chmod(0o755 if name.startswith("synergy-server") else 0o644)
        tmp.replace(root / name)
        print("Verified", name)


if __name__ == "__main__":
    main()
