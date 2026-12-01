"""Fetches the third-party assets of the samples and games: pinned files from a pack manifest.

Nothing it fetches is committed. A pack names its files with a path, a URL, a size in bytes and a SHA-256; a
file is used only when both match. Where a file comes from, in this order:

  1. the local override folder (`--override`, or the environment variable ILLUSION_ASSET_OVERRIDE): the
     owner's own packs, laid out as `<override>/<pack>/<path>`; they are copied as they are, so they may
     differ from the pinned file (a warning says so);
  2. the file already in the pack's folder, when its size and SHA-256 match;
  3. the cache folder (`--cache`, or ILLUSION_ASSET_CACHE, else a folder under the user's cache directory,
     never inside the repository), which keeps every download once by its SHA-256;
  4. the URL, downloaded into the cache first.

A manifest is a JSON file:

    {"pack": "forest", "root": "assets/external",
     "files": [{"path": "fern/fern.gltf", "url": "https://...", "size": 6899, "sha256": "..."}]}

`root` is relative to the manifest (or absolute) and `path` relative to `root` without `..`. Run it from
anywhere, with no packages beyond the Python standard library:

    python tools/fetch_assets.py path/to/pack.json            # fetch what is missing
    python tools/fetch_assets.py path/to/pack.json --check    # only verify what is there

Samples with more to prepare than downloads (the tech demo) import this module and call fetch_pack().
"""

import argparse
import hashlib
import json
import os
import shutil
import sys
import tempfile
import urllib.request
from pathlib import Path
from typing import Callable, Iterable, NamedTuple, Optional

USER_AGENT = "illusion-fetch-assets/2.0"
CACHE_VARIABLE = "ILLUSION_ASSET_CACHE"
OVERRIDE_VARIABLE = "ILLUSION_ASSET_OVERRIDE"
BLOCK_SIZE = 1 << 20


class Entry(NamedTuple):
    """One pinned file of a pack."""

    path: str
    url: str
    size: int
    sha256: str


class Pack(NamedTuple):
    """A named list of files and the folder they are written into."""

    name: str
    root: Path
    entries: list


def default_cache_dir() -> Path:
    """The cache folder: ILLUSION_ASSET_CACHE, else the user's cache directory (outside any repository)."""
    configured = os.environ.get(CACHE_VARIABLE)
    if configured:
        return Path(configured)
    if sys.platform == "win32":
        base = Path(os.environ.get("LOCALAPPDATA") or Path.home() / "AppData" / "Local")
    elif sys.platform == "darwin":
        base = Path.home() / "Library" / "Caches"
    else:
        base = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache")
    return base / "illusion" / "assets"


def default_override_dir() -> Optional[Path]:
    """The local override folder of ILLUSION_ASSET_OVERRIDE, or None."""
    configured = os.environ.get(OVERRIDE_VARIABLE)
    return Path(configured) if configured else None


