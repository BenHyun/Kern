#!/usr/bin/env python3
"""Checks on a PC whether a board still holds a seed after it was erased.

Makes a random test seed, shows it as a SeedQR to load, and looks for it in the
RAM of the running board, before and after erasing. Opens a page in the browser.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
# The Python in the Windows package doesn't look beside the script by itself.
sys.path[:0] = [str(HERE), str(HERE / "lib")]
import qrcodegen  # noqa: E402
import seeds  # noqa: E402

PREFIX = "seed_check_"
MOST_SHOWN = 100
WORDLIST = (HERE / "english.txt").read_text().split()


def openocd():
    name = "openocd.exe" if os.name == "nt" else "openocd"
    local = HERE / "openocd-esp32"
    if local.is_dir():
        return [str(local / "bin" / name), "-s", str(local / "share/openocd/scripts")]
    return [name]


def read_ram(folder, progress):
    """Fills folder with <address>.bin files; ([(address, size)] unread, total)."""
    command = json.loads(os.environ.get("SEED_CHECK_OPENOCD", "null")) or openocd() + [
        "-c", "set ESP_FLASH_SIZE 0; set ESP_RTOS none", "-f", "board/esp32p4-builtin.cfg"]
    # Run inside the folder: its name may hold letters OpenOCD can't read.
    shutil.copy(HERE / "read_ram.tcl", folder)
    command += ["-c", "gdb port disabled; tcl port disabled; telnet port disabled",
                "-f", "read_ram.tcl", "-c", "read_ram ."]
    # In the same window, so that closing it ends OpenOCD as well.
    run = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL, cwd=folder, text=True, errors="replace")
    log, unread, total, finished, stopped = [], [], 0, False, False
    for line in run.stdout:
        log.append(line.rstrip())
        word = line.split()
        if line.startswith("TOTAL"):
            total = int(word[1])
        elif line.startswith("DONE") and total:
            progress(int(word[1]) / total)
        elif line.startswith("UNREAD"):
            unread.append((int(word[1], 16), int(word[2], 0)))
        elif line.startswith("FINISHED"):
            finished = True
        elif line.startswith("STOPPED"):
            stopped = True
    run.stdout.close()
    run.wait()
    if stopped:
        raise Problem("stopped", "")
    if not finished:
        text = "\n".join(log)
        if re.search("could not find or open device|LIBUSB_ERROR", text):
            raise Problem("connect", text)
        raise Problem("read", text)
    return unread, total


class Problem(Exception):
    def __init__(self, kind, log):
        super().__init__(kind)
        self.kind, self.log = kind, log[-3000:]


class Check:
    def __init__(self):
        self.lock = threading.Lock()
        self.new()

    def new(self):
        entropy, index, self.words = seeds.make_words(WORDLIST)
        self.patterns = seeds.patterns(entropy, index, self.words)
        # Another seed, never shown: finding it would mean the search is wrong.
        self.decoy = seeds.patterns(*seeds.make_words(WORDLIST))
        self.digits = "".join(f"{i:04d}" for i in index)
        self.busy, self.done, self.started, self.results, self.folder = None, 0, 0, {}, None

    def qr(self):
        code = qrcodegen.QrCode.encode_segments(
            [qrcodegen.QrSegment.make_numeric(self.digits)], qrcodegen.QrCode.Ecc.LOW, boostecl=False)
        size = code.get_size()
        path = "".join(f"M{x + 4} {y + 4}h1v1h-1z" for y in range(size) for x in range(size)
                       if code.get_module(x, y))
        return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {size + 8} {size + 8}" '
                f'shape-rendering="crispEdges"><path fill="#fff" d="M0 0h{size + 8}v{size + 8}H0z"/>'
                f'<path d="{path}"/></svg>')

    def look(self, step):
        with self.lock:
            if self.busy or (step == "after" and not self.results.get("before", {}).get("count")):
                return
            self.busy, self.done, self.started = step, 0, time.monotonic()
            self.results.pop(step, None)
            if step == "before":
                self.results.pop("after", None)
        threading.Thread(target=self._look, args=(step,), daemon=True).start()

    def stop(self):
        folder = self.folder
        if folder:
            try:
                Path(folder, "stop").touch()
            except OSError:
                pass  # it has just finished

    def _look(self, step):
        def progress(part):
            self.done = part

        try:
            with tempfile.TemporaryDirectory(prefix=PREFIX, ignore_cleanup_errors=True) as folder:
                self.folder = folder
                unread, total = read_ram(folder, progress)
                blocks = [(int(f.stem, 16), f.read_bytes()) for f in Path(folder).glob("0x*.bin")]
            missed = {a for a, _ in unread}
            blocks = [b for b in blocks if b[0] not in missed]
            if seeds.search(blocks, self.decoy):
                raise Problem("search", "The decoy seed was found.")
            hits = seeds.search(blocks, self.patterns)
            shown = []
            for name, address, data in hits[:MOST_SHOWN]:
                value, words = seeds.readable(name, data, WORDLIST)
                shown.append({"name": name, "at": f"0x{address:08x}", "value": value, "words": words})
            result = {"count": len(hits), "read": sum(len(d) for _, d in blocks), "total": total,
                      "blank": not any(any(d) for _, d in blocks),
                      "found": shown}
        except Problem as problem:
            result = {"error": problem.kind, "log": problem.log}
        except OSError as problem:
            result = {"error": "read", "log": str(problem)}
        self.folder = None
        self.results[step] = result
        self.busy = None

    def state(self):
        return {"busy": self.busy, "seconds": int(time.monotonic() - self.started), "done": self.done, "results": self.results, "words": self.words}


def serve(check):
    class Page(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def reply(self, body, kind):
            self.send_response(200)
            self.send_header("Content-Type", kind + "; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body.encode())

        def mine(self):
            # Not for other web pages: they can't send this host and header.
            if self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}":
                return True
            self.send_error(403)
            return False

        def do_GET(self):
            if not self.mine():
                return
            if self.path == "/":
                self.reply((HERE / "page.html").read_text(encoding="utf-8"), "text/html")
            elif self.path.startswith("/qr"):
                self.reply(check.qr(), "image/svg+xml")
            elif self.path == "/state":
                self.reply(json.dumps(check.state()), "application/json")
            else:
                self.send_error(404)

        def do_POST(self):
            if not self.mine():
                return
            if self.headers.get("X-Seed-Check") != "1":
                self.send_error(403)
                return
            if self.path in ("/before", "/after"):
                check.look(self.path[1:])
            elif self.path == "/stop":
                check.stop()
            elif self.path == "/new" and not check.busy:
                check.new()
            self.reply(json.dumps(check.state()), "application/json")

    return ThreadingHTTPServer(("127.0.0.1", 0), Page)


def main():
    # Copies of RAM left behind when the window was closed during a check.
    for old in Path(tempfile.gettempdir()).glob(PREFIX + "*"):
        shutil.rmtree(old, ignore_errors=True)
    server = serve(Check())
    url = f"http://127.0.0.1:{server.server_port}/"
    print(f"Seed check page: {url}\nClose this window to quit.", flush=True)
    webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
