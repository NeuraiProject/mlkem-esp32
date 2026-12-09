#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
A stand-in for the GitHub CLI, gh, for the test of the release logic.

It keeps the releases of an imaginary repository in a directory, and it can
be told to fail at a chosen call. It knows the commands that
scripts/release.sh uses and nothing else: any other command, flag or JSON
field is an error, so that a change in the script cannot go untested.

    gh release list --limit N --json tagName,isDraft
                    --jq '.[] | "\\(.tagName) \\(.isDraft)"'
    gh release view TAG --json assets --jq '.assets[].name'
    gh release create TAG --draft --target COMMIT --title TITLE
                    --notes-file FILE
    gh release upload TAG FILE... [--clobber]
    gh release download TAG --pattern NAME --dir DIRECTORY
    gh release edit TAG --draft=false
    gh release delete TAG --yes

What it imitates of GitHub, because the script depends on it:

  - a draft has no tag. Publishing a draft creates the tag, on the commit
    the draft names, in the git repository that FAKE_GH_ORIGIN points to; if
    the tag is there already it is left where it is;
  - several drafts can carry the same tag name, also the name of a release
    that is published. A command that names a tag finds the published
    release, or else a draft. With both, the real gh may find either, and
    this stand-in stops with "not implemented": the script must never
    name a tag in that state;
  - a tag has one published release at most: a second one cannot be
    published;
  - a file cannot be uploaded twice under one name without --clobber.

Environment:

  FAKE_GH_STATE   the directory with the state. It holds
                    releases/<id>/tag, draft, target, title, notes
                    releases/<id>/assets/<file>
                    log       one line per call since the test emptied it:
                              "<command> <tag at that moment: tag|no-tag|->
                              <ok|failed-before|failed-after>"
                    all-calls every call ever made, as a JSON list per line
                    calls     how many calls since the test removed it
  FAKE_GH_ORIGIN  the bare git repository that plays GitHub's
  FAKE_GH_FAIL    "N" makes call number N fail before it does anything;
                  "N:after" makes it fail after it has taken effect, like a
                  connection lost while waiting for the answer
  FAKE_GH_DAMAGE  the name of a file that arrives with one bit changed when
                  it is uploaded, and gh reports nothing
  FAKE_GH_TAG_ELSEWHERE
                  a commit on which the tag appears just before a draft is
                  published, as if somebody had pushed it at that moment:
                  the release then belongs to that tag
  FAKE_GH_TAG_LATE
                  seconds that the tag takes to show up after a draft is
                  published, or "never"

The test reads the state with two more commands, which gh does not have:

    fake_gh.py --state        one line per release, oldest first:
                              "<tag> <draft|published> <target> <files>"
    fake_gh.py --check-real GH FILE...
                              give every command line recorded in the
                              all-calls files to the real gh with --help
                              added, which makes gh parse the flags and do
                              nothing else: a flag that gh does not have is
                              an error. Paths and commits are replaced by a
                              word first, so that each form is tried once
