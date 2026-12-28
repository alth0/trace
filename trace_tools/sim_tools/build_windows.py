"""Build and audit the standalone MT07 Windows x64 distributions."""

import argparse
from collections import deque
import filecmp
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile

import pefile

from host.generate_sdkconfig import generate
from host.runtime import build_native, native_tools, resolve_program
from replay_dashboard.replay_dashboard_data import sample_capture


TOOLS = Path(__file__).resolve().parent
PACKAGES = ("live_ekf", "simulate_lean_ekf", "replay_lean_ekf", "replay_dashboard", "ble_simulator", "overlay_builder")
RUNTIME_PREFIXES = ("vcruntime", "msvcp", "msvcr", "concrt", "vcomp")
REDISTRIBUTABLE_DLLS = {"opengl32sw.dll", "d3dcompiler_47.dll"}


def imported_dlls(path):
    with pefile.PE(os.fspath(path), fast_load=True) as binary:
        binary.parse_data_directories(directories=[
            pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
            pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"],
        ])
        for table in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT"):
            for entry in getattr(binary, table, []):
                yield entry.dll.decode("ascii").lower()


def audit_dlls(dist, compiler, extra, preserve_nested=False):
    system = Path(os.environ["SystemRoot"]) / "System32"
    search = [*extra, compiler.parent, Path(sys.base_prefix),
              Path(sys.base_prefix) / "DLLs", system]
    search.extend(Path(folder) for folder in os.environ["PATH"].split(os.pathsep) if folder)
    binaries = sorted(p for p in dist.rglob("*")
                      if p.is_file() and p.suffix.lower() in {".exe", ".dll", ".pyd"})
    bundled = {p.name.lower(): p for p in reversed(binaries) if p.suffix.lower() == ".dll"}
    pending = deque(binaries)
    inspected = set()
    system_imports = set()
    while pending:
        path = pending.popleft()
        if path in inspected:
            continue
        inspected.add(path)
        for dll in imported_dlls(path):
            neighbor = dist / dll
            if neighbor.is_file() or dll.startswith(("api-ms-win-", "ext-ms-win-")):
                continue
            external_runtime = (dll != "msvcrt.dll" and dll.startswith(RUNTIME_PREFIXES)
                                or dll in REDISTRIBUTABLE_DLLS)
            if dll not in bundled and not external_runtime and (system / dll).is_file():
                system_imports.add(dll)
                continue
            if preserve_nested and dll in bundled:
                # Qt/PyInstaller configures its own application-local DLL directories.
                continue
            src = bundled.get(dll)
            if src is None:
                located = subprocess.check_output(
                    [compiler, f"-print-file-name={dll}"], encoding="utf-8", errors="replace"
                ).strip()
                candidates = [Path(located)] if Path(located).is_absolute() else []
                candidates.extend(directory / dll for directory in search)
                src = next((candidate for candidate in candidates if candidate.is_file()), None)
            if src is None:
                raise FileNotFoundError(f"{path.name} requires {dll}. Add its directory with --dll-dir.")
            if not neighbor.exists():
                shutil.copy2(src, neighbor)
                pending.append(neighbor)
    roots = sorted(p.name for p in dist.glob("*.dll"))
    (dist / "runtime-imports.txt").write_text(
        "Application-local DLLs\n" + "\n".join(roots) + "\n\n"
        "Windows system imports\n" + "\n".join(sorted(system_imports)) + "\n",
        encoding="utf-8",
    )
    print(f"{dist.name}: audited {len(inspected)} PE binaries, {len(roots)} local DLLs", flush=True)


def freeze(work, tool, name, data, extra=()):
    command = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--onedir",
               "--contents-directory", ".", "--name", name, "--log-level", "WARN",
               "--distpath", work / "packages", "--specpath", work / "spec",
               "--workpath", work / "pyinstaller", "--paths", TOOLS]
    for source, dest in data:
        command.extend(["--add-data", f"{source}:{dest}"])
    command.extend(extra)
    command.append(TOOLS / tool / f"{tool}.py")
    subprocess.run(command, cwd=work, check=True)
    return work / "packages" / name


def publish_ble(work, dotnet):
    dist = work / "packages" / "TRACELabBleSimulator"
    env = dict(os.environ, DOTNET_CLI_TELEMETRY_OPTOUT="1", DOTNET_GENERATE_ASPNET_CERTIFICATE="false")
    subprocess.run([resolve_program(dotnet), "publish", TOOLS / "ble_simulator/TRACELabBleSimulator.csproj",
                    "--configuration", "Release", "--runtime", "win-x64",
                    "--self-contained", "true", "--artifacts-path", work / "dotnet", "--output", dist],
                   env=env, check=True)
    return dist


