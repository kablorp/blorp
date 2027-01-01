"""changes.py FILE -- changes each field of a server's certificate, and of the authority's above
it, in each of a few ways, and signs each again, so that only the reader and the path check can
refuse it. The answers are Go's but for those named here. It needs openssl and Go."""
import copy, pathlib, random, sys

from claims_file import Claim, ClaimsFile, go_answers
from making import (ALGORITHMS, P256, SERVER, EcKey, address, authority, bits, certificate, for_names, mail, name, purposes,
    sequence, tlv, usage, within)

random.seed(21)
DAY = 86400
NOW = 1797000000
START, END, LATER = NOW - 30 * DAY, NOW + 60 * DAY, NOW + 3650 * DAY
root_key, middle_key, server_key = (EcKey(P256, random.randrange(1, P256.n)) for _ in range(3))
ROOT, MIDDLE = name("R Root"), name("R Middle", "Good")


def server(*names):
    held = [usage("digitalSignature"), purposes(SERVER), for_names(*names)]
    return certificate(name("good.test", "Good"), server_key, MIDDLE, middle_key, START, END, held)


def host_range(last, mask):
    return address(bytes([192, 0, 2, last, 255, 255, 255, mask]))


root = certificate(ROOT, root_key, ROOT, root_key, START, LATER, [authority(), usage("keyCertSign")])
middle = certificate(MIDDLE, middle_key, ROOT, root_key, START, LATER, [authority(0),
    usage("keyCertSign", "cRLSign"), purposes(SERVER),
    within(permitted=["good.test", host_range(0, 0)], excluded=["evil.b.good.test", host_range(9, 255)])])
good = server("good.test", address(bytes([192, 0, 2, 7])), mail("a@b.test"), "*.good.test")
# The authority's constraints shut each of these out, and must after no change to them.
shut_out = {
    "name": server("good.test", "a.evil.b.good.test"),
    "address": server("good.test", address(bytes([192, 0, 2, 9]))),
}
CONSTRAINTS = (7, 0, 3)

# The ways to change an element, each with the letter that stands for it below.
WAYS = {"d": "left out", "t": "twice", "e": "emptied", "n": "a NULL after", "s": "swapped with the next",
    "4": "with the tag 04", "b": "its first byte changed"}

# Where the answer is not Go's, by the place of the element in what is signed. Go passes over what
# follows the last field that it reads, and over an empty list where DER has none, and Blorp
# refuses them.
STRICTER = {
    "server": """4:n 4.1:t 5.0:e 5.0.0:n 5.0.0.0:t 5.0.0.1:t 5.1:e 5.1.0:n 5.1.0.0:t 5.1.0.1:t 6:n 6.0:n
        6.0.0:dnsb 6.0.1:t 6.1:t 7:tn 7.0:t 7.0.0:n 7.0.0.1:s 7.0.0.2:tn 7.0.0.2.0:tn 7.0.1:n 7.0.1.1:tn
        7.0.1.1.0:te 7.0.2:n 7.0.2.1:tn 7.0.2.1.0:tn 7.0.2.1.0.1:4 7.0.2.1.0.2:4 7.0.2.1.0.3:4""",
    "authority": """4:n 4.1:t 6:n 6.0:n 6.0.1:t 6.1:t 7:tn 7.0:t 7.0.0:n 7.0.0.1:s 7.0.0.2:tn 7.0.0.2.0:tn
        7.0.0.2.0.0:t 7.0.0.2.0.1:t4 7.0.1:n 7.0.1.1:s 7.0.1.2:tn 7.0.1.2.0:tn 7.0.2:n 7.0.2.1:tn 7.0.2.1.0:te
        7.0.3:n 7.0.3.1:s 7.0.3.2:t 7.0.3.2.0.0:e 7.0.3.2.0.0.0:n 7.0.3.2.0.0.0.0:t 7.0.3.2.0.0.1:n
        7.0.3.2.0.0.1.0:t 7.0.3.2.0.1:e 7.0.3.2.0.1.0:n 7.0.3.2.0.1.0.0:t 7.0.3.2.0.1.1:n 7.0.3.2.0.1.1.0:t""",
    "name shut out": "7.0.3.2.0.1:e",
    "address shut out": "7.0.3.2.0.1:e",
}
# A mail address or a wildcard that cannot be one, beside the right name. No host matches it.
LAXER = {"server": "7.0.2.1.0.2:enb 7.0.2.1.0.3:b"}


