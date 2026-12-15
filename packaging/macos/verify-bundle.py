#!/usr/bin/env python3
"""Reject external runtime dependencies and record the bundle's minimum macOS version."""

import plistlib
import subprocess
import sys
from pathlib import Path


def inspect_bundle(bundle):
    """Validate bundled Mach-O dependencies and set the highest required macOS version."""
    minimum_versions = []
    binary_count = 0
    for path in bundle.rglob("*"):
        if path.is_symlink() or not path.is_file():
            continue
        description = subprocess.check_output(["file", "-b", str(path)], text=True)
        if "Mach-O" not in description:
            continue
        binary_count += 1
        identities = subprocess.check_output(["otool", "-D", str(path)], text=True)
        install_names = set(identities.splitlines()[1:])
        dependencies = subprocess.check_output(["otool", "-L", str(path)], text=True)
        for line in dependencies.splitlines()[1:]:
            dependency = line.strip().split(" (compatibility version", 1)[0]
            # A dylib's own install name is metadata, not a runtime dependency.
            if dependency in install_names:
                continue
            if dependency.startswith(("/System/Library/", "/usr/lib/")):
                continue
            if not dependency.startswith(("@rpath/", "@loader_path/", "@executable_path/")):
                raise RuntimeError(f"External dependency in {path}: {dependency}")
        build = subprocess.check_output(["xcrun", "vtool", "-show-build", str(path)], text=True)
        for line in build.splitlines():
            fields = line.split()
            if fields and fields[0] == "minos":
                minimum_versions.append(tuple(int(part) for part in fields[1].split(".")))

    if not minimum_versions or binary_count == 0:
        raise RuntimeError("The bundle contains no macOS build-version metadata.")
    minimum_version = ".".join(str(part) for part in max(minimum_versions))
    plist_path = bundle / "Contents" / "Info.plist"
    with plist_path.open("rb") as plist_file:
        metadata = plistlib.load(plist_file)
    metadata["LSMinimumSystemVersion"] = minimum_version
    with plist_path.open("wb") as plist_file:
        plistlib.dump(metadata, plist_file)
    print(f"Verified {binary_count} Mach-O files; minimum macOS {minimum_version}.")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("Usage: verify-bundle.py APP_BUNDLE")
    inspect_bundle(Path(sys.argv[1]).resolve())
