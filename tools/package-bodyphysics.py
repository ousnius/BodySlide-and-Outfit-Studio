"""Packs BodyPhysics as an archive Mod Organizer 2 installs: CalienteTools/BodyPhysics/... at its root.

    python tools/package-bodyphysics.py <out.zip> [--build <build folder>] [--config <configuration>]

The archive holds the exe, res, the read-me and the license; no debug symbols and no settings.
"""
import argparse
import hashlib
import os
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE = "CalienteTools/BodyPhysics/"


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def crlf(path):
    # Windows' Notepad shows the read-me and the license either way; CRLF keeps older editors happy too
    with open(path, "rb") as f:
        return f.read().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("out")
    parser.add_argument("--build", default=os.path.join(REPO, "build", "windows-x64-relwithdebinfo"))
    parser.add_argument("--config", default="RelWithDebInfo")
    args = parser.parse_args()

    exe = os.path.join(args.build, args.config, "BodyPhysics.exe")
    res = os.path.join(REPO, "res")
    if not os.path.isfile(exe):
        raise SystemExit(f"{exe} isn't built")
    if os.path.exists(args.out):
        raise SystemExit(f"{args.out} exists already")

    files = [(exe, BASE + "BodyPhysics.exe")]
    for root, dirs, names in os.walk(res):
        # Outfit Studio's MCP guides, which BodyPhysics doesn't read
        if os.path.normpath(root) == os.path.normpath(res) and "mcp" in dirs:
            dirs.remove("mcp")
        for name in sorted(names):
            full = os.path.join(root, name)
            files.append((full, BASE + "res/" + os.path.relpath(full, res).replace(os.sep, "/")))
    texts = [
        (os.path.join(REPO, "docs", "BodyPhysics", "ReadMe.txt"), BASE + "BodyPhysics - Read Me.txt"),
        (os.path.join(REPO, "LICENSE"), BASE + "LICENSE.txt"),
    ]

    with zipfile.ZipFile(args.out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for src, arc in files:
            z.write(src, arc)
        for src, arc in texts:
            z.writestr(arc, crlf(src))

    # Read back: every file's bytes equal the source's
    with zipfile.ZipFile(args.out) as z:
        bad = z.testzip()
        if bad:
            raise SystemExit(f"corrupt entry {bad}")
        names = z.namelist()
        for src, arc in files:
            if hashlib.sha256(z.read(arc)).hexdigest() != sha(src):
                raise SystemExit(f"mismatch {arc}")
        for src, arc in texts:
            if z.read(arc) != crlf(src):
                raise SystemExit(f"mismatch {arc}")
    print(f"{args.out}: {len(names)} files, {os.path.getsize(args.out) / 1e6:.1f} MB, exe sha256 {sha(exe)[:16]}")
    print("top level:", sorted({n.split('/')[0] for n in names}))


if __name__ == "__main__":
    main()