def install_package(package, tool, work):
    dist = TOOLS / tool / "dist"
    redirects = dist.is_symlink() or (dist.exists() and
        os.lstat(dist).st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)
    if dist.resolve().parent != (TOOLS / tool).resolve() or redirects:
        raise ValueError(f"Distribution path redirects outside its tool: {dist}")
    backup = work / tool
    if dist.exists():
        dist.rename(backup)
    try:
        package.rename(dist)
    except PermissionError:
        # Windows directory handles can block replacing the directory entry
        # while allowing its files to be updated. Only fall back when the
        # package has exactly the same file layout, and retain a rollback copy
        # of every changed file until the update succeeds.
        if not backup.exists():
            raise
        backup.rename(dist)
        existing = {p.relative_to(dist) for p in dist.rglob("*") if p.is_file()}
        incoming = {p.relative_to(package) for p in package.rglob("*") if p.is_file()}
        if existing != incoming:
            raise
        changed = [rel for rel in sorted(incoming)
                   if not filecmp.cmp(package / rel, dist / rel, shallow=False)]
        for rel in changed:
            saved = backup / rel
            saved.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(dist / rel, saved)
        try:
            for rel in changed:
                shutil.copy2(package / rel, dist / rel)
        except OSError:
            for rel in changed:
                shutil.copy2(backup / rel, dist / rel)
            raise
    except OSError:
        if backup.exists():
            backup.rename(dist)
        raise
    print(f"Installed {dist}", flush=True)


def build(args):
    if os.name != "nt":
        raise ValueError("This packaging script targets Windows.")
    if sys.maxsize < 2**32:
        raise ValueError("Use a 64-bit Windows Python interpreter.")
    header = TOOLS / "host/sdkconfig.h"
    if header.read_text(encoding="utf-8") != generate():
        raise ValueError("Host SDK defaults changed. Regenerate host/sdkconfig.h first.")
    compiler, _, _ = native_tools(args.cc)
    machine = subprocess.check_output([compiler, "-dumpmachine"], text=True).strip()
    if not machine.startswith("x86_64") or "mingw" not in machine:
        raise ValueError(f"Use a Windows x64 MinGW-w64 compiler, got {machine}.")
    selected = args.only or PACKAGES
    if "simulate_lean_ekf" in selected:
        try:
            import matplotlib
        except ImportError as error:
            raise ValueError("Install matplotlib from requirements-build.txt before packaging the simulator.") from error
    with tempfile.TemporaryDirectory(prefix=".package-", dir=TOOLS) as temp:
        work = Path(temp)
        (work / "packages").mkdir()
        targets = {target for tool, target in zip(
            PACKAGES, ("live_ekf", "simulate_engine", "replay_engine", "replay_engine", "mt07_ble_payload", "replay_engine")
        ) if tool in selected}
        native = build_native(work / "native", compiler, *sorted(targets))
        sample = work / "sample.mlog"
        sample.write_bytes(sample_capture())
        packages = {}
        for tool in selected:
            print(f"Packaging {tool}", flush=True)
            if tool == "live_ekf":
                dist = work / "packages" / tool
                dist.mkdir()
                shutil.copy2(native / "live_ekf.exe", dist / "trace-live-ekf.exe")
            elif tool == "simulate_lean_ekf":
                dist = freeze(work, tool, "trace-simulate", [])
                shutil.copy2(native / "simulate_engine.exe", dist)
            elif tool == "replay_lean_ekf":
                dist = freeze(work, tool, "trace-replay-ekf", [
                    (TOOLS / tool / "lean_replay_report.html", "."), (sample, ".")
                ])
                shutil.copy2(native / "replay_engine.exe", dist)
            elif tool == "replay_dashboard":
                dist = freeze(work, tool, "trace-replay", [(TOOLS / tool / "web", "web"), (sample, ".")])
                shutil.copy2(native / "replay_engine.exe", dist)
            elif tool == "overlay_builder":
                import imageio_ffmpeg
                dist = freeze(work, tool, "trace-studio", [(sample, "."),
                              (TOOLS / tool / "assets/wheelie_high_pitch.png", "assets")],
                              extra=("--windowed", "--exclude-module", "imageio_ffmpeg"))
                shutil.copy2(imageio_ffmpeg.get_ffmpeg_exe(), dist / "ffmpeg.exe")
                shutil.copy2(native / "replay_engine.exe", dist)
                license_run = subprocess.run([dist / "ffmpeg.exe", "-L"], capture_output=True, text=True, check=True)
                (dist / "FFmpeg-license.txt").write_text(license_run.stdout + license_run.stderr, encoding="utf-8")
            else:
                dist = publish_ble(work, args.dotnet)
                shutil.copy2(native / "mt07_ble_payload.dll", dist)
            audit_dlls(dist, compiler, args.dll_dir, preserve_nested=tool == "overlay_builder")
            packages[tool] = dist
        for tool, path in packages.items():
            install_package(path, tool, work)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"), help="Windows x64 MinGW-w64 compiler")
    parser.add_argument("--dotnet", default="dotnet", help="Path to the .NET 10 SDK executable")
    parser.add_argument("--dll-dir", type=Path, action="append", default=[],
                        help="Additional trusted runtime DLL directory (repeatable)")
    parser.add_argument("--only", choices=PACKAGES, nargs="+", help="Build selected packages")
    try:
        build(parser.parse_args())
    except (OSError, ValueError, subprocess.SubprocessError, pefile.PEFormatError) as error:
        detail = getattr(error, "stderr", None)
        parser.exit(1, f"Packaging failed: {detail.decode(errors='replace') if detail else error}\n")


if __name__ == "__main__":
    main()
