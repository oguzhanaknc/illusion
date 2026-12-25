"""Runs `cmake` with the given arguments, again after a pause while a dependency download fails.

GitHub's file hosts answer HTTP 503 for minutes at a time, and one such answer among some thirty downloads
fails the whole configure step. FetchContent keeps what it has already downloaded, so another run only fetches
the rest. Every other error fails at once.

    python tools/ci/configure.py --preset ci-linux-clang
"""

from __future__ import annotations

import subprocess
import sys
import time
from collections.abc import Callable, Sequence

# The host's cache repeats an error for up to five minutes, and more than one file can meet one.
PAUSES = (30, 60, 120, 240, 300, 300)
# CMake's wording when no attempt to fetch a file succeeded, not when a file had the wrong hash.
DOWNLOAD_ERRORS = ("Each download failed!", "Failed to clone repository")


def run_cmake(arguments: Sequence[str]) -> tuple[int, bool]:
    """Runs cmake, passing its output on; returns its exit code and whether a download failed."""
    download_failed = False
    with subprocess.Popen(["cmake", *arguments], stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        assert process.stdout is not None
        for line in process.stdout:
            sys.stdout.buffer.write(line)
            sys.stdout.buffer.flush()
            text = line.decode("utf-8", "replace")
            download_failed = download_failed or any(error in text for error in DOWNLOAD_ERRORS)
    return process.returncode, download_failed


def configure(run: Callable[[], tuple[int, bool]], sleep: Callable[[float], None] = time.sleep) -> int:
    """Calls @p run until it succeeds, fails for another reason than a download, or no pause is left."""
    for pause in PAUSES:
        code, download_failed = run()
        if code == 0 or not download_failed:
            return code
        print(f"A download failed; configuring again in {pause} s.", flush=True)
        sleep(pause)
    return run()[0]


if __name__ == "__main__":
    sys.exit(configure(lambda: run_cmake(sys.argv[1:])))
