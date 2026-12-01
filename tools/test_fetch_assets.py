"""Tests of the shared asset fetcher; run by CI (Format job):

    python -m unittest discover -s tools -p "test_fetch_assets.py"
"""

import contextlib
import hashlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import fetch_assets  # noqa: E402


class FakeResponse(io.BytesIO):
    def __enter__(self):
        return self

    def __exit__(self, *arguments):
        self.close()


class FakeNetwork:
    """An opener serving bytes by URL and counting the requests."""

    def __init__(self, files):
        self.files = files
        self.requests = []

    def __call__(self, request, timeout=None):
        self.requests.append(request.full_url)
        return FakeResponse(self.files[request.full_url])


def entry_for(path, data):
    return fetch_assets.Entry(path, f"https://example.test/{path}", len(data), hashlib.sha256(data).hexdigest())


class FetchPackTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        base = Path(self.directory.name)
        self.root = base / "pack"
        self.cache = base / "cache"
        self.override = base / "override"
        self.data = {"a/one.bin": b"first file", "two.bin": b"second file" * 100}
        self.entries = [entry_for(path, data) for path, data in self.data.items()]
        self.pack = fetch_assets.Pack("sample", self.root, self.entries)
        self.network = FakeNetwork({entry.url: self.data[entry.path] for entry in self.entries})
        self.log = []

    def tearDown(self):
        self.directory.cleanup()

    def fetch(self, override=None, check=False):
        return fetch_assets.fetch_pack(self.pack, self.cache, override, check, log=self.log.append,
                                       opener=self.network)

    def test_downloads_through_the_cache_and_keeps_verified_files(self):
        self.assertEqual(self.fetch(), [])
        for path, data in self.data.items():
            self.assertEqual((self.root / path).read_bytes(), data)
        self.assertEqual(len(self.network.requests), 2)
        self.assertEqual(self.fetch(), [])
        self.assertEqual(len(self.network.requests), 2)

    def test_a_cached_file_is_not_downloaded_again_for_another_folder(self):
        self.fetch()
        other = fetch_assets.Pack("other", self.root.parent / "other", self.entries)
        fetch_assets.fetch_pack(other, self.cache, None, log=self.log.append, opener=self.network)
        self.assertEqual(len(self.network.requests), 2)
        self.assertEqual((other.root / "two.bin").read_bytes(), self.data["two.bin"])

    def test_a_changed_file_is_replaced_and_check_reports_it_without_writing(self):
        self.fetch()
        (self.root / "two.bin").write_bytes(b"tampered")
        self.assertEqual(self.fetch(check=True), ["two.bin"])
        self.assertEqual((self.root / "two.bin").read_bytes(), b"tampered")
        self.assertEqual(self.fetch(), [])
        self.assertEqual((self.root / "two.bin").read_bytes(), self.data["two.bin"])

    def test_check_downloads_nothing(self):
        self.assertEqual(sorted(self.fetch(check=True)), sorted(self.data))
        self.assertEqual(self.network.requests, [])
        self.assertFalse(self.root.exists())

    def test_a_download_that_differs_from_the_pin_is_refused_and_leaves_nothing_behind(self):
        wrong = fetch_assets.Entry("a/one.bin", "https://example.test/one", 10, "0" * 64)
        self.network.files[wrong.url] = b"0123456789"
        pack = fetch_assets.Pack("sample", self.root, [wrong])
        with self.assertRaisesRegex(RuntimeError, "changed upstream"):
            fetch_assets.fetch_pack(pack, self.cache, None, log=self.log.append, opener=self.network)
        self.assertFalse((self.root / "a" / "one.bin").exists())
        leftovers = [p for p in self.cache.rglob("*") if p.is_file()] if self.cache.exists() else []
        self.assertEqual(leftovers, [])

    def test_a_longer_download_than_pinned_is_refused(self):
        wrong = fetch_assets.Entry("x.bin", "https://example.test/x", 4, hashlib.sha256(b"abcd").hexdigest())
        self.network.files[wrong.url] = b"abcdefgh"
        pack = fetch_assets.Pack("sample", self.root, [wrong])
        with self.assertRaises(RuntimeError):
            fetch_assets.fetch_pack(pack, self.cache, None, log=self.log.append, opener=self.network)

    def test_the_local_override_wins_with_a_warning_and_needs_no_network(self):
        mine = self.override / "sample" / "two.bin"
        mine.parent.mkdir(parents=True)
        mine.write_bytes(b"my own pack")
        self.fetch(self.override)
        self.assertEqual((self.root / "two.bin").read_bytes(), b"my own pack")
        self.assertTrue(any("local override" in line for line in self.log))
        self.assertEqual(self.network.requests, ["https://example.test/a/one.bin"])
        self.assertEqual(self.fetch(self.override, check=True), [])

    def test_an_override_equal_to_the_pin_has_no_warning(self):
        mine = self.override / "sample" / "a" / "one.bin"
        mine.parent.mkdir(parents=True)
        mine.write_bytes(self.data["a/one.bin"])
        self.fetch(self.override)
        self.assertFalse(any("warning" in line for line in self.log))

    def test_check_reports_a_file_that_is_not_the_override(self):
        self.fetch()
        mine = self.override / "sample" / "two.bin"
        mine.parent.mkdir(parents=True)
        mine.write_bytes(b"newer")
        self.assertEqual(self.fetch(self.override, check=True), ["two.bin"])

    def test_unsafe_paths_are_refused(self):
        for path in ("../escape.bin", "/absolute.bin", "a//b.bin", "C:/drive.bin", "a/./b.bin", ""):
            with self.assertRaises(ValueError, msg=path):
                fetch_assets.check_relative(path)
        self.assertEqual(fetch_assets.check_relative("a/b.bin"), "a/b.bin")


