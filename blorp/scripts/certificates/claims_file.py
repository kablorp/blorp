"""claims_file.py -- what servers may claim, the file of them that the certificates suite reads,
and what openssl and Go answer to each.

A line of the file either names some bytes or is a claim:

    let NAME BASE EDIT,...
    claim ANSWER HOST SECONDS ROOTS CHAIN PROOF NOTE

The bytes are those of BASE, an earlier name, after some edits. An edit is where it starts in
BASE, how many bytes it takes away, and what it puts there, as hex or hex*count. ROOTS and
CHAIN are names with commas between, or text:NAME for roots that are a whole file. PROOF is a
scheme, what was signed, and the signature, or - for a claim that leaves the handshake out. A
name of - is no bytes at all."""
import concurrent.futures, difflib, ipaddress, pathlib, subprocess, typing

from making import openssl, pem, work

# Two changes with fewer bytes than this between them are written as one.
LEAST_GAP = 6
# The longest bytes whose changes are worth looking for one by one.
MOST_COMPARED = 4000


class Claim(typing.NamedTuple):
    note: str
    answer: str
    chain: list
    host: str
    seconds: int
    # DER certificates, or the text of a whole file.
    roots: tuple | bytes
    # A scheme's number, what was signed and the signature.
    proof: tuple | None

    def bundle(self):
        return self.roots if isinstance(self.roots, bytes) else "".join(map(pem, self.roots)).encode()


def written(data):
    """As hex, or as hex*count for one byte many times."""
    if len(data) > 64 and len(set(data)) == 1:
        return f"{data[:1].hex()}*{len(data)}"
    return data.hex()


def edits(base, data):
    """The edits that make `data` of `base`."""
    least = min(len(base), len(data))
    start = next((at for at in range(least) if base[at] != data[at]), least)
    end = next((at for at in range(least - start) if base[-1 - at] != data[-1 - at]), least - start)
    old, new = base[start:len(base) - end], data[start:len(data) - end]
    if max(len(old), len(new)) > MOST_COMPARED:
        return split_runs(start, len(old), new)

    made = []
    for kind, a, b, c, d in difflib.SequenceMatcher(None, old, new, autojunk=False).get_opcodes():
        if kind == "equal" and b - a >= LEAST_GAP:
            made.append(None)
        elif made and made[-1]:
            first, _, third, _ = made[-1]
            made[-1] = (first, b, third, d)
        else:
            made.append((a, b, c, d))
    return ",".join(f"{start + a}:{b - a}:{written(new[c:d])}" for a, b, c, d in filter(None, made))


def split_runs(start, removed, new):
    """One large edit, with its longest run of one byte apart from the rest."""
    best, at = (0, 0), 0
    while at < len(new):
        stop = at
        while stop < len(new) and new[stop] == new[at]:
            stop += 1
        best, at = max(best, (stop - at, at)), stop
    length, at = best
    pieces = (new[:at], new[at:at + length], new[at + length:])
    return ",".join(f"{start + (removed if place else 0)}:{0 if place else removed}:{written(piece)}"
        for place, piece in enumerate(pieces))


class ClaimsFile:
    def __init__(self):
        self.names, self.lines, self.claims = {b"": "-"}, [], []

    def name(self, data):
        """The name of these bytes, which are written the first time."""
        if data not in self.names:
            known = list(self.names)
            bases = dict.fromkeys(known[:6] + known[-4:])
            change, base = min(((edits(base, data), base) for base in bases), key=lambda pair: len(pair[0]))
            made = f"b{len(self.names)}"
            self.lines.append(f"let {made} {self.names[base]} {change}")
            self.names[data] = made
        return self.names[data]

    def add(self, claim):
        self.claims.append(claim)
        if isinstance(claim.roots, bytes):
            roots = "text:" + self.name(claim.roots)
        else:
            roots = ",".join(map(self.name, claim.roots)) or "-"
        chain = ",".join(map(self.name, claim.chain))
        proof = "-"
        if claim.proof:
            scheme, signed, signature = claim.proof
            proof = f"{scheme}:{self.name(signed)}:{self.name(signature)}"
        note = claim.note.replace(" ", "_")
        self.lines.append(f"claim {claim.answer} {claim.host} {claim.seconds} {roots} {chain} {proof} {note}")

    def save(self, path):
        path.write_text("\n".join(self.lines) + "\n")
        accepted = sum(claim.answer == "accepted" for claim in self.claims)
        print(f"{path.name}: {len(self.claims)} claims, {accepted} of them right, {path.stat().st_size} bytes")


# The other judges. Neither is told of a handshake.

def go_answers(claims):
    """Whether Go accepts each. verify.go reads a bundle's path, a host, a time and a chain."""
    lines, bundles = [], {}
    for claim in claims:
        bundle = claim.bundle()
        if bundle not in bundles:
            bundles[bundle] = work / f"{len(bundles)}.pem"
            bundles[bundle].write_bytes(bundle)
        chain = ",".join(der.hex() or "-" for der in claim.chain)
        lines.append(f"{bundles[bundle]} {claim.host} {claim.seconds} {chain}\n")
    program = pathlib.Path(__file__).parent / "verify.go"
    said = subprocess.run(["go", "run", program], input="".join(lines).encode(), capture_output=True, check=True)
    answers = [line == "accepted" for line in said.stdout.decode().splitlines()]
    assert len(answers) == len(claims)
    return answers


def is_address(host):
    try:
        ipaddress.ip_address(host)
        return True
    except ValueError:
        return False


def openssl_answers(claims):
    def ask(numbered):
        number, claim = numbered
        folder = work / f"claim{number}"
        folder.mkdir()
        (folder / "roots").write_bytes(claim.bundle())
        (folder / "server").write_text(pem(claim.chain[0]))
        (folder / "others").write_text("".join(map(pem, claim.chain[1:])))
        others = ["-untrusted", folder / "others"] if len(claim.chain) > 1 else []
        host = ["-verify_ip", claim.host] if is_address(claim.host) else ["-verify_hostname", claim.host.rstrip(".")]
        return openssl("verify", "-no-CApath", "-no-CAstore", "-CAfile", folder / "roots", *others, "-auth_level", 2,
            "-attime", claim.seconds, "-partial_chain", "-purpose", "sslserver", "-trusted_first", *host,
            folder / "server", check=False).returncode == 0

    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        return list(pool.map(ask, enumerate(claims)))
