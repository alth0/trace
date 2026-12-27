"""Locate a packaged native engine or build it from the production source tree."""

from contextlib import contextmanager
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


HOST = Path(__file__).resolve().parent
EXE_SUFFIX = ".exe" if os.name == "nt" else ""


def configure_console():
    # Windows OEM code pages cannot represent all metric and angle labels.
    for stream in (sys.stdout, sys.stderr):
        if stream is not None:
            stream.reconfigure(encoding="utf-8", errors="replace")


def data_path(module, relative):
    base = Path(sys._MEIPASS) if getattr(sys, "frozen", False) else Path(module).resolve().parent
    return base / relative


def executable_path(name):
    return Path(sys.executable).resolve().with_name(name + EXE_SUFFIX)


def resolve_program(command):
    path = shutil.which(os.fspath(command))
    if not path:
        raise FileNotFoundError(f"Build tool not found: {command}")
    return Path(path).resolve()


def native_tools(cc):
    return (resolve_program(cc), resolve_program(os.environ.get("CMAKE", "cmake")),
            resolve_program(os.environ.get("NINJA", "ninja")))


def build_native(build_dir, cc, *targets):
    compiler, cmake, ninja = native_tools(cc)
    env = dict(os.environ)
    env["PATH"] = str(compiler.parent) + os.pathsep + env.get("PATH", "")
    commands = [
        [cmake, "-S", HOST, "-B", build_dir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         f"-DCMAKE_C_COMPILER={compiler}", f"-DCMAKE_MAKE_PROGRAM={ninja}"],
        [cmake, "--build", build_dir, "--target", *targets],
    ]
    for command in commands:
        result = subprocess.run(command, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=180)
        if result.returncode:
            raise subprocess.CalledProcessError(result.returncode, command, stderr=result.stdout)
    return build_dir / "bin"


def compile_native(target, cc, output):
    with tempfile.TemporaryDirectory(prefix="mt07-host-build-") as temp:
        bins = build_native(Path(temp), cc, target)
        shutil.copy2(bins / (target + EXE_SUFFIX), output)


def engine_available(name, cc):
    if getattr(sys, "frozen", False):
        return executable_path(name).is_file()
    try:
        native_tools(cc)
    except FileNotFoundError:
        return False
    return True


@contextmanager
def native_engine(name, cc):
    if getattr(sys, "frozen", False):
        engine = executable_path(name)
        if not engine.is_file():
            raise FileNotFoundError(f"Packaged engine missing: {engine}")
        yield engine
        return
    with tempfile.TemporaryDirectory(prefix="mt07-host-build-") as temp:
        bins = build_native(Path(temp), cc, name)
        yield bins / (name + EXE_SUFFIX)
