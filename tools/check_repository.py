"""Check the Git index without reading untracked files or needing a game image."""
from pathlib import Path, PurePosixPath
import posixpath
import re
import subprocess
from urllib.parse import unquote, urlsplit


ROOT = Path(__file__).resolve().parents[1]
MODULES = {
    "third_party/flycast": "https://github.com/craigshaw/flycast.git",
    "third_party/dream-recomp": "https://github.com/phobos665/dream-recomp.git",
}
# Also catch files moved out of their normal ignored directories.
LOCAL = {"private", "build", "chd", ".tools", ".agents", ".codex", "generated", "captures"}
MEDIA = {".bin", ".chd", ".gdi", ".cue", ".cdi", ".iso", ".raw", ".afs", ".tbl", ".adx",
         ".sav", ".f355rec", ".f355state", ".exe", ".dll", ".obj", ".pdb", ".zip", ".7z"}
OUTPUTS = {"f355.files", "iso.root", "kernel.inc", "guarded_kernels.inc", "selection.json",
           "candidate.json", "generation.json", "agents.md"}
LINK = re.compile(r"""(?:\]\(|(?:href|src)=["'])([^"'\s)]+)""")


def git(root, *args):
    return subprocess.check_output(["git", *args], cwd=root).decode("utf-8")


def check_links(pages, paths):
    targets = set(paths)
    for path in paths:
        targets.update(str(p) for p in PurePosixPath(path).parents)
    headings = {}
    for name, text in pages.items():
        titles = re.findall(r"^#{1,6}\s+(.+)$", text, re.MULTILINE)
        headings[name] = {re.sub(r"[^\w -]", "", t.lower()).strip().replace(" ", "-")
                          for t in titles}
    for page, text in pages.items():
        for link in LINK.findall(text):
            url = urlsplit(link)
            if url.scheme or url.netloc:
                continue
            path = page
            if url.path:
                path = posixpath.normpath(posixpath.join(posixpath.dirname(page), unquote(url.path)))
            if path not in targets:
                yield f"{page}: untracked link target {link}"
            elif url.fragment and path in pages and unquote(url.fragment) not in headings[path]:
                yield f"{page}: missing heading {link}"


def check(root):
    # Use the project's ignore rules, independent of personal Git excludes.
    ignored = git(root, "ls-files", "-ci", "-z", "--exclude-per-directory=.gitignore")
    for path in ignored.split("\0"):
        if path:
            yield f"{path}: tracked despite .gitignore"

    index = git(root, "ls-files", "-z", "--format=%(objectmode) %(eolinfo:index) %(path)")
    paths, modules, pages = set(), set(), {}
    for entry in index.rstrip("\0").split("\0"):
        mode, eol, path = entry.split(" ", 2)
        paths.add(path)
        p = PurePosixPath(path.lower())
        if mode == "160000":
            modules.add(path)
        elif (LOCAL.intersection(p.parts) or p.suffix in MEDIA or p.name in OUTPUTS
              or p.match("cpu-*.cpp")):
            yield f"{path}: local file, game data or generated output"
        elif eol == "-text":
            if path != "src/runtime/app/motegi.png" and not (str(p.parent) == "docs/images" and p.suffix == ".webp"):
                yield f"{path}: unexpected binary"
        elif p.suffix == ".md":
            pages[path] = git(root, "show", ":" + path)

    if modules != MODULES.keys():
        yield "Expected pinned Git submodules: " + ", ".join(MODULES)
    for name, url in MODULES.items():
        for key, expected in (("path", name), ("url", url)):
            value = subprocess.run(["git", "config", "--blob=:.gitmodules", "--get-all",
                                    f"submodule.{name}.{key}"], cwd=root, capture_output=True, text=True)
            if value.returncode or value.stdout.splitlines() != [expected]:
                yield f".gitmodules: expected {key} {expected}"
    yield from check_links(pages, paths)


if __name__ == "__main__":
    errors = list(check(ROOT))
    if errors:
        raise SystemExit("\n".join(errors))
    print("Tracked files, submodules and local documentation links passed.")
