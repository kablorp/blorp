"""signatures.py FOLDER -- makes the signatures, right and wrong, that the certificates suite
checks, and has openssl judge each. It writes p256.txt, p384.txt and rsa.txt in FOLDER. A new
run makes new RSA keys, and so a new rsa.txt.

A line is: answer, SubjectPublicKeyInfo, algorithm, message, signature, note. The algorithm is
an AlgorithmIdentifier, or tls and a scheme's number. A field of = is the line before's."""
import pathlib, random, sys

from making import ALGORITHMS, HASHES, P256, P384, RsaKey, bits, digest, integer, openssl, sequence, tlv, work

folder = pathlib.Path(sys.argv[1])
random.seed(7)
MESSAGE = b"abc"
# Where Blorp is the stricter: the Baseline Requirements allow none of these (7.1.2.7, 6.1.5).
STRICTER = {"a compressed point", "a hybrid point", "right, 1024 bits", "right, 8200 bits"}
# Every scheme of TLS that a signature here might pass for, and one that is none.
SCHEMES = (0x0203, 0x0401, 0x0403, 0x0501, 0x0503, 0x0601, 0x0603, 0x0804, 0x0805, 0x0806, 0x0807, 0x0809, 0)


class Cases:
    def __init__(self):
        self.lines, self.last = [], ()

    def add(self, note, algorithm, key, signature, message=MESSAGE):
        """One signature, judged by openssl. Returns the answer that is expected of Blorp."""
        kind, name = algorithm
        paths = [work / part for part in ("key", "message", "signature")]
        for path, data in zip(paths, (key, message, signature)):
            path.write_bytes(data)
        padding = ["-sigopt", "rsa_padding_mode:pss", "-sigopt", "rsa_pss_saltlen:digest"] if kind == "pss" else []
        judged = openssl("dgst", f"-{name}", "-verify", paths[0], "-keyform", "DER", "-signature", paths[2], *padding,
            paths[1], check=False).returncode == 0
        if note in STRICTER:
            assert judged, note
            judged = False
        self.write(judged, note, ALGORITHMS[algorithm].hex(), key, message, signature)
        return judged

    def write(self, accepted, note, algorithm, key, message, signature):
        fields = (key.hex(), algorithm, message.hex() or "-", signature.hex() or "-")
        shown = ["=" if field == before else field for field, before in zip(fields, self.last or [None] * 4)]
        self.last = fields
        self.lines.append(" ".join(["accepted" if accepted else "refused", *shown, note.replace(" ", "_")]))

    def in_handshake(self, note, number, key, signature):
        """A right signature under every scheme, where `number` alone takes it."""
        for scheme in SCHEMES:
            self.write(scheme == number, f"{note} as {scheme:04x}", f"tls{scheme:04x}", key, MESSAGE, signature)

    def save(self, file):
        (folder / file).write_text("\n".join(self.lines) + "\n")
        print(file, len(self.lines), "cases,", sum(line.startswith("accepted") for line in self.lines), "right")


def pair(r, s):
    return sequence(integer(r), integer(s))


