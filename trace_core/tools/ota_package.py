"""Create local bench artifacts from a signed Core build. Never flashes or uploads."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import zipfile


def verify(image, key):
    subprocess.run([sys.executable, "-m", "espsecure", "verify-signature", "--version", "2",
                    "--keyfile", str(key), str(image)], check=True)
    data = image.read_bytes()
    if not 8192 <= len(data) <= 4194304 or len(data) % 4096 or data[12:14] != b"\x09\0":
        raise ValueError("Invalid ESP32-S3 slot image")
    if data[80:112].rstrip(b"\0") != b"trace_core":
        raise ValueError("Unexpected project")
    version = data[48:80].rstrip(b"\0")
    if not version.isdigit() or not 0 < int(version) <= 2147483647:
        raise ValueError("Use a positive integer PROJECT_VER")
    return int(version), data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--key", required=True, type=Path, help="Trusted RSA verification key")
    parser.add_argument("--baseline", type=Path, help="Earlier signed app for the USB kit")
    args = parser.parse_args()
    build = args.build.resolve()
    config = (build / "sdkconfig").read_text().splitlines()
    for flag in ["MT07_OTA", "SECURE_SIGNED_ON_UPDATE", "BOOTLOADER_APP_ROLLBACK_ENABLE",
                 "SECURE_SIGNED_APPS_NO_SECURE_BOOT", "ESPTOOLPY_FLASHSIZE_16MB"]:
        if "CONFIG_" + flag + "=y" not in config:
            raise ValueError(flag)
    version, data = verify(build / "trace_core.bin", args.key)
    out = build / "bench"
    out.mkdir(exist_ok=True)
    if args.baseline:
        previous, baseline = verify(args.baseline, args.key)
        if previous >= version:
            raise ValueError("Test upgrade must increase PROJECT_VER")
        files = {"0x0": "bootloader/bootloader.bin", "0x8000": "partition_table/partition-table.bin",
                 "0x810000": "ota_data_initial.bin", "0x10000": "trace_core.bin"}
        flash = (build / "flash_args").read_text().splitlines()
        if dict(line.split() for line in flash[1:] if line) != files:
            raise ValueError("Unexpected migration offsets")
        with zipfile.ZipFile(out / f"usb-bench-{previous}.zip", "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("flash_args", "\n".join(flash) + "\n")
            for name in files.values():
                z.writestr(name, baseline if name == "trace_core.bin" else (build / name).read_bytes())
            z.write(Path(__file__).resolve().parents[1] / "OTA.md", "OTA.md")
    package = out / f"{version}.bin"
    if package.exists() and package.read_bytes() != data:
        raise ValueError("Build number already used")
    package.write_bytes(data)
    feed = dict(channel="development", available=True, build=version,
                sha256=hashlib.sha256(data).hexdigest(), size=len(data))
    (out / "development.json").write_text(json.dumps(feed, indent=2) + "\n")
    print("Local only:", out)


if __name__ == "__main__":
    main()
