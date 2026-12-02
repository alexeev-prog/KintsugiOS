#!/usr/bin/env python3
"""Ensure the build FAT image is large enough for the installed system.

Older KintsugiOS trees shipped an 8 MiB image.  It cannot hold KCC, KGS,
KASM and the rest of the userspace.  Reformatting in place is unsafe because
the filesystem may contain user files, so keep the old image as a timestamped
backup and create a fresh 32 MiB FAT12 image.
"""

import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

SIZE = 32 * 1024 * 1024
image = Path(sys.argv[1])


def create() -> None:
    image.parent.mkdir(parents=True, exist_ok=True)
    temporary = image.with_suffix(image.suffix + ".new")
    with temporary.open("wb") as handle:
        handle.truncate(SIZE)
    subprocess.run(["mkfs.fat", "-F", "12", "-n", "KINTSUGIOS", str(temporary)], check=True)
    temporary.replace(image)


if image.exists() and image.stat().st_size >= SIZE:
    sys.exit(0)
if image.exists():
    backup = image.with_name(f"{image.name}.old-{int(time.time())}")
    shutil.move(image, backup)
    print(f"prepare_system_disk: preserved undersized image as {backup}")
create()
print(f"prepare_system_disk: created {image} ({SIZE // (1024 * 1024)} MiB)")
