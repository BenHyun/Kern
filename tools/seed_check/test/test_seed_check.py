"""python3 -m unittest discover -s tools/seed_check/test   (needs qrcodegen;
the tests of the whole path also openocd-esp32, named in OPENOCD)"""
import hashlib
import json
import os
import sys
import tempfile
import time
import unittest
import urllib.error
import urllib.request
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import seed_check  # noqa: E402
import seeds  # noqa: E402

RAM = [(0x4FF00000, 0x80000), (0x30100000, 0x2000), (0x50108000, 0x8000),
       (0x48000000, 0x200000), (0x48400000, 0x100000)]
CHUNK = 0x40000


class Seeds(unittest.TestCase):
    def test_known_vector(self):
        # BIP32 test vector 1 and BIP84's own example.
        seed = hashlib.pbkdf2_hmac("sha512", ("abandon " * 11 + "about").encode(), b"mnemonic", 2048)
        keys = {name: key.hex() for name, key, _ in seeds.private_keys(seed)}
        # BIP84: account 0 xpriv zprvAdG4iTXWBoARxkkzNpNh8r6Qag3irQB8PzEMkAFeTRXxHpbF9z4QgEvBRmfvqWvGp42t42nvgGpNgYSJA9iefm1yYNZKEm7z6qUWCroSQnE
        self.assertEqual(keys["account key m/84'/0'/0'"],
                         "e14f274d16ca0d91031b98b162618061d03930fa381af6d4caf44b01819ab6d4")
        master = seeds._hmac(b"Bitcoin seed", bytes.fromhex("000102030405060708090a0b0c0d0e0f"))[0]
        self.assertEqual(master.hex(), "e8f32e723decf4051aefac8e2c93c9c5b214313817cdb01a1494b917c8436b35")

    def test_finds_every_form_and_nothing_else(self):
        entropy, index, words = seeds.make_words(seed_check.WORDLIST)
        wanted = seeds.patterns(entropy, index, words)
        noise = os.urandom(1 << 20)
        listed = "\n".join(seed_check.WORDLIST).encode() + "\0".join(seed_check.WORDLIST).encode()
        self.assertEqual(seeds.search([(0, noise), (1 << 21, listed)], wanted), [])
        for form in (entropy, entropy[::-1], entropy[8:], " ".join(words).encode(), f"{words[4]}\n{words[5]}".encode(),
                     b"".join(i.to_bytes(2, "little") for i in index[4:8]),
                     b"".join((i + 1).to_bytes(4, "little") for i in index)):
            self.assertTrue(seeds.search([(0, noise[:999] + form + noise)], wanted), form)

    def test_values_can_be_read(self):
        entropy, index, words = seeds.make_words(seed_check.WORDLIST)
        digits = "".join(f"{i:04d}" for i in index).encode()
        hits = seeds.search([(0, b"--" + digits + b"--" + entropy + b"--")], seeds.patterns(entropy, index, words))
        shown = [seeds.readable(name, data, seed_check.WORDLIST) for name, _, data in hits]
        phrase = " ".join(words)
        self.assertEqual(shown, [(" ".join(f"{i:04d}" for i in index), phrase), (entropy.hex(" ", 4), phrase)])

    def test_across_blocks(self):
        entropy, index, words = seeds.make_words(seed_check.WORDLIST)
        data = bytes(60) + entropy + bytes(60)
        hits = seeds.search([(1064, data[64:]), (1000, data[:64])], seeds.patterns(entropy, index, words))
        self.assertEqual(hits, [("entropy", 1060, entropy)])


@unittest.skipUnless(os.environ.get("OPENOCD"), "OPENOCD is not set")
class WholePath(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.check = seed_check.Check()
        self.server = seed_check.serve(self.check)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.board("none")

    def board(self, fail):
        fake = Path(self.folder.name).as_posix()
        os.environ["SEED_CHECK_OPENOCD"] = json.dumps(
            [os.environ["OPENOCD"], "-c", "set FAKE {%s}; set FAIL %s" % (fake, fail),
             "-f", (HERE / "fake_board.tcl").as_posix()])

    def ram(self, secret, at=0x48123456):
        for base, size in RAM:
            for start in range(base, base + size, CHUNK):
                data = bytearray(os.urandom(min(CHUNK, base + size - start)))
                if start <= at < start + len(data):
                    data[at - start:at - start + len(secret)] = secret
                (Path(self.folder.name) / f"0x{start:08x}.bin").write_bytes(data)

    def ask(self, path, post=False, headers=None):
        url = f"http://127.0.0.1:{self.server.server_port}{path}"
        request = urllib.request.Request(url, method="POST" if post else "GET",
                                         headers=headers or ({"X-Seed-Check": "1"} if post else {}))
        with urllib.request.urlopen(request) as answer:
            return answer.read().decode()

    def look(self, step):
        self.ask("/" + step, post=True)
        for _ in range(600):
            state = json.loads(self.ask("/state"))
            if not state["busy"]:
                return state["results"].get(step)
            time.sleep(.05)
        self.fail("took too long")

    def test_before_and_after(self):
        self.assertIsNone(self.look("after"))  # not without having found it
        self.ram(" ".join(self.check.words).encode())
        before = self.look("before")
        self.assertEqual(before["count"], 1, before)
        self.assertEqual(before["read"], sum(s for _, s in RAM))
        self.assertEqual(before["found"], [{"name": "words", "at": "0x48123456", "words": "",
                                            "value": " ".join(self.check.words)}])
        self.assertEqual(self.look("after")["count"], 1)
        self.ram(b"")
        self.assertEqual(self.look("after")["count"], 0)

    def test_failures_are_told(self):
        self.board("0x48040000")
        self.ram(b"")
        result = self.look("before")
        self.assertEqual(result["total"] - result["read"], CHUNK)
        os.environ["SEED_CHECK_OPENOCD"] = json.dumps(
            [os.environ["OPENOCD"], "-c", "error {esp_usb_jtag: could not find or open device!}"])
        self.assertEqual(self.look("before")["error"], "connect")

    def test_stop(self):
        self.ram(b"")
        self.ask("/before", post=True)
        while not self.check.folder:
            time.sleep(.01)
        self.ask("/stop", post=True)
        for _ in range(100):
            state = json.loads(self.ask("/state"))
            if not state["busy"]:
                break
            time.sleep(.05)
        self.assertEqual(state["results"]["before"]["error"], "stopped")

    def test_page_is_only_for_itself(self):
        self.assertIn("<svg", self.ask("/qr"))
        self.assertIn("SeedQR", self.ask("/"))
        for headers in ({"Host": "example.com"}, {"X-Other": "1"}):
            with self.assertRaises(urllib.error.HTTPError):
                self.ask("/new", post=True, headers=headers)


if __name__ == "__main__":
    unittest.main()
