import hashlib
import json
from pathlib import Path
import re


MAX_FILE_LINES = 300
MAX_EXCEPTION_LINES = 5
PROTECTED_CHECKS = {
    "readability-function-size",
    "readability-function-cognitive-complexity",
}


def check_policy(root: Path, files: list[Path]) -> None:
    errors = []
    if not files:
        raise RuntimeError("No project files found; refusing an empty policy check")
    for path in files:
        lines = path.read_text().splitlines()
        relative = path.relative_to(root)
        if len(lines) > MAX_FILE_LINES:
            errors.append(f"{relative}: {len(lines)} lines exceeds {MAX_FILE_LINES}")
        for number, line in enumerate(lines, 1):
            if re.search(r"\bNOLINT(?:NEXTLINE|BEGIN|END)?\b", line):
                errors.append(f"{relative}:{number}: inline lint suppression is forbidden")
    exclusions = json.loads((root / "tools/clang-tidy-suppressions.json").read_text())
    for name, entry in exclusions.items():
        path = (root / name).resolve()
        if path not in files:
            errors.append(f"{name}: exception must refer to a project source or header")
            continue
        content = path.read_bytes()
        if entry.get("sha256") != hashlib.sha256(content).hexdigest():
            errors.append(f"{name}: stale exception hash")
        count = len(content.splitlines())
        for check, ranges in entry["checks"].items():
            if check in PROTECTED_CHECKS or any(char in check for char in "*?["):
                errors.append(f"{name}: forbidden suppression: {check}")
            for first, last in ranges:
                if not 1 <= first <= last <= count or last - first + 1 > MAX_EXCEPTION_LINES:
                    errors.append(f"{name}:{first}-{last}: {check}: exception must cover 1..5 valid lines")
    if errors:
        raise RuntimeError("Source policy violations:\n" + "\n".join(errors))
    print(f"Source policy: {len(files)} files OK", flush=True)
