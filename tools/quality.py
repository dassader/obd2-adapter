"""Strict first-party C/C++ checks using ESP-IDF's pinned cross toolchains."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import fnmatch
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import yaml

if __package__:
    from .quality_policy import check_policy
else:
    from quality_policy import check_policy

ROOT = Path(__file__).resolve().parents[1]
SOURCE_DIRS = ("main", "components", "include")
SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx"}
HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx"}


def run(*command: str) -> None:
    print("+", " ".join(command), flush=True)
    subprocess.run(command, cwd=ROOT, check=True)


def project_files() -> list[Path]:
    return sorted(
        path
        for directory in SOURCE_DIRS
        for path in (ROOT / directory).rglob("*")
        if path.is_file() and path.suffix in SOURCE_SUFFIXES | HEADER_SUFFIXES
    )


def format_sources(*, fix: bool) -> None:
    formatter = str(Path(os.environ["OBD2_CLANG_BIN"]) / "clang-format")
    options = ("-i",) if fix else ("--dry-run", "--Werror")
    for path in project_files():
        run(formatter, "--style=file", *options, str(path))


def idf(toolchain: str, action: str) -> None:
    run(
        sys.executable,
        str(Path(os.environ["IDF_PATH"]) / "tools/idf.py"),
        "-B", f"build/{toolchain}",
        "-D", f"SDKCONFIG=build/{toolchain}/sdkconfig",
        "-D", f"IDF_TOOLCHAIN={toolchain}",
        action,
    )


def run_tidy(*command: str) -> None:
    exclusions = json.loads((ROOT / "tools/clang-tidy-suppressions.json").read_text())
    with tempfile.TemporaryDirectory(prefix="obd2-tidy-") as temporary:
        report = Path(temporary) / "diagnostics.yaml"
        result = subprocess.run(
            [*command, f"--export-fixes={report}"], cwd=ROOT,
            capture_output=True, text=True, check=False,
        )
        diagnostics = (yaml.safe_load(report.read_text()) or {}).get("Diagnostics", []) if report.exists() else []
        remaining = []
        for diagnostic in diagnostics:
            message = diagnostic["DiagnosticMessage"]
            path = Path(message.get("FilePath", "")).resolve()
            allowed = False
            if path.is_file() and path.is_relative_to(ROOT):
                content = path.read_bytes()
                line = content[:message["FileOffset"]].count(b"\n") + 1
                entry = exclusions.get(str(path.relative_to(ROOT)), {})
                if entry.get("sha256") == hashlib.sha256(content).hexdigest():
                    allowed = any(
                        fnmatch.fnmatchcase(diagnostic["DiagnosticName"], check)
                        and any(first <= line <= last for first, last in ranges)
                        for check, ranges in entry["checks"].items()
                    )
            if not allowed:
                remaining.append(diagnostic)
        if remaining or result.returncode not in (0, 1) or (result.returncode and not diagnostics):
            print(result.stdout, end="")
            print(result.stderr, end="", file=sys.stderr)
            raise subprocess.CalledProcessError(result.returncode or 1, command)
        print(f"clang-tidy: {command[-1]} OK ({len(diagnostics)} explicit exceptions)", flush=True)


def lint_sources() -> None:
    # ESP-IDF 6.1 requires a Clang compilation database for clang-tidy.
    # A separate configuration preserves the production GCC build and sdkconfig.
    idf("clang", "reconfigure")
    build_dir = ROOT / "build" / "clang"
    database = json.loads((build_dir / "compile_commands.json").read_text())
    compiled = {(Path(entry["directory"]) / entry["file"]).resolve() for entry in database}
    sources = [path for path in project_files() if path.suffix in SOURCE_SUFFIXES]
    if not sources:
        raise RuntimeError("No project sources found; refusing an empty lint run")
    missing = [str(path.relative_to(ROOT)) for path in sources if path not in compiled]
    if missing:
        raise RuntimeError("Sources absent from the build: " + ", ".join(missing))
    header_filter = rf"^{re.escape(str(ROOT))}/({'|'.join(SOURCE_DIRS)})/"
    tidy = str(Path(os.environ["OBD2_CLANG_BIN"]) / "clang-tidy")
    run(tidy, f"--config-file={ROOT / '.clang-tidy'}", "--verify-config")
    failed = False
    with ThreadPoolExecutor(max_workers=4) as executor:
        jobs = [
            executor.submit(
                run_tidy,
                tidy,
                "-p", str(build_dir),
                f"--config-file={ROOT / '.clang-tidy'}",
                f"--header-filter={header_filter}",
                "--warnings-as-errors=*",
                str(path),
            ) for path in sources
        ]
        for job in jobs:
            try:
                job.result()
            except subprocess.CalledProcessError:
                failed = True
    if failed:
        raise RuntimeError("clang-tidy reported errors; see diagnostics above")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("check", "lint", "policy", "format", "format-check"))
    action = parser.parse_args().action
    if action in ("check", "lint", "policy"):
        check_policy(ROOT, project_files())
    if action in ("format", "format-check", "check", "lint"):
        format_sources(fix=action == "format")
    if action == "check":
        idf("gcc", "build")
    if action in ("lint", "check"):
        lint_sources()


if __name__ == "__main__":
    try:
        main()
    except (subprocess.CalledProcessError, RuntimeError) as error:
        print(f"Quality check failed: {error}", file=sys.stderr)
        sys.exit(1)
