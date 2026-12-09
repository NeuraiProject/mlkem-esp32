#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
The files that the host tests take from outside the repository.

Each one is pinned to an exact revision, named below, and to a SHA-256,
listed in scripts/pinned.sha256. They are downloaded once into a directory
that git ignores (test/.cache by default) and checked against the list every
time they are used. A file that is missing and cannot be downloaded, or that
does not have the recorded hash, is an error: nothing is skipped.

  acvp        NIST ACVP-Server, ML-KEM (FIPS 203) test vectors
  wycheproof  C2SP Wycheproof, ML-KEM test vectors
  kyber-py    an independent implementation of ML-KEM in pure Python, for
              the interoperability test

Usage:
  scripts/pinned.py                 download what is missing, check everything
  scripts/pinned.py acvp            only one of them
  scripts/pinned.py --offline       check without downloading: a missing file
                                    is an error
  scripts/pinned.py --record        after changing a revision below: download
                                    and write the hashes to pinned.sha256.
                                    Review what changed before committing.

The directory is --dir, or the environment variable MLKEM_PINNED_DIR, or
test/.cache. MLKEM_PINNED_OFFLINE=1 has the effect of --offline.

The list can also be checked by hand, from that directory:
  sha256sum -c <repository>/scripts/pinned.sha256

The other scripts import this file and call fetch().
"""

import argparse
import hashlib
import os
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HASHES = Path(__file__).resolve().parent / "pinned.sha256"

LEVELS = (512, 768, 1024)

SOURCES = {
    "acvp": {
        "title": "NIST ACVP-Server v1.1.0.44, ML-KEM vectors",
        "revision": "c719d09ba78c58c8a2083f0967c23fafb2e088bc",
        "url": "https://raw.githubusercontent.com/usnistgov/ACVP-Server/"
               "{revision}/gen-val/json-files/{file}",
        "files": [f"{name}/{part}.json"
                  for name in ("ML-KEM-keyGen-FIPS203",
                               "ML-KEM-encapDecap-FIPS203",
                               "ML-KEM-encapDecap-FIPS203-tr1")
                  for part in ("prompt", "expectedResults")],
    },
    "wycheproof": {
        "title": "C2SP Wycheproof, ML-KEM vectors",
        "revision": "c0cfeee0654850a5f407628a00381e6e685227cd",
        "url": "https://raw.githubusercontent.com/C2SP/wycheproof/"
               "{revision}/testvectors_v1/{file}",
        "files": [f"mlkem_{level}_{kind}.json"
                  for level in LEVELS
                  for kind in ("keygen_seed_test", "test", "encaps_test",
                               "semi_expanded_decaps_test")],
    },
    "kyber-py": {
        "title": "kyber-py 1.2.0 (PyPI wheel, pure Python)",
        "revision": "1.2.0",
        "url": "https://files.pythonhosted.org/packages/eb/50/"
               "0eda99082660ead34aebe2c212e40ff371ce7dd327d80c0980a7398f2d43/"
               "{file}",
        "files": ["kyber_py-1.2.0-py3-none-any.whl"],
    },
}


class PinnedError(Exception):
    pass


def default_dir() -> Path:
    return Path(os.environ.get("MLKEM_PINNED_DIR") or ROOT / "test" / ".cache")


def default_offline() -> bool:
    return os.environ.get("MLKEM_PINNED_OFFLINE", "") not in ("", "0")


def subdir(name: str) -> str:
    return f"{name}-{SOURCES[name]['revision']}"


def read_hashes() -> dict:
    """The recorded hashes: path relative to the cache directory -> sha256."""
    recorded = {}
    if HASHES.exists():
        for line in HASHES.read_text().splitlines():
            if line and not line.startswith("#"):
                digest, path = line.split("  ", 1)
                recorded[path] = digest
    return recorded


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def download(url: str, dest: Path) -> None:
    """Download url to dest, through a temporary file next to it."""
    dest.parent.mkdir(parents=True, exist_ok=True)
    part = dest.with_name(dest.name + ".part")
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=120) as response:
                part.write_bytes(response.read())
            break
        except OSError as error:
            if attempt == 3:
                raise PinnedError(f"cannot download {url}: {error}") from error
            time.sleep(2 ** attempt)
    part.replace(dest)


def fetch(name: str, directory=None, offline=None, record=None) -> Path:
    """Make sure every file of source `name` is in the cache and has its
    recorded hash; return the directory that holds them.

    With `record` (a dict), hashes are written into it instead of checked.
    """
    source = SOURCES[name]
    directory = Path(directory) if directory else default_dir()
    offline = default_offline() if offline is None else offline
    recorded = read_hashes()
    base = directory / subdir(name)
    for file in source["files"]:
        key = f"{subdir(name)}/{file}"
        path = base / file
        if record is None and key not in recorded:
            raise PinnedError(
                f"{HASHES.name} has no hash for {key}; "
                f"see --record in {Path(__file__).name}")
        fresh = False
        if not path.exists():
            if offline:
                raise PinnedError(f"{path} is missing and downloads are off")
            url = source["url"].format(revision=source["revision"], file=file)
            print(f"downloading {url}", file=sys.stderr)
            download(url, path)
            fresh = True
        digest = sha256(path)
        if record is not None:
            record[key] = digest
        elif digest != recorded[key]:
            if fresh:
                # Do not leave a wrong download behind as if it were cached.
                path.unlink()
            raise PinnedError(
                f"{key}: sha256 {digest}, {HASHES.name} has {recorded[key]}")
    return base


def write_hashes(recorded: dict) -> None:
    lines = ["# SHA-256 of the files that scripts/pinned.py downloads, each at",
             "# the revision that file names. Paths are relative to the cache",
             "# directory: sha256sum -c works from there.",
             "#",
             "# Written by scripts/pinned.py --record."]
    for name, source in SOURCES.items():
        lines += ["#", f"# {name}: {source['title']}"]
        lines += [f"{recorded[key]}  {key}"
                  for key in (f"{subdir(name)}/{file}" for file in source["files"])
                  if key in recorded]
    HASHES.write_text("\n".join(lines) + "\n")


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("sources", nargs="*", metavar="source",
                        help=f"which ones: {', '.join(SOURCES)} (default: all)")
    parser.add_argument("--dir", type=Path, help="cache directory")
    parser.add_argument("--offline", action="store_true", default=None,
                        help="do not download; a missing file is an error")
    parser.add_argument("--record", action="store_true",
                        help="write the hashes instead of checking them")
    args = parser.parse_args()
    unknown = [name for name in args.sources if name not in SOURCES]
    if unknown:
        parser.error(f"unknown source {unknown[0]}: "
                     f"choose from {', '.join(SOURCES)}")
    names = args.sources or list(SOURCES)
    recorded = read_hashes() if args.record else None
    try:
        for name in names:
            base = fetch(name, args.dir, args.offline, recorded)
            print(f"{name}: {len(SOURCES[name]['files'])} files "
                  f"{'recorded' if args.record else 'match ' + HASHES.name}, "
                  f"{SOURCES[name]['title']}, in {base}")
    except PinnedError as error:
        print(f"FAILED: {error}", file=sys.stderr)
        return 1
    if args.record:
        write_hashes(recorded)
        print(f"wrote {HASHES}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