"""

import fnmatch
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

LIST_JQ = '.[] | "\\(.tagName) \\(.isDraft)"'
ASSETS_JQ = ".assets[].name"


class Refused(Exception):
    """What gh would answer with an error message and exit status 1."""


class NotImplemented_(Exception):
    """The script used something this stand-in does not know."""


def state_dir() -> Path:
    return Path(os.environ["FAKE_GH_STATE"])


def releases():
    """Every release, oldest first."""
    base = state_dir() / "releases"
    if not base.is_dir():
        return []
    return sorted((d for d in base.iterdir() if d.is_dir()),
                  key=lambda d: int(d.name))


def read(release: Path, field: str) -> str:
    return (release / field).read_text()


def is_draft(release: Path) -> bool:
    return read(release, "draft") == "true"


def find(tag: str) -> Path:
    """The release that a tag names: the published one, or else a draft."""
    matching = [r for r in releases() if read(r, "tag") == tag]
    published = [r for r in matching if not is_draft(r)]
    if published and len(published) < len(matching):
        # gh asks for the published release and for a draft at once and
        # takes the first answer: which one it gets is a matter of luck.
        raise NotImplemented_(f"a published release and a draft are both "
                              f"named {tag}: the real gh may take either")
    if matching:
        return matching[-1]
    raise Refused("release not found")


def git(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["git", "-C", os.environ["FAKE_GH_ORIGIN"], *args],
                          capture_output=True, text=True, check=False)


def tag_exists(tag: str) -> bool:
    return git("rev-parse", "-q", "--verify", f"refs/tags/{tag}").returncode == 0


def parse(args, value_flags, bool_flags):
    """Split args into positionals and flags, refusing unknown flags."""
    positional, flags = [], {}
    i = 0
    while i < len(args):
        arg = args[i]
        if arg.startswith("--"):
            name, eq, value = arg.partition("=")
            if name in value_flags:
                if not eq:
                    i += 1
                    if i >= len(args):
                        raise NotImplemented_(f"{name} needs a value")
                    value = args[i]
                flags[name] = value
            elif name in bool_flags:
                flags[name] = value if eq else "true"
            else:
                raise NotImplemented_(f"flag {arg}")
        elif arg.startswith("-"):
            raise NotImplemented_(f"flag {arg}")
        else:
            positional.append(arg)
        i += 1
    return positional, flags


def need(flags, *names):
    for name in names:
        if name not in flags:
            raise NotImplemented_(f"this stand-in expects {name}")


def cmd_list(args):
    positional, flags = parse(args, {"--limit", "--json", "--jq"}, set())
    need(flags, "--limit", "--json", "--jq")
    if positional or flags["--json"] != "tagName,isDraft" or flags["--jq"] != LIST_JQ:
        raise NotImplemented_(f"release list {args}")
    shown = list(reversed(releases()))[:int(flags["--limit"])]
    for release in shown:
        print(read(release, "tag"), read(release, "draft"))


def cmd_view(args):
    positional, flags = parse(args, {"--json", "--jq"}, set())
    need(flags, "--json", "--jq")
    if len(positional) != 1 or flags["--json"] != "assets" or flags["--jq"] != ASSETS_JQ:
        raise NotImplemented_(f"release view {args}")
    release = find(positional[0])
    for asset in sorted((release / "assets").iterdir()):
        print(asset.name)


def cmd_create(args):
    positional, flags = parse(args, {"--target", "--title", "--notes-file"},
                              {"--draft"})
    need(flags, "--draft", "--target", "--title", "--notes-file")
    if len(positional) != 1 or flags["--draft"] != "true":
        raise NotImplemented_(f"release create {args}: only drafts, without files")
    tag = positional[0]
    notes = Path(flags["--notes-file"]).read_text()
    base = state_dir() / "releases"
    base.mkdir(parents=True, exist_ok=True)
    number = max([int(r.name) for r in releases()] + [0]) + 1
    release = base / str(number)
    (release / "assets").mkdir(parents=True)
    (release / "tag").write_text(tag)
    (release / "draft").write_text("true")
    (release / "target").write_text(flags["--target"])
    (release / "title").write_text(flags["--title"])
    (release / "notes").write_text(notes)


def cmd_upload(args):
    positional, flags = parse(args, set(), {"--clobber"})
    if len(positional) < 2:
        raise NotImplemented_(f"release upload {args}")
    release = find(positional[0])
    files = [Path(name) for name in positional[1:]]
    for file in files:
        if not file.is_file():
            raise Refused(f"open {file}: no such file or directory")
        if (release / "assets" / file.name).exists() and "--clobber" not in flags:
            raise Refused(f"asset under the same name already exists: [{file.name}]")
    for file in files:
        data = file.read_bytes()
        if file.name == os.environ.get("FAKE_GH_DAMAGE") and data:
            data = data[:-1] + bytes([data[-1] ^ 1])
        (release / "assets" / file.name).write_bytes(data)


def cmd_download(args):
    positional, flags = parse(args, {"--pattern", "--dir"}, set())
    need(flags, "--pattern", "--dir")
    if len(positional) != 1:
        raise NotImplemented_(f"release download {args}")
    release = find(positional[0])
    assets = [a for a in sorted((release / "assets").iterdir())
              if fnmatch.fnmatchcase(a.name, flags["--pattern"])]
    if not assets:
        raise Refused("no assets match the file pattern")
    target = Path(flags["--dir"])
    target.mkdir(parents=True, exist_ok=True)
    for asset in assets:
        if (target / asset.name).exists():
            raise Refused(f"{asset.name} already exists (use `--clobber` to overwrite)")
        shutil.copyfile(asset, target / asset.name)


def cmd_edit(args):
    positional, flags = parse(args, set(), {"--draft"})
    if len(positional) != 1 or flags.get("--draft") != "false":
        raise NotImplemented_(f"release edit {args}: only --draft=false")
    tag = positional[0]
    release = find(tag)
    if not is_draft(release):
        return  # already published: nothing changes
    for other in releases():
        if read(other, "tag") == tag and not is_draft(other):
            raise Refused("HTTP 422: Validation Failed: tag_name already_exists")
    target = read(release, "target")
    elsewhere = os.environ.get("FAKE_GH_TAG_ELSEWHERE")
    if elsewhere and not tag_exists(tag):
        git("update-ref", f"refs/tags/{tag}", elsewhere)
    if not tag_exists(tag):
        if git("cat-file", "-e", f"{target}^{{commit}}").returncode != 0:
            raise Refused("HTTP 422: Validation Failed: target_commitish is invalid")
        late = os.environ.get("FAKE_GH_TAG_LATE")
        if late == "never":
            pass
        elif late:
            # A process of its own, which outlives this one.
            subprocess.Popen(
                ["sh", "-c", 'sleep "$1"; git -C "$2" update-ref "refs/tags/$3" "$4"',
                 "late-tag", late, os.environ["FAKE_GH_ORIGIN"], tag, target],
                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL, start_new_session=True)
        else:
            created = git("update-ref", f"refs/tags/{tag}", target)
            if created.returncode != 0:
                raise Refused(f"could not create the tag: {created.stderr.strip()}")
    (release / "draft").write_text("false")


def cmd_delete(args):
    positional, flags = parse(args, set(), {"--yes"})
    need(flags, "--yes")
    if len(positional) != 1:
        raise NotImplemented_(f"release delete {args}")
    shutil.rmtree(find(positional[0]))


COMMANDS = {"list": cmd_list, "view": cmd_view, "create": cmd_create,
            "upload": cmd_upload, "download": cmd_download, "edit": cmd_edit,
            "delete": cmd_delete}


def show_state():
    for release in releases():
        assets = ",".join(sorted(a.name for a in (release / "assets").iterdir()))
        print(read(release, "tag"),
              "draft" if is_draft(release) else "published",
              read(release, "target"), assets or "-")


def shape(argv):
    """A call without what changes from one run to the next: paths, commits."""
    return ["FILE" if arg.startswith("/") else
            "COMMIT" if re.fullmatch(r"[0-9a-f]{40}", arg) else arg
            for arg in argv]


def check_real(real, files):
    calls = set()
    for name in files:
        for line in Path(name).read_text().splitlines():
            calls.add(json.dumps(shape(json.loads(line))))
    refused = 0
    for line in sorted(calls):
        argv = json.loads(line)
        result = subprocess.run([real, *argv, "--help"], capture_output=True,
                                text=True, check=False)
        if result.returncode != 0:
            refused += 1
            message = result.stderr.strip().splitlines()
            print(f"the real gh does not accept: gh {' '.join(argv)}")
            print("  " + (message[0] if message else "(it gave no message)"))
    version = subprocess.run([real, "--version"], capture_output=True,
                             text=True, check=False).stdout.splitlines()
    print(f"{len(calls)} different command lines, {refused} refused by "
          f"{version[0] if version else real}")
    return 1 if refused or not calls else 0


def main(argv):
    if argv == ["--state"]:
        show_state()
        return 0
    if len(argv) >= 3 and argv[0] == "--check-real":
        return check_real(argv[1], argv[2:])

    state = state_dir()
    state.mkdir(parents=True, exist_ok=True)
    with open(state / "all-calls", "a", encoding="utf-8") as record:
        record.write(json.dumps(argv) + "\n")
    counter = state / "calls"
    number = int(counter.read_text()) + 1 if counter.exists() else 1
    counter.write_text(str(number))

    command = argv[1] if len(argv) > 1 else "?"
    tag = next((a for a in argv[2:] if not a.startswith("-")), None)
    if command in ("list",):
        tag = None
    at_tag = "-" if tag is None else ("tag" if tag_exists(tag) else "no-tag")

    def log(result):
        with open(state / "log", "a", encoding="utf-8") as file:
            file.write(f"{command} {at_tag} {result}\n")

    wanted, _, mode = os.environ.get("FAKE_GH_FAIL", "").partition(":")
    failing = wanted != "" and int(wanted) == number
    if failing and mode != "after":
        log("failed-before")
        print("fake gh: simulated failure, before the call took effect", file=sys.stderr)
        return 1

    if len(argv) < 2 or argv[0] != "release" or command not in COMMANDS:
        log("not-implemented")
        print(f"fake gh: not implemented: gh {' '.join(argv)}", file=sys.stderr)
        return 2
    try:
        COMMANDS[command](argv[2:])
    except Refused as refusal:
        log("refused")
        print(refusal, file=sys.stderr)
        return 1
    except NotImplemented_ as missing:
        log("not-implemented")
        print(f"fake gh: not implemented: {missing}", file=sys.stderr)
        return 2

    if failing:
        log("failed-after")
        print("fake gh: simulated failure, after the call took effect", file=sys.stderr)
        return 1
    log("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
