"""making.py -- DER, keys, signatures and certificates for the scripts beside it, made by hand
so that any part of one can be wrong. The keys guard nothing: a key signs every certificate with
one nonce, which gives it away."""
import base64, datetime, hashlib, math, pathlib, re, subprocess, tempfile

HASHES = ("sha256", "sha384", "sha512")
work = pathlib.Path(tempfile.mkdtemp())


def openssl(*arguments, check=True):
    return subprocess.run(["openssl", *map(str, arguments)], capture_output=True, check=check)


def digest(name, data):
    return hashlib.new(name, data).digest()


# DER

def tlv(tag, *parts):
    body = b"".join(parts)
    size = len(body)
    if size < 128:
        return bytes([tag, size]) + body
    digits = size.to_bytes((size.bit_length() + 7) // 8, "big")
    return bytes([tag, 128 | len(digits)]) + digits + body


def sequence(*parts):
    return tlv(0x30, *parts)


def integer(value):
    if value < 0:
        return tlv(2, value.to_bytes((value.bit_length() + 8) // 8, "big", signed=True))
    return tlv(2, value.to_bytes(value.bit_length() // 8 + 1, "big"))


def bits(data, unused=0):
    return tlv(3, bytes([unused]), data)


def identifier(dotted):
    first, second, *rest = map(int, dotted.split("."))
    made = b""
    for number in (first * 40 + second, *rest):
        digits = [number & 127]
        while number := number >> 7:
            digits.insert(0, 128 | number & 127)
        made += bytes(digits)
    return tlv(6, made)


NULL = b"\5\0"
TRUE = b"\1\1\xff"
FALSE = b"\1\1\0"


# What a signature is called: how it was padded or made, and its hash.

def ecdsa(number):
    return sequence(identifier(f"1.2.840.10045.4.3.{number}"))


def pkcs1(number):
    return sequence(identifier(f"1.2.840.113549.1.1.{number}"), NULL)


def pss(number, salt):
    name = sequence(identifier(f"2.16.840.1.101.3.4.2.{number}"), NULL)
    mask = sequence(identifier("1.2.840.113549.1.1.8"), name)
    options = sequence(tlv(0xA0, name), tlv(0xA1, mask), tlv(0xA2, integer(salt)))
    return sequence(identifier("1.2.840.113549.1.1.10"), options)


ALGORITHMS = {
    ("ecdsa", "sha1"): sequence(identifier("1.2.840.10045.4.1")),
    ("ecdsa", "sha256"): ecdsa(2), ("ecdsa", "sha384"): ecdsa(3), ("ecdsa", "sha512"): ecdsa(4),
    ("pkcs1", "sha1"): pkcs1(5),
    ("pkcs1", "sha256"): pkcs1(11), ("pkcs1", "sha384"): pkcs1(12), ("pkcs1", "sha512"): pkcs1(13),
    ("pss", "sha256"): pss(1, 32), ("pss", "sha384"): pss(2, 48), ("pss", "sha512"): pss(3, 64),
}


# Keys

class Curve:
    def __init__(self, bytes_, openssl_name, dotted):
        self.bytes, self.algorithm = bytes_, sequence(identifier("1.2.840.10045.2.1"), identifier(dotted))
        text = openssl("ecparam", "-name", openssl_name, "-param_enc", "explicit", "-conv_form", "uncompressed",
            "-text", "-noout").stdout.decode()

        def value(label):
            found = re.search(label + r"[^:]*:((?:\s+[0-9a-f:]+\n)+)", text, re.I).group(1)
            return int(re.sub(r"[^0-9a-f]", "", found, flags=re.I), 16)

        self.p, self.b, self.n = value("Prime"), value("B"), value("Order")
        both = value("Generator") & (1 << 16 * bytes_) - 1
        self.base = (both >> 8 * bytes_, both & (1 << 8 * bytes_) - 1)

    def add(self, left, right):
        if left is None or right is None:
            return left or right
        if left[0] == right[0]:
            if (left[1] + right[1]) % self.p == 0:
                return None
            slope = (3 * left[0] ** 2 - 3) * pow(2 * left[1], -1, self.p)
        else:
            slope = (right[1] - left[1]) * pow(right[0] - left[0], -1, self.p)
        x = (slope * slope - left[0] - right[0]) % self.p
        return x, (slope * (left[0] - x) - left[1]) % self.p

    def times(self, count, point):
        total = None
        while count:
            if count & 1:
                total = self.add(total, point)
            point, count = self.add(point, point), count >> 1
        return total

    def number(self, name, message):
        made = digest(name, message)
        return int.from_bytes(made, "big") >> max(0, 8 * len(made) - self.n.bit_length())

    def sign(self, secret, name, message, nonce):
        r = self.times(nonce, self.base)[0] % self.n
        return r, pow(nonce, -1, self.n) * (self.number(name, message) + r * secret) % self.n

    def written(self, value):
        return value.to_bytes(self.bytes, "big")

    def key(self, point, first=4):
        return sequence(self.algorithm, bits(bytes([first]) + self.written(point[0]) + self.written(point[1])))

    def at_or_above_order(self):
        """A point whose x is at least the order, so that r is x less the order."""
        x = self.n + 1
        while True:
            square = (x ** 3 - 3 * x + self.b) % self.p
            y = pow(square, (self.p + 1) // 4, self.p)
            if y * y % self.p == square:
                return x, y
            x += 1


P256 = Curve(32, "prime256v1", "1.2.840.10045.3.1.7")
P384 = Curve(48, "secp384r1", "1.3.132.0.34")
P521 = Curve(66, "secp521r1", "1.3.132.0.35")


class EcKey:
    NONCE = 987654321

    def __init__(self, curve, secret):
        self.curve, self.secret = curve, secret
        self.point = curve.times(secret, curve.base)
        self.public = curve.key(self.point)
        self.usual = ("ecdsa", "sha384" if curve is P384 else "sha256")
        self.r = curve.times(self.NONCE, curve.base)[0] % curve.n
        self.over_nonce = pow(self.NONCE, -1, curve.n)

    def sign(self, message, algorithm):
        s = self.over_nonce * (self.curve.number(algorithm[1], message) + self.r * self.secret) % self.curve.n
        return sequence(integer(self.r), integer(s))


class RsaKey:
    usual = ("pkcs1", "sha256")

    def __init__(self, size, exponent=65537):
        self.path = work / f"rsa{size}_{exponent}.pem"
        if size % 2:
            self.make_odd(size, exponent)
        else:
            openssl("genpkey", "-algorithm", "RSA", "-pkeyopt", f"rsa_keygen_bits:{size}",
                "-pkeyopt", f"rsa_keygen_pubexp:{exponent}", "-out", self.path)
        self.public = openssl("pkey", "-in", self.path, "-pubout", "-outform", "DER").stdout
        text = openssl("rsa", "-in", self.path, "-noout", "-text").stdout.decode()

        def value(label):
            found = re.search(label + r":((?:\s+[0-9a-f:]+\n)+)", text).group(1)
            return int(re.sub(r"[^0-9a-f]", "", found), 16)

        self.modulus, self.secret = value("modulus"), value("privateExponent")
        assert self.modulus.bit_length() == size
        self.bytes = (size + 7) // 8

    def make_odd(self, size, exponent):
        """genpkey makes a key a bit shorter than an odd size that it is asked for."""
        p = q = 0
        while (p * q).bit_length() != size or math.gcd(exponent, (p - 1) * (q - 1)) != 1:
            p, q = (int(openssl("prime", "-generate", "-bits", half).stdout) for half in (size // 2 + 1, size // 2))
        secret = pow(exponent, -1, (p - 1) * (q - 1))
        numbers = (0, p * q, exponent, secret, p, q, secret % (p - 1), secret % (q - 1), pow(q, -1, p))
        (work / "odd.der").write_bytes(sequence(*map(integer, numbers)))
        openssl("pkey", "-inform", "DER", "-in", work / "odd.der", "-out", self.path)

    def sign(self, message, algorithm, salt="digest", *more):
        (work / "message").write_bytes(message)
        kind, name = algorithm
        padding = ["-sigopt", "rsa_padding_mode:pss", "-sigopt", f"rsa_pss_saltlen:{salt}", *more] if kind == "pss" else []
        return openssl("dgst", f"-{name}", "-sign", self.path, *padding, work / "message").stdout

    def raw(self, block):
        return pow(int.from_bytes(block, "big"), self.secret, self.modulus).to_bytes(self.bytes, "big")


def rsa_public(modulus, exponent):
    return sequence(sequence(identifier("1.2.840.113549.1.1.1"), NULL), bits(sequence(integer(modulus), integer(exponent))))


# Certificates

def name(common=None, organization=None):
    """A directory name with these parts, its organization first."""
    parts = [("2.5.4.10", organization), ("2.5.4.3", common)]
    return sequence(*(part(dotted, 0x0C, text.encode()) for dotted, text in parts if text is not None))


def part(dotted, tag, text):
    return tlv(0x31, sequence(identifier(dotted), tlv(tag, text)))


def moment(when):
    """A date from seconds since 1970, as section 4.1.2.5 of RFC 5280 writes it, or as given."""
    if isinstance(when, bytes):
        return when
    at = datetime.datetime.fromtimestamp(when, datetime.timezone.utc)
    if at.year < 2050:
        return tlv(0x17, at.strftime("%y%m%d%H%M%SZ").encode())
    return tlv(0x18, at.strftime("%Y%m%d%H%M%SZ").encode())


def extension(dotted, value, critical=False):
    return sequence(identifier(dotted), TRUE if critical else b"", tlv(4, value))


def authority(limit=None, critical=True):
    return extension("2.5.29.19", sequence(TRUE, b"" if limit is None else integer(limit)), critical)


USES = ("digitalSignature", "nonRepudiation", "keyEncipherment", "dataEncipherment", "keyAgreement", "keyCertSign",
    "cRLSign")


def usage(*names):
    value = sum(0x80 >> USES.index(use) for use in names)
    return raw_usage(bits(bytes([value]), (value & -value).bit_length() - 1) if value else bits(b""))


def raw_usage(value):
    return extension("2.5.29.15", value, True)


SERVER, CLIENT, ANY = "1.3.6.1.5.5.7.3.1", "1.3.6.1.5.5.7.3.2", "2.5.29.37.0"


def purposes(*dotted):
    return extension("2.5.29.37", sequence(*map(identifier, dotted)))


def dns(text):
    return tlv(0x82, text if isinstance(text, bytes) else text.encode())


def address(data):
    return tlv(0x87, data)


def mail(text):
    return tlv(0x81, text.encode())


def directory(named):
    return tlv(0xA4, named)


def general(names):
    return [dns(one) if isinstance(one, str) else one for one in names]


def for_names(*names, critical=False):
    return extension("2.5.29.17", sequence(*general(names)), critical)


def within(permitted=(), excluded=()):
    """Name constraints, on DNS names where a base is text."""
    lists = [tlv(tag, *map(sequence, general(bases))) for tag, bases in ((0xA0, permitted), (0xA1, excluded)) if bases]
    return extension("2.5.29.30", sequence(*lists), True)


def certificate(subject, key, issuer, signer, start, end, extensions, algorithm=None, version=2, serial=0x1234567,
    outer=None, mend=lambda signed: signed, ids=b"", signature=None, public=None, unused=0):
    """One signed by `signer`. `extensions` are a list, their DER or None; `mend` changes what is signed."""
    algorithm = algorithm or signer.usual
    fields = [tlv(0xA0, integer(version)) if version else b"", integer(serial), ALGORITHMS[algorithm], issuer,
        sequence(moment(start), moment(end)), subject, public or key.public, ids]
    if extensions is not None:
        fields.append(tlv(0xA3, extensions if isinstance(extensions, bytes) else sequence(*extensions)))
    signed = mend(sequence(*fields))
    return sequence(signed, outer or ALGORITHMS[algorithm], bits(signature or signer.sign(signed, algorithm), unused))


def pem(der):
    text = base64.b64encode(der).decode()
    lines = [text[at:at + 64] for at in range(0, len(text), 64)]
    return "\n".join(["-----BEGIN CERTIFICATE-----", *lines, "-----END CERTIFICATE-----", ""])
