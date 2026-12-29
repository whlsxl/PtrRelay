"""Build the local Android UHID companion with javac and Android build tools."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile


def sdk_file(folder, name, override):
    if os.environ.get(override):
        return Path(os.environ[override]).resolve(strict=True)
    sdk = Path(os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT", ""))
    versions = [p for p in (sdk / folder).glob("*") if (p / name).is_file()]
    if not versions:
        raise SystemExit(f"Install Android SDK {folder} and set ANDROID_HOME or {override}")
    latest = max(versions, key=lambda p: tuple(map(int, re.findall(r"\d+", p.name))))
    return latest / name


def build():
    root = Path(__file__).resolve().parents[1]
    api = sdk_file("platforms", "android.jar", "ANDROID_JAR")
    compiler = sdk_file("build-tools", "lib/d8.jar", "R8_JAR")
    runtime = root / "runtime"
    runtime.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=runtime) as work:
        src = root / "native" / "android" / "PtrRelay.java"
        subprocess.run(["javac", "--release", "8", "-classpath", api, "-d", work, src], check=True)
        subprocess.run(["java", "-cp", compiler, "com.android.tools.r8.D8", "--min-api", "21",
                        "--lib", api, "--output", work, *Path(work).glob("*.class")], check=True)
        jar = Path(work) / "PtrRelay.jar"
        with zipfile.ZipFile(jar, "w") as archive:
            archive.write(Path(work) / "classes.dex", "classes.dex")
        jar.replace(runtime / jar.name)


if __name__ == "__main__":
    build()