def sha256_of(path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        for block in iter(lambda: file.read(BLOCK_SIZE), b""):
            digest.update(block)
    return digest.hexdigest()


def is_verified(path: Path, size: int, digest: str) -> bool:
    """True if @p path is a file of exactly @p size bytes with the SHA-256 @p digest."""
    return path.is_file() and path.stat().st_size == size and sha256_of(path) == digest


def check_relative(path: str) -> str:
    """Returns @p path when it is a plain relative path under its folder; raises ValueError otherwise."""
    parts = path.replace("\\", "/").split("/")
    if not path or path.startswith(("/", "\\")) or ":" in parts[0] or any(p in ("", ".", "..") for p in parts):
        raise ValueError(f"'{path}' is not a relative path inside the pack")
    return path


def cache_path(cache: Path, digest: str) -> Path:
    return cache / digest[:2] / digest


def replace_atomically(source: Path, target: Path) -> None:
    os.replace(source, target)


def copy_atomically(source: Path, target: Path) -> None:
    """Copies @p source to @p target through a temporary file, so an interrupted run leaves no half file."""
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as temporary:
        temporary_name = temporary.name
    try:
        shutil.copyfile(source, temporary_name)
        replace_atomically(Path(temporary_name), target)
    except BaseException:
        Path(temporary_name).unlink(missing_ok=True)
        raise


def download(url: str, target: Path, size: int, digest: str,
             opener: Callable = urllib.request.urlopen) -> None:
    """Downloads @p url to @p target, which only appears when its size and SHA-256 are the pinned ones."""
    target.parent.mkdir(parents=True, exist_ok=True)
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    hasher = hashlib.sha256()
    received = 0
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as temporary:
        temporary_name = temporary.name
        try:
            with opener(request, timeout=60) as response:
                for block in iter(lambda: response.read(BLOCK_SIZE), b""):
                    received += len(block)
                    if received > size:
                        break
                    hasher.update(block)
                    temporary.write(block)
        except BaseException:
            temporary.close()
            Path(temporary_name).unlink(missing_ok=True)
            raise
    if received != size or hasher.hexdigest() != digest:
        Path(temporary_name).unlink(missing_ok=True)
        raise RuntimeError(f"{url}: unexpected content ({received} bytes); the pinned file changed upstream")
    replace_atomically(Path(temporary_name), target)


def fetch_pack(pack: Pack, cache: Optional[Path] = None, override: Optional[Path] = None, check: bool = False,
               log: Callable[[str], None] = print, opener: Callable = urllib.request.urlopen) -> list:
    """Makes every file of @p pack exist under pack.root (see the module comment for where it comes from).
    With @p check nothing is written: returns the paths that are missing or changed. Otherwise returns the
    paths that are still missing, which is none unless a download raised."""
    cache = cache if cache is not None else default_cache_dir()
    missing = []
    for entry in pack.entries:
        relative = check_relative(entry.path)
        target = pack.root / relative
        local = override / pack.name / relative if override is not None else None
        if local is not None and local.is_file():
            if target.is_file() and target.stat().st_size == local.stat().st_size and sha256_of(target) == sha256_of(local):
                continue
            if check:
                log(f"differs from the local override: {entry.path}")
                missing.append(entry.path)
                continue
            if not is_verified(local, entry.size, entry.sha256):
                log(f"warning: {entry.path} comes from the local override and differs from the pinned file")
            log(f"copying {entry.path} from {local}")
            copy_atomically(local, target)
            continue
        if is_verified(target, entry.size, entry.sha256):
            continue
        if check:
            log(f"missing or changed: {entry.path}")
            missing.append(entry.path)
            continue
        cached = cache_path(cache, entry.sha256)
        if not is_verified(cached, entry.size, entry.sha256):
            log(f"downloading {entry.path} ({entry.size / 1e6:.1f} MB)")
            download(entry.url, cached, entry.size, entry.sha256, opener)
        copy_atomically(cached, target)
    return missing


def load_manifest(path) -> Pack:
    """Reads the JSON manifest at @p path; raises ValueError naming the first problem."""
    path = Path(path)
    document = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(document, dict):
        raise ValueError(f"{path}: the manifest must be an object")
    name = document.get("pack")
    if not isinstance(name, str) or not name or any(c in name for c in "/\\:") or name in (".", ".."):
        raise ValueError(f"{path}: 'pack' must be a plain name")
    root = document.get("root")
    if not isinstance(root, str) or not root:
        raise ValueError(f"{path}: 'root' must be a folder")
    entries = []
    seen = set()
    for index, item in enumerate(document.get("files", [])):
        where = f"{path}: files[{index}]"
        try:
            entry = Entry(check_relative(item["path"]), item["url"], item["size"], item["sha256"])
        except (KeyError, TypeError) as error:
            raise ValueError(f"{where}: needs path, url, size and sha256") from error
        if (not isinstance(entry.size, int) or isinstance(entry.size, bool) or entry.size < 0 or
                not isinstance(entry.url, str) or not entry.url.startswith("https://") or
                not isinstance(entry.sha256, str) or len(entry.sha256) != 64 or
                any(c not in "0123456789abcdef" for c in entry.sha256)):
            raise ValueError(f"{where}: size must be a count of bytes, url an https URL and sha256 64 hex digits")
        if entry.path in seen:
            raise ValueError(f"{where}: '{entry.path}' is listed twice")
        seen.add(entry.path)
        entries.append(entry)
    return Pack(name, (path.parent / root).resolve(), entries)


def add_arguments(parser: argparse.ArgumentParser) -> None:
    """The options every fetcher shares: --check, --cache and --override."""
    parser.add_argument("--check", action="store_true", help="only verify the files that are there")
    parser.add_argument("--cache", type=Path, help=f"download cache (default: ${CACHE_VARIABLE} or the user's cache)")
    parser.add_argument("--override", type=Path,
                        help=f"folder of your own packs, <override>/<pack>/<path> (default: ${OVERRIDE_VARIABLE})")


def main(argv: Optional[Iterable[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("manifest", type=Path, help="the pack's JSON manifest")
    add_arguments(parser)
    arguments = parser.parse_args(None if argv is None else list(argv))
    try:
        pack = load_manifest(arguments.manifest)
    except (OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    override = arguments.override or default_override_dir()
    missing = fetch_pack(pack, arguments.cache, override, arguments.check)
    if arguments.check:
        print("all assets present" if not missing else f"{len(missing)} file(s) missing; run without --check")
        return 1 if missing else 0
    print(f"assets ready in {pack.root}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