class ManifestTest(unittest.TestCase):
    @staticmethod
    def write(directory, document):
        path = Path(directory) / "pack.json"
        path.write_text(json.dumps(document), encoding="utf-8")
        return path

    @staticmethod
    def valid():
        return {"pack": "forest", "root": "out",
                "files": [{"path": "a/b.bin", "url": "https://example.test/b", "size": 3, "sha256": "ab" * 32}]}

    def test_a_manifest_is_read_relative_to_its_folder(self):
        with tempfile.TemporaryDirectory() as directory:
            pack = fetch_assets.load_manifest(self.write(directory, self.valid()))
            self.assertEqual(pack.name, "forest")
            self.assertEqual(pack.root, (Path(directory) / "out").resolve())
            self.assertEqual(pack.entries, [fetch_assets.Entry("a/b.bin", "https://example.test/b", 3, "ab" * 32)])

    def test_every_invalid_manifest_is_refused_with_its_location(self):
        def with_file(**changes):
            document = self.valid()
            document["files"][0].update(changes)
            return document

        bad = [
            ("pack", {**self.valid(), "pack": "a/b"}),
            ("root", {**self.valid(), "root": ""}),
            ("relative path", with_file(path="../x")),
            ("size", with_file(size=-1)),
            ("size", with_file(size="3")),
            ("https", with_file(url="http://example.test/b")),
            ("sha256", with_file(sha256="xyz")),
            ("sha256", with_file(sha256="AB" * 32)),
            ("needs", {**self.valid(), "files": [{"path": "a"}]}),
            ("twice", {**self.valid(), "files": self.valid()["files"] * 2}),
            ("object", []),
        ]
        with tempfile.TemporaryDirectory() as directory:
            for expected, document in bad:
                with self.assertRaisesRegex(ValueError, expected, msg=str(document)):
                    fetch_assets.load_manifest(self.write(directory, document))

    def test_the_command_line_checks_a_pack_and_reports_a_bad_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            manifest = self.write(directory, self.valid())
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                checked = fetch_assets.main([str(manifest), "--check", "--cache", str(Path(directory) / "c")])
                refused = fetch_assets.main([str(Path(directory) / "missing.json")])
            self.assertEqual(checked, 1)
            self.assertEqual(refused, 2)


class DefaultsTest(unittest.TestCase):
    def test_the_environment_chooses_the_cache_and_the_override(self):
        names = (fetch_assets.CACHE_VARIABLE, fetch_assets.OVERRIDE_VARIABLE)
        saved = {name: os.environ.get(name) for name in names}
        try:
            os.environ[fetch_assets.CACHE_VARIABLE] = "/somewhere/cache"
            os.environ[fetch_assets.OVERRIDE_VARIABLE] = "/somewhere/mine"
            self.assertEqual(fetch_assets.default_cache_dir(), Path("/somewhere/cache"))
            self.assertEqual(fetch_assets.default_override_dir(), Path("/somewhere/mine"))
            for name in names:
                del os.environ[name]
            self.assertIsNone(fetch_assets.default_override_dir())
            self.assertEqual(fetch_assets.default_cache_dir().parts[-2:], ("illusion", "assets"))
            self.assertNotIn(Path(__file__).resolve().parent.parent, fetch_assets.default_cache_dir().parents)
        finally:
            for name, value in saved.items():
                if value is None:
                    os.environ.pop(name, None)
                else:
                    os.environ[name] = value


if __name__ == "__main__":
    unittest.main()
