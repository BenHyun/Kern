"""A random test seed and the forms in which firmware may keep it in RAM."""
import hashlib
import hmac
import secrets

ORDER = 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141
SLICE = 8  # bytes; long enough that no other data matches by chance


def word_numbers(entropy):
    bits = int.from_bytes(entropy, "big") << 4 | hashlib.sha256(entropy).digest()[0] >> 4
    return [bits >> 11 * i & 2047 for i in range(11, -1, -1)]


def make_words(wordlist):
    """12 words, none next to another in the word list or used twice."""
    while True:
        entropy = secrets.token_bytes(16)
        index = word_numbers(entropy)
        if len(set(index)) == 12 and all(abs(a - b) > 1 for a, b in zip(index, index[1:])):
            return entropy, index, [wordlist[i] for i in index]


def _hmac(key, data):
    digest = hmac.new(key, data, hashlib.sha512).digest()
    return digest[:32], digest[32:]


def private_keys(seed):
    """Master key and the account keys of the usual wallets."""
    master = _hmac(b"Bitcoin seed", seed)
    found = [("master key", *master)]
    for purpose in (44, 49, 84, 86):
        for coin in (0, 1):
            key, chain = master
            for step in (purpose, coin, 0):
                left, chain = _hmac(chain, b"\0" + key + (step | 1 << 31).to_bytes(4, "big"))
                key = ((int.from_bytes(left, "big") + int.from_bytes(key, "big")) % ORDER).to_bytes(32, "big")
            found.append((f"account key m/{purpose}'/{coin}'/0'", key, chain))
    return found


def _forms(data):
    """As is, back to front, and in little-endian words of 4 and 8 bytes."""
    swap = lambda n: b"".join(data[i:i + n][::-1] for i in range(0, len(data), n))
    return {data, data[::-1], swap(4), swap(8)}


def patterns(entropy, index, words):
    """{bytes: what it is}. Any one of them in RAM is part of the seed."""
    found = {}

    def binary(name, data):
        for form in _forms(data):
            for at in range(0, len(form), SLICE):
                found.setdefault(form[at:at + SLICE], name)

    def text(name, data):
        found.setdefault(data, name)

    phrase = " ".join(words)
    seed = hashlib.pbkdf2_hmac("sha512", phrase.encode(), b"mnemonic", 2048)
    binary("entropy", entropy)
    binary("BIP39 seed", seed)
    for name, key, _chain in private_keys(seed):
        binary(name, key)
    for a, b in zip(words, words[1:]):
        # In a phrase, a list with line breaks, or an array of strings.
        for gap in (b" ", b"\n", b"\0"):
            text("words", a.encode() + gap + b.encode())
    digits = "".join(f"{i:04d}" for i in index)
    for at in range(0, 48, 12):
        text("SeedQR digits", digits[at:at + 12].encode())
    for first in (0, 1):  # numbered from 0 or from 1
        for size in (2, 4):
            for order in ("little", "big"):
                for at in range(0, 12, 4):
                    text("word numbers", b"".join((i + first).to_bytes(size, order) for i in index[at:at + 4]))
    return found


def search(blocks, wanted):
    """[(what, address, bytes)] in [(address, bytes)]; blocks that touch are
    joined, and so are finds of one kind that touch or overlap."""
    joined = []
    for address, data in sorted(blocks):
        if joined and joined[-1][0] + len(joined[-1][1]) == address:
            joined[-1][1].extend(data)
        else:
            joined.append((address, bytearray(data)))
    found = []
    for base, data in joined:
        spans = []
        for pattern, name in wanted.items():
            at = data.find(pattern)
            while at >= 0:
                spans.append((name, at, at + len(pattern)))
                at = data.find(pattern, at + 1)
        merged = []
        for name, start, end in sorted(spans):
            if merged and merged[-1][0] == name and start <= merged[-1][2]:
                merged[-1][2] = max(end, merged[-1][2])
            else:
                merged.append([name, start, end])
        found += [(name, base + start, bytes(data[start:end])) for name, start, end in merged]
    return sorted(found, key=lambda f: f[1])


def readable(name, data, wordlist):
    """(the value as text, the words it stands for or "")."""
    if name == "words":
        return " ".join(data.decode().replace("\0", " ").split()), ""
    if name == "SeedQR digits":
        groups = [data[i:i + 4].decode() for i in range(0, len(data), 4)]
        return " ".join(groups), " ".join(wordlist[int(g)] for g in groups)
    value = data.hex(" ", 4)
    if name == "entropy" and len(data) == 16:
        return value, " ".join(wordlist[i] for i in word_numbers(data))
    return value, ""
