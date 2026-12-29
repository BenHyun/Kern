#!/usr/bin/env python3
"""Fetch the firmware of the builds in builds.json and write README.md.

Run by the workflow on this branch. Firmware that is already here is kept.
"""
import hashlib
import io
import json
import os
import subprocess
import zipfile
from datetime import datetime, timedelta, timezone

REPO = os.environ.get("GITHUB_REPOSITORY", "BenHyun/Kern")
URL = f"https://github.com/{REPO}"
KST = timezone(timedelta(hours=9))
DEBUG_FILES = (".elf", ".map")
# Artifact names of the workflow that is started by hand.
BY_HAND = {"kern-guition-7": "guition_7_v3",
           "kern-goldfish-guition-7": "guition_7_v3-with-goldfish"}


def api(path):
    return subprocess.run(["gh", "api", f"repos/{REPO}/{path}"], check=True,
                          stdout=subprocess.PIPE).stdout


def app_info(bundle):
    """Version and ESP-IDF version from the app's description block."""
    app = bundle.read("kern.bin")
    if int.from_bytes(app[32:36], "little") != 0xABCD5432:
        raise SystemExit("kern.bin has no app description")
    text = lambda at, size: app[at:at + size].split(b"\0")[0].decode()
    return text(48, 32), text(144, 32)


def fetch(build, artifact):
    board = BY_HAND.get(artifact["name"]) or artifact["name"].removeprefix("firmware-")
    data = api(f"actions/artifacts/{artifact['id']}/zip")
    digest = "sha256:" + hashlib.sha256(data).hexdigest()
    if digest != artifact["digest"]:
        raise SystemExit(f"{artifact['name']}: wrong checksum")
    done = datetime.fromisoformat(artifact["created_at"].replace("Z", "+00:00"))
    path = f"{build['folder']}/kern-{board}-{build['commit'][:7]}.zip"
    os.makedirs(build["folder"], exist_ok=True)
    with zipfile.ZipFile(io.BytesIO(data)) as source:
        needed = json.loads(source.read("flasher_args.json"))["flash_files"]
        missing = set(needed.values()) - set(source.namelist())
        if missing:
            raise SystemExit(f"{artifact['name']}: no {missing}")
        version, idf = app_info(source)
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED,
                             compresslevel=9) as target:
            for name in sorted(source.namelist()):
                if not name.endswith(DEBUG_FILES):
                    entry = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
                    entry.compress_type = zipfile.ZIP_DEFLATED
                    target.writestr(entry, source.read(name))
    with open(path, "rb") as file:
        packed = file.read()
    return {"board": board, "path": path, "built": done.isoformat(),
            "size": len(packed), "sha256": hashlib.sha256(packed).hexdigest(),
            "version": version, "idf": idf}


def when(text):
    return datetime.fromisoformat(text).astimezone(KST).strftime(
        "%Y-%m-%d %H:%M")


def section(build):
    files = build["files"]
    short = build["commit"][:7]
    lines = [f"### {build['title']}", "",
             f"- **Commit**: [`{short}`]({URL}/commit/{build['commit']})"
             f" on `{build['branch']}`",
             f"- **What it contains**: {build['description']}",
             f"- **Checked**: {build['checked']}",
             f"- **Build log**: [run {build['run']}]"
             f"({URL}/actions/runs/{build['run']}), ESP-IDF {files[0]['idf']}"]
    if build.get("note"):
        lines.append(f"- **Note**: {build['note']}")
    lines += ["", "| Board | Built (KST) | Size | Download |", "|---|---|---|---|"]
    for f in files:
        lines.append(f"| `{f['board']}` | {when(f['built'])} | "
                     f"{f['size'] / 1e6:.1f} MB | [{os.path.basename(f['path'])}]"
                     f"({URL}/raw/firmware/{f['path']}) |")
    return "\n".join(lines) + "\n"


def main():
    with open("builds.json") as file:
        listing = json.load(file)
    known = {}
    if os.path.exists("files.json"):
        with open("files.json") as file:
            known = json.load(file)
    for build in listing["builds"]:
        key = str(build["run"])
        if key not in known:
            found = json.loads(api(f"actions/runs/{key}/artifacts?per_page=100"))
            known[key] = sorted(
                (fetch(build, a) for a in found["artifacts"]
                 if a["name"].startswith("firmware-") or a["name"] in BY_HAND), key=lambda f: f["board"])
            if not known[key]:
                raise SystemExit(f"run {key} has no firmware")
        build["files"] = known[key]
    with open("files.json", "w") as file:
        json.dump(known, file, indent=1)
        file.write("\n")
    with open("SHA256SUMS", "w") as file:
        for build in listing["builds"]:
            for f in build["files"]:
                file.write(f"{f['sha256']}  {f['path']}\n")
    with open("intro.md") as file:
        text = file.read()
    newest = listing["builds"][0]
    first = newest["files"][0]
    text = text.replace("{latest}", f"**Newest: [{os.path.basename(first['path'])}]"
                        f"({URL}/raw/firmware/{first['path']})**, built "
                        f"{when(first['built'])} KST from "
                        f"[`{newest['commit'][:7]}`]({URL}/commit/{newest['commit']})")
    with open("README.md", "w") as file:
        file.write(text + "\n" + "\n".join(map(section, listing["builds"])))


if __name__ == "__main__":
    main()
