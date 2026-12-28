"""Exercise the publication check against a disposable Git index."""
from pathlib import Path
import tempfile
import unittest

import check_repository as repo


class RepositoryTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        repo.git(self.root, "init", "--quiet")
        repo.git(self.root, "config", "core.autocrlf", "false")
        self.stage(".gitmodules", (repo.ROOT / ".gitmodules").read_bytes())
        for name in repo.MODULES:
            repo.git(self.root, "update-index", "--add", "--cacheinfo", "160000", "1" * 40, name)

    def stage(self, name, data=b"example\n"):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        repo.git(self.root, "add", "--force", "--", name)
        return path

    def test_only_indexed_links_and_images_count(self):
        doc = self.stage("docs/guide.md", b"## First run\n")
        self.stage("docs/images/demo.webp", b"RIFF\0WEBP")
        self.stage("README.md", b'[Guide](docs/guide.md#first-run) <img src="docs/images/demo.webp">')
        doc.write_bytes(b"## Local edit\n")
        self.assertEqual(list(repo.check(self.root)), [])
        self.stage("README.md", b'[Guide](docs/guide.md#local-edit) <img src="docs/images/hidden.webp">')
        (self.root / "docs/images/hidden.webp").write_bytes(b"local")
        errors = list(repo.check(self.root))
        self.assertTrue(any("missing heading" in e for e in errors))
        self.assertTrue(any("hidden.webp" in e for e in errors))

    def test_forced_additions_and_renamed_binary(self):
        self.stage(".gitignore", b"/scratch/\n")
        for name in ("scratch/note.txt", "race.CHD", "cpu-driving-001.cpp", "player.sav"):
            self.stage(name)
        self.stage("photo.txt", b"a\0b").write_bytes(b"ordinary text")
        self.assertEqual({e.split(":")[0] for e in repo.check(self.root)},
                         {"scratch/note.txt", "race.CHD", "cpu-driving-001.cpp", "player.sav", "photo.txt"})

    def test_missing_pin_and_changed_url(self):
        repo.git(self.root, "update-index", "--force-remove", "third_party/flycast")
        self.stage(".gitmodules", (repo.ROOT / ".gitmodules").read_bytes().replace(
            b"phobos665", b"someone-else"))
        errors = list(repo.check(self.root))
        self.assertTrue(any("pinned Git submodules" in e for e in errors))
        self.assertTrue(any("expected url" in e for e in errors))