def elliptic(curve, label, scheme, scheme_hash):
    cases, n = Cases(), curve.n

    def add(note, key, signature, name="sha256", message=MESSAGE):
        return cases.add(note, ("ecdsa", name), key, signature, message)

    # Small keys and nonces reach the table's doublings and opposites.
    for secret, nonce in ((1, 1), (1, n - 1), (2, 3), (n - 1, 5), ((n + 1) // 2, 2)):
        key = curve.key(curve.times(secret, curve.base))
        assert add("right, sha256", key, pair(*curve.sign(secret, "sha256", MESSAGE, nonce)))

    secret, nonce = random.randrange(1, n), random.randrange(1, n)
    x, y = point = curve.times(secret, curve.base)
    key = curve.key(point)
    for name in HASHES:
        assert add(f"right, {name}", key, pair(*curve.sign(secret, name, MESSAGE, nonce)), name)

    r, s = curve.sign(secret, "sha256", MESSAGE, nonce)
    good, numbers = pair(r, s), integer(r) + integer(s)
    assert add("n - s", key, pair(r, n - s))
    assert not add("another message", key, good, message=b"abd")
    assert not add("another hash", key, good, "sha384")
    wrong = {
        "r + 1": pair(r + 1, s),
        "r = 0": pair(0, s),
        "s = 0": pair(r, 0),
        "both 0": pair(0, 0),
        "r = n": pair(n, s),
        "s = n": pair(r, n),
        "r + n": pair(r + n, s),
        "s + n": pair(r, s + n),
        "-r": pair(-r, s),
        "r - n": pair(r - n, s),
        "empty": b"",
        "a byte after": good + b"\0",
        "a byte inside": sequence(numbers, b"\0"),
        "a third number": sequence(numbers, integer(1)),
        "a zero before r": sequence(tlv(2, b"\0" + integer(r)[2:]), integer(s)),
        "a needless length byte": b"\x30\x81" + good[1:],
        "an indefinite length": b"\x30\x80" + numbers + b"\0\0",
        "a set": tlv(0x31, numbers),
        "cut": good[:-1],
        "raw numbers": curve.written(r) + curve.written(s),
    }
    for note, signature in wrong.items():
        assert not add(note, key, signature), note

    held = lambda data: sequence(curve.algorithm, bits(data))
    wrong = {
        "a point off the curve": curve.key((x, (y + 1) % curve.p)),
        "the other y": curve.key((x, curve.p - y)),
        "a compressed point": held(bytes([2 + y % 2]) + curve.written(x)),
        "a hybrid point": curve.key(point, 6 + y % 2),
        "the point at infinity": held(b"\0"),
        "a short point": held(b"\4" + curve.written(x) + curve.written(y)[:-1]),
        "the point 0, 0": curve.key((0, 0)),
        "no point": held(b""),
    }
    for note, bad in wrong.items():
        assert not add(note, bad, good), note

    # Keys with no known secret, made to fit a signature.
    high = curve.at_or_above_order()
    r, s = high[0] - n, random.randrange(1, n)
    u, v = curve.number("sha256", MESSAGE) * pow(s, -1, n) % n, r * pow(s, -1, n) % n
    fitted = curve.times(pow(v, -1, n), curve.add(high, curve.times(n - u, curve.base)))
    assert add("x above the order", curve.key(fitted), pair(r, s))
    assert not add("a sum at infinity", curve.key(curve.times((n - u) * pow(v, -1, n) % n, curve.base)), pair(r, s))

    signed = pair(*curve.sign(secret, scheme_hash, MESSAGE, 12345))
    cases.in_handshake(f"{label} with {scheme_hash}", scheme, key, signed)
    cases.save(label + ".txt")


def pss_block(key, change=None, mark=1, end=0xBC, above=0, first=0):
    """A signature of MESSAGE whose block is wrong in one way, as a broken signer makes."""
    size_in_bits = key.modulus.bit_length() - 1
    size = (size_in_bits + 7) // 8
    salt = bytes([first]) + bytes(range(1, 32))
    seed = digest("sha256", bytes(8) + digest("sha256", MESSAGE) + salt)
    plain = bytearray(bytes(size - 66) + bytes([mark]) + salt)
    if change is not None:
        plain[change] ^= 1
    mask = b"".join(digest("sha256", seed + count.to_bytes(4, "big")) for count in range(40))
    block = bytearray(a ^ b for a, b in zip(plain, mask))
    block[0] &= 0xFF >> 8 * size - size_in_bits
    number = above << size_in_bits | int.from_bytes(bytes(block) + seed + bytes([end]), "big")
    if number >= key.modulus:
        # With a bit above the block's, only some salts make a number that can be signed.
        return pss_block(key, change, mark, end, above, first + 1)
    return key.raw(number.to_bytes(key.bytes, "big"))


def rsa():
    cases = Cases()
    for size, exponent in ((2048, 3), (4096, 65537), (8192, 65537), (1024, 65537), (8200, 65537)):
        key = RsaKey(size, exponent)
        for kind in ("pkcs1", "pss"):
            right = cases.add(f"right, {size} bits", (kind, "sha256"), key.public, key.sign(MESSAGE, (kind, "sha256")))
            assert right == (2048 <= size <= 8192)

    # In the second, the block is a byte shorter than the key.
    for size in (2048, 2049, 2055):
        key = RsaKey(size)
        for kind in ("pkcs1", "pss"):
            assert cases.add(f"right, {size} bits", (kind, "sha256"), key.public, key.sign(MESSAGE, (kind, "sha256")))
        wrong = {
            "a middle zero changed": {"change": (key.bytes - 66) // 2},
            "the 1 changed": {"mark": 3},
            "the last byte changed": {"end": 0xCC},
            "a bit above the block's": {"above": 1},
        }
        assert cases.add("made by hand", ("pss", "sha256"), key.public, pss_block(key))
        for note, options in wrong.items():
            assert not cases.add(note, ("pss", "sha256"), key.public, pss_block(key, **options)), note

    rsa_2048(cases, RsaKey(2048))
    cases.save("rsa.txt")


def rsa_2048(cases, key):
    size, modulus = key.bytes, key.modulus

    def add(note, kind, signature, name="sha256", message=MESSAGE):
        return cases.add(note, (kind, name), key.public, signature, message)

    rights = {(kind, name): key.sign(MESSAGE, (kind, name)) for kind in ("pkcs1", "pss") for name in HASHES}
    for (kind, name), signature in rights.items():
        assert add(f"right, {name}", kind, signature, name)

    info = bytes.fromhex("3031300d060960864801650304020105000420") + digest("sha256", MESSAGE)
    padded = lambda ending: b"\0\1" + b"\xff" * (size - 3 - len(ending)) + b"\0" + ending
    assert add("made by hand", "pkcs1", key.raw(padded(info)))
    blocks = {
        "no NULL": padded(bytes.fromhex("302f300b0609608648016503040201") + info[-34:]),
        "type 2": b"\0\2" + padded(info)[2:],
        "rubbish after": b"\0\1" + b"\xff" * 8 + b"\0" + info + bytes(size - 11 - len(info)),
        "a byte of filler changed": padded(info)[:5] + b"\xfe" + padded(info)[6:],
        "a filler byte short": b"\0\0\1" + b"\xff" * (size - 4 - len(info)) + b"\0" + info,
        "the digest alone": padded(info[-32:]),
    }
    for note, block in blocks.items():
        assert not add(note, "pkcs1", key.raw(block)), note

    for salt in (0, 31, 33):
        assert not add(f"a salt of {salt}", "pss", key.sign(MESSAGE, ("pss", "sha256"), salt))
    by_sha1 = key.sign(MESSAGE, ("pss", "sha256"), "digest", "-sigopt", "rsa_mgf1_md:sha1")
    assert not add("a mask by SHA-1", "pss", by_sha1)

    for kind, other in (("pkcs1", "pss"), ("pss", "pkcs1")):
        good = rights[kind, "sha256"]
        wrong = {
            "a bit changed": good[:100] + bytes([good[100] ^ 4]) + good[101:],
            "a zero before": b"\0" + good,
            "a byte short": good[:-1],
            "the other padding": rights[other, "sha256"],
            "empty": b"",
            "the number 0": bytes(size),
            "the number 1": (1).to_bytes(size, "big"),
            "the number n - 1": (modulus - 1).to_bytes(size, "big"),
            "the number n": modulus.to_bytes(size, "big"),
        }
        for note, signature in wrong.items():
            assert not add(note, kind, signature), note
        assert not add("another message", kind, good, message=b"abd")
        assert not add("another hash", kind, good, "sha384")

    for number, name in ((0x0804, "sha256"), (0x0805, "sha384"), (0x0806, "sha512")):
        cases.in_handshake(f"PSS with {name}", number, key.public, rights["pss", name])
    # RFC 8446, section 4.2.3: PKCS #1 is for certificates alone.
    cases.in_handshake("PKCS1 with sha256", None, key.public, rights["pkcs1", "sha256"])


elliptic(P256, "p256", 0x0403, "sha256")
elliptic(P384, "p384", 0x0503, "sha384")
rsa()