def exceptions(table):
    return {(side, place, WAYS[way]) for side, listed in table.items() for entry in listed.split()
        for place, _, ways in [entry.partition(":")] for way in ways}


def parsed(data):
    """The elements in `data` as [tag, elements or None, content], or None if it holds none."""
    elements, at = [], 0
    while at < len(data):
        if at + 2 > len(data):
            return None
        tag, size, start = data[at], data[at + 1], at + 2
        if size >= 128:
            count = size & 127
            if not 1 <= count <= 3 or start + count > len(data):
                return None
            size, start = int.from_bytes(data[start:start + count], "big"), start + count
        if start + size > len(data) or tag & 31 == 31:
            return None
        content = data[start:start + size]
        # An extension's value is an OCTET STRING that holds DER.
        holds = parsed(content) if tag & 0x20 or (tag == 4 and size > 1) else None
        elements.append([tag, holds or None, content])
        at = start + size
    return elements


def encoded(element):
    tag, elements, content = element
    return tlv(tag, content if elements is None else b"".join(map(encoded, elements)))


def places(elements, above=()):
    for at, (_, inside, _) in enumerate(elements):
        yield above + (at,)
        yield from places(inside or [], above + (at,))


def changed(siblings, at, way):
    tag, elements, content = siblings[at]
    content = content if elements is None else b"".join(map(encoded, elements))
    made = {
        "left out": [],
        "twice": [siblings[at], siblings[at]],
        "emptied": [[tag, None, b""]],
        "a NULL after": [[tag, None, content + b"\5\0"]],
        "with the tag 04": [[4, elements, content]],
    }
    if way == "swapped with the next":
        siblings[at:at + 2] = reversed(siblings[at:at + 2])
    elif way == "its first byte changed":
        if elements is None and content:
            siblings[at] = [tag, None, (b"\1" if content[0] == 0 else b"\0") + content[1:]]
    else:
        siblings[at:at + 1] = made[way]


def changes(der):
    """What is signed in a certificate, after each change that makes a difference."""
    (_, (signed, *_), _), = parsed(der)
    seen = {encoded(signed)}
    for place in places(signed[1]):
        for way in WAYS.values():
            tree = copy.deepcopy(signed)
            siblings = tree[1]
            for at in place[:-1]:
                siblings = siblings[at][1]
            changed(siblings, place[-1], way)
            made = encoded(tree)
            if made not in seen:
                seen.add(made)
                yield place, way, made


def signed_again(signed, key):
    return sequence(signed, ALGORITHMS[key.usual], bits(key.sign(signed, key.usual)))


rows = []
for place, way, made in changes(good):
    rows.append(("server", place, way, [signed_again(made, middle_key), middle]))
for place, way, made in changes(middle):
    above = signed_again(made, root_key)
    rows.append(("authority", place, way, [good, above]))
    if place[:3] == CONSTRAINTS:
        rows.extend((f"{kind} shut out", place, way, [held, above]) for kind, held in shut_out.items())

asked = [Claim("", "", chain, "good.test", NOW, (root,), None) for _, _, _, chain in rows]
stricter, laxer, met = exceptions(STRICTER), exceptions(LAXER), set()
file = ClaimsFile()
file.add(Claim("unchanged", "accepted", [good, middle], "good.test", NOW, (root,), None))
for (side, place, way, _), claim, by_go in zip(rows, asked, go_answers(asked)):
    key = (side, ".".join(map(str, place)), way)
    if key in stricter | laxer:
        assert by_go == (key in stricter), key
        met.add(key)
    answer = "accepted" if by_go != (key in stricter | laxer) else "refused"
    file.add(claim._replace(note=f"{side}, {key[1]} {way}", answer=answer))
assert met == stricter | laxer, (stricter | laxer) - met
print(f"Go answers {len(met)} of {len(rows)} otherwise")
file.save(pathlib.Path(sys.argv[1]))
