"""claims.py FILE -- makes what servers may claim, good and bad, each with the answer that Blorp
must give, and writes it to FILE for the certificates suite. It fails if Blorp is to accept a
claim that both openssl and Go refuse, and says how often each agrees. It needs openssl and Go."""
import pathlib, random, sys

from claims_file import Claim, ClaimsFile, go_answers, openssl_answers
from making import (ALGORITHMS, ANY, CLIENT, FALSE, NULL, P256, P384, P521, SERVER, TRUE, EcKey, RsaKey, address,
    authority, bits, certificate, directory, dns, extension, for_names, identifier, integer, mail, name, part, pem,
    purposes, raw_usage, rsa_public, sequence, tlv, usage, within)

random.seed(3)
ACCEPTED, EXPIRED, WRONG_NAME = "accepted", "expired", "wrong-name"
UNTRUSTED, UNUSABLE, FORGED = "untrusted", "unusable", "forged"
# openssl and Go both refuse an authority that issued itself. RFC 5280 does not count one
# (6.1.4) or constrain its name (6.1.3), and macOS accepts these two.
MACOS_ALONE_AGREES = {
    "a path length of 0, and one below that issued itself",
    "constraint: an authority named as its issuer is left out",
}
HOST = "good.test"
DAY = 86400
NOW = 1797000000
START, END, LATER = NOW - 30 * DAY, NOW + 60 * DAY, NOW + 3650 * DAY
claims = []


def ec(curve=P256):
    return EcKey(curve, random.randrange(1, curve.n))


# The root, the authority below it, and a server's certificate, which most claims change.
root_key, middle_key, lower_key, server_key, other_key = ec(P384), ec(), ec(P384), ec(), ec()
rsa = RsaKey(2048)
ROOT, MIDDLE, LOWER = name("Test Root"), name("Test Middle"), name("Test Lower")
ISSUING = [authority(), usage("keyCertSign", "cRLSign")]
FOR_SERVERS = [usage("digitalSignature"), purposes(SERVER)]
UNKNOWN = "1.3.6.1.4.1.99999.1"


def serving(*names):
    return [*FOR_SERVERS, for_names(*names or (HOST,))]


def server(key=server_key, issuer=MIDDLE, signer=middle_key, start=START, end=END, extensions=None, subject=name(HOST),
    **options):
    extensions = serving() if extensions is None else extensions
    return certificate(subject, key, issuer, signer, start, end, extensions, **options)


def issuing(subject=MIDDLE, key=middle_key, issuer=ROOT, signer=root_key, start=START, end=LATER, extensions=ISSUING,
    **options):
    return certificate(subject, key, issuer, signer, start, end, extensions, **options)


good, middle = server(), issuing()
root = issuing(subject=ROOT, key=root_key)
old_root_key, OLD = ec(P384), name("Old Root")
old_root = issuing(subject=OLD, key=old_root_key, issuer=OLD, signer=old_root_key)
# An authority below MIDDLE, and a server's certificate that it issued.
lower = issuing(subject=LOWER, key=lower_key, issuer=MIDDLE, signer=middle_key)
under_lower = server(issuer=LOWER, signer=lower_key)
# MIDDLE again with another key, issued by itself.
again = issuing(key=lower_key, issuer=MIDDLE, signer=middle_key)


def claim(note, answer, chain, host=HOST, roots=(root,), now=NOW, proof=None):
    claims.append(Claim(note, answer, chain, host, now, roots, proof))


def serves(note, answer, extensions, **options):
    """A server's certificate with these extensions."""
    claim(note, answer, [server(extensions=extensions), middle], **options)


def through(note, answer, extensions):
    """The authority's certificate with these extensions."""
    claim(note, answer, [good, issuing(extensions=extensions)])


def ways_to_a_root():
    claim("one authority", ACCEPTED, [good, middle])
    claim("no authority between", ACCEPTED, [server(issuer=ROOT, signer=root_key)])
    claim("two authorities", ACCEPTED, [under_lower, lower, middle])
    claim("two, in the wrong order", ACCEPTED, [under_lower, middle, lower])
    claim("the root sent too", ACCEPTED, [good, middle, root])
    claim("the authority twice", ACCEPTED, [good, middle, middle])
    other = issuing(subject=name("Else"), key=other_key, issuer=name("Else"), signer=other_key)
    claim("an unrelated one between", ACCEPTED, [good, other, middle])
    claim("rubbish after", ACCEPTED, [good, middle, b"rubbish"])
    claim("no authority sent", UNTRUSTED, [good])
    claim("another root known", UNTRUSTED, [good, middle], roots=(old_root,))
    claim("no root known", UNTRUSTED, [good, middle, root], roots=())

    cross = issuing(subject=ROOT, key=root_key, issuer=OLD, signer=old_root_key)
    claim("cross-signed, the new root known", ACCEPTED, [good, middle, cross])
    claim("cross-signed, the old root known", ACCEPTED, [good, middle, cross], roots=(old_root,))
    claim("cross-signed, both known", ACCEPTED, [good, middle, cross], roots=(old_root, root))
    expired = issuing(issuer=OLD, signer=old_root_key, start=START - 900 * DAY, end=START)
    claim("cross-signed by an expired one, first", ACCEPTED, [good, expired, middle], roots=(old_root, root))
    claim("cross-signed by an expired one alone", EXPIRED, [good, expired], roots=(old_root, root))
    narrow = issuing(issuer=OLD, signer=old_root_key, extensions=[*ISSUING, within(permitted=["else.test"])])
    claim("a way with other constraints, first", ACCEPTED, [good, narrow, middle], roots=(old_root, root))

    claim("the authority is the root known", ACCEPTED, [good, middle], roots=(middle,))
    own = server(issuer=name(HOST), signer=server_key)
    claim("its own issuer, known", ACCEPTED, [own], roots=(own,))
    claim("its own issuer, unknown", UNTRUSTED, [own])
    own = server(issuer=name(HOST), signer=server_key, end=NOW - 1)
    claim("its own issuer, known, late", EXPIRED, [own], roots=(own,))

    fake_key = ec(P384)
    fake_root = issuing(subject=ROOT, key=fake_key, signer=fake_key)
    claim("a root of the same name", UNTRUSTED, [good, middle], roots=(fake_root,))
    claim("two roots of the same name", ACCEPTED, [good, middle], roots=(fake_root, root))
    at = good.index(HOST.encode(), 200)
    claim("a name changed after signing", UNTRUSTED, [good[:at] + b"h" + good[at + 1:], middle], host="hood.test")
    claim("another's signature", UNTRUSTED, [server(signature=other_key.sign(b"x", other_key.usual)), middle])
    first, second = ec(), ec()
    circle = [
        server(issuer=name("A"), signer=first),
        issuing(subject=name("A"), key=first, issuer=name("B"), signer=second),
        issuing(subject=name("B"), key=second, issuer=name("A"), signer=first),
    ]
    claim("a circle", UNTRUSTED, circle)


def bounds():
    """Each of the search's bounds, at its edge where a claim can be."""
    keys = [ec() for _ in range(7)]
    for count, words, answer in ((6, "six", ACCEPTED), (7, "seven", UNTRUSTED)):
        chain, issuer, signer = [], ROOT, root_key
        for place, key in enumerate(keys[:count]):
            chain.insert(0, issuing(subject=name(f"L{place}"), key=key, issuer=issuer, signer=signer))
            issuer, signer = name(f"L{place}"), key
        claim(f"{words} authorities", answer, [server(issuer=issuer, signer=signer), *chain])

    climbs()
    others = [issuing(key=ec(), issuer=MIDDLE, signer=ec()) for _ in range(14)]
    claim("fourteen of one name that issue each other", UNTRUSTED, [good, *others])
    # Each costs two signatures, of the twelve that a search may check.
    decoy_key = ec(P384)
    decoys = [issuing(key=decoy_key, start=START + second) for second in range(14)]
    claim("the right authority after five others of its name", ACCEPTED, [good, *decoys[:5], middle])
    claim("the right authority after six others of its name", UNTRUSTED, [good, *decoys[:6], middle])
    claim("the right authority sent sixteenth", ACCEPTED, [good, *[b"rubbish"] * 14, middle])
    claim("the right authority sent seventeenth", UNTRUSTED, [good, *[b"rubbish"] * 15, middle])
    unsigned = issuing(key=decoy_key, signer=decoy_key)
    claim("an authority that the root did not sign", UNTRUSTED, [server(signer=decoy_key), unsigned])

    large = server(extensions=[*serving(), extension(UNKNOWN, b"x" * 100000)])
    claim("a certificate of 100 KB", ACCEPTED, [large, middle])
    claim("a certificate of 100 KB, after one that did not sign it", UNTRUSTED, [large, decoys[0], middle])

    some = [extension(f"{UNKNOWN}.{place}", b"") for place in range(62)]
    serves("64 extensions", ACCEPTED, [*serving(), *some[:61]])
    serves("65 extensions", UNUSABLE, [*serving(), *some])

    # The subject is a name too, and within() adds a base: 141 * 141 checks, and 142 * 142.
    names, bases = ([f"{letter}{place}.good.test" for place in range(141)] for letter in "mn")
    crowd(140, ACCEPTED, names, bases)
    crowd(141, UNTRUSTED, names, bases)
    # 110 * 110 checks for each way, and the first is wrong.
    crowded = server(extensions=serving(HOST, *names[:108]))
    ways = [issuing(extensions=[*ISSUING, within(permitted=[permitted], excluded=bases[:109])])
        for permitted in ("else.test", HOST)]
    claim("110 names by 110 constraints, twice", UNTRUSTED, [crowded, *ways])


def climbs():
    """The server's certificate and each step from it is a climb, of which there may be 64."""
    def issued_by(issuer, count, subject="Test Middle"):
        return [issuing(subject=name(subject), key=other_key, issuer=name(issuer), signer=other_key,
            start=START + second) for second in range(count)]

    # Three that issue each other take 3 + 6 + 6 climbs from each that they could have issued,
    # and two take 2 + 2.
    circles = [*issued_by("Three", 3, "Three"), *issued_by("Two", 2, "Two"), *issued_by("Three", 3)]
    claim("the right authority on the 64th climb", ACCEPTED,
        [good, *circles, *issued_by("Two", 2), *issued_by("None", 4), middle])
    claim("the right authority on the 65th climb", UNTRUSTED, [good, *circles, *issued_by("Two", 3), middle])


def crowd(count, answer, names, bases):
    constraint = within(permitted=[HOST], excluded=bases[:count])
    constrained(f"{count + 1} names by {count + 1} constraints", answer, constraint, names=[HOST, *names[:count - 1]])


def dates():
    claim("late by a second", EXPIRED, [good, middle], now=END + 1)
    claim("at its last second", ACCEPTED, [good, middle], now=END)
    claim("at its first second", ACCEPTED, [good, middle], now=START)
    claim("early by a second", EXPIRED, [good, middle], now=START - 1)
    claim("a late authority", EXPIRED, [good, issuing(end=NOW - 1)])
    claim("an early authority", EXPIRED, [good, issuing(start=NOW + 1)])
    claim("a late root", EXPIRED, [good, middle], roots=(issuing(subject=ROOT, key=root_key, end=NOW - 1),))
    claim("late, and no root known", UNTRUSTED, [server(end=NOW - 1), middle], roots=(old_root,))
    claim("from 1950", ACCEPTED, [server(start=tlv(0x17, b"500101000000Z")), middle])
    claim("until 2060", ACCEPTED, [server(end=2840140800), middle])
    # RFC 5280, section 4.1.2.5, asks for two digits here, but a root in use has four.
    claim("a year before 2050 in four digits", ACCEPTED, [server(start=tlv(0x18, b"20260101000000Z")), middle])
    unread = {
        "no seconds": tlv(0x17, b"2801010000Z"),
        "an offset": tlv(0x17, b"280101000000+0000"),
        "no Z": tlv(0x17, b"280101000000"),
        "another letter for Z": tlv(0x17, b"280101000000Y"),
        "month 13": tlv(0x17, b"281301000000Z"),
        "30 February": tlv(0x17, b"280230000000Z"),
        "hour 24": tlv(0x17, b"280101240000Z"),
        "a fraction": tlv(0x18, b"20280101000000.5Z"),
        "a letter": tlv(0x17, b"28010100000aZ"),
        "a plain string": tlv(0x13, b"280101000000Z"),
    }
    for note, end in unread.items():
        claim("a date with " + note, UNUSABLE, [server(end=end), middle])


FOUR, SIX = bytes([192, 0, 2, 7]), bytes.fromhex("20010db8000000000000000000000007")
MAPPED = bytes(10) + b"\xff\xff" + FOUR


def names():
    def named(note, answer, names_, host=HOST):
        serves(note, answer, serving(*names_), host=host)

    claim("another host", WRONG_NAME, [good, middle], host="evil.test")
    claim("a host below", WRONG_NAME, [good, middle], host="a.good.test")
    claim("a host above", WRONG_NAME, [good, middle], host="test")
    claim("a last dot in the host", ACCEPTED, [good, middle], host="good.test.")
    named("upper case in both", ACCEPTED, ["GOOD.test"], host="Good.Test")
    named("the second name", ACCEPTED, ["else.test", HOST])
    serves("the common name alone", WRONG_NAME, FOR_SERVERS)
    named("a zero byte in the name", WRONG_NAME, [dns(b"good.test\0.evil.test")])
    named("a name not in ASCII", UNUSABLE, [dns("göod.test".encode()), HOST])
    named("an international name", ACCEPTED, ["*.xn--bcher-kva.test"], host="a.xn--bcher-kva.test")

    named("a wildcard", ACCEPTED, ["*.good.test"], host="a.good.test")
    named("a wildcard, two labels", WRONG_NAME, ["*.good.test"], host="b.a.good.test")
    named("a wildcard, no label", WRONG_NAME, ["*.good.test"])
    named("a wildcard, an empty label", WRONG_NAME, ["*.good.test"], host=".good.test")
    named("a wildcard in a label", WRONG_NAME, ["g*.test"])
    named("a wildcard lower down", WRONG_NAME, ["a.*.test"], host="a.good.test")
    named("a wildcard alone", WRONG_NAME, ["*"], host="good")

    both = [address(FOUR), address(SIX)]
    named("an IPv4 address", ACCEPTED, both, host="192.0.2.7")
    named("another IPv4 address", WRONG_NAME, both, host="192.0.2.8")
    named("an IPv6 address", ACCEPTED, both, host="2001:db8::7")
    named("another IPv6 address", WRONG_NAME, both, host="2001:db8::8")
    named("an address as a DNS name", WRONG_NAME, ["192.0.2.7"], host="192.0.2.7")
    named("a wildcard for an address", WRONG_NAME, ["*.0.2.7"], host="192.0.2.7")
    named("an address of 5 bytes", UNUSABLE, [HOST, address(b"12345")])
    named("an address with a mask", UNUSABLE, [HOST, address(FOUR + FOUR)])
    named("an IPv4 address in IPv6 form", UNUSABLE, [HOST, address(MAPPED)])

    no_subject = server(subject=name(), extensions=[*FOR_SERVERS, for_names(HOST, critical=True)])
    claim("no subject", ACCEPTED, [no_subject, middle])
    others = [mail("a@b.test"), tlv(0x86, b"https://b.test/"), directory(name("x"))]
    named("other kinds of name too", ACCEPTED, [HOST, *others])
    claim("a subject in UTF-16", ACCEPTED, [server(subject=sequence(organization(0x1E, "Evil"))), middle])

    # None of these hosts is a plain name, so no certificate is for one, whatever it says.
    odd = ("192.0.2.7.", "192.0.519", "1.2.3.4.5", "0x7f.1", "good.0x7f", "good.42", "good.0x", "good..", ".good.test",
        "*.good.test", "good.test..", "go%6fd.test")
    for host in odd:
        wildcard = "*." + host.split(".", 1)[1].rstrip(".")
        named(f"host {host}", WRONG_NAME, dict.fromkeys([host, host.rstrip("."), wildcard]), host=host)
    named("host good.4you", ACCEPTED, ["good.4you"], host="good.4you")
    named("host a_b.good.test", ACCEPTED, ["*.good.test"], host="a_b.good.test")


def uses():
    through("an authority without constraints", UNTRUSTED, [usage("keyCertSign")])
    through("no extensions in the authority", UNTRUSTED, None)
    through("a server's certificate as authority", UNTRUSTED, serving("middle.test"))
    through("not an authority", UNTRUSTED, [extension("2.5.29.19", sequence(), True), usage("keyCertSign")])
    through("an authority that may not sign certificates", UNTRUSTED, [authority(), usage("digitalSignature", "cRLSign")])
    through("an authority with an empty key usage", UNTRUSTED, [authority(), usage()])
    through("an authority with no key usage", ACCEPTED, [authority()])
    through("an authority that is not critical", ACCEPTED, [authority(critical=False), usage("keyCertSign")])
    through("an authority for clients", UNTRUSTED, [*ISSUING, purposes(CLIENT)])
    through("an authority for servers", ACCEPTED, [*ISSUING, purposes(CLIENT, SERVER)])
    through("an authority for any use", ACCEPTED, [*ISSUING, purposes(ANY)])

    none_below, one_below = ([authority(limit), usage("keyCertSign")] for limit in (0, 1))
    through("a path length of 0, and none below", ACCEPTED, none_below)
    claim("a path length of 0, and one below", UNTRUSTED, [under_lower, lower, issuing(extensions=none_below)])
    claim("a path length of 1, and one below", ACCEPTED, [under_lower, lower, issuing(extensions=one_below)])
    claim("a path length of 0, and one below that issued itself", ACCEPTED,
        [server(signer=lower_key), again, issuing(extensions=none_below)])
    short = issuing(subject=ROOT, key=root_key, extensions=none_below)
    claim("a root with a path length of 0", UNTRUSTED, [good, middle], roots=(short,))
    no_authority = issuing(subject=ROOT, key=root_key, extensions=[usage("keyCertSign")])
    claim("a root that is no authority", UNTRUSTED, [good, middle], roots=(no_authority,))

    may_sign, for_server, host = usage("digitalSignature"), purposes(SERVER), for_names(HOST)
    serves("no key usage", ACCEPTED, [for_server, host])
    serves("an empty key usage", UNUSABLE, [usage(), for_server, host])
    serves("a key usage of zeros", UNUSABLE, [raw_usage(bits(b"\0", 7)), for_server, host])
    serves("key usage with a bit past its end", UNUSABLE, [raw_usage(bits(b"\x81", 1)), for_server, host])
    # Two roots in use have such zeros.
    serves("key usage with zeros at its end", ACCEPTED, [raw_usage(bits(b"\x80\0")), for_server, host])
    serves("for encipherment alone", UNUSABLE, [usage("keyEncipherment"), for_server, host])
    serves("no purposes", ACCEPTED, [may_sign, host])
    serves("for clients alone", UNUSABLE, [may_sign, purposes(CLIENT), host])
    serves("for any use", UNUSABLE, [may_sign, purposes(ANY), host])
    serves("for servers and clients", ACCEPTED, [may_sign, purposes(SERVER, CLIENT), host])
    serves("also an authority", ACCEPTED, [*serving(), authority()])


def extensions():
    serves("one not known", ACCEPTED, [*serving(), extension(UNKNOWN, b"x")])
    unknown = extension(UNKNOWN, b"x", critical=True)
    serves("a critical one not known", UNUSABLE, [*serving(), unknown])
    through("a critical one not known in the authority", UNTRUSTED, [*ISSUING, unknown])
    strange = issuing(subject=ROOT, key=root_key, extensions=[*ISSUING, unknown])
    claim("a critical one not known in the root", UNTRUSTED, [good, middle], roots=(strange,))
    serves("one twice", UNUSABLE, [*serving(), for_names(HOST)])
    serves("an empty list of names", UNUSABLE, [*FOR_SERVERS, for_names()])
    serves("an empty list of extensions", UNUSABLE, [])
    for note, answer, flag in (("false", ACCEPTED, FALSE), ("1", UNUSABLE, b"\1\1\1")):
        odd = sequence(identifier("2.5.29.17"), flag, tlv(4, sequence(dns(HOST))))
        serves(f"critical written as {note}", answer, [*FOR_SERVERS, odd])
    serves("one not known, critical written as false", ACCEPTED,
        [*serving(), sequence(identifier(UNKNOWN), FALSE, tlv(4, b"x"))])
    after = extension("2.5.29.17", sequence(dns(HOST)) + b"\0")
    serves("bytes after an extension's value", UNUSABLE, [*FOR_SERVERS, after])
    needless = sequence(tlv(6, b"\x55\x80\x1d\x1e"), tlv(4, b"x"))
    serves("an identifier with a needless byte", UNUSABLE, [*serving(), needless])
    limits = {"an authority written as false": (ACCEPTED, FALSE),
        "an authority written as 1": (UNUSABLE, b"\1\1\1"),
        "a path length without an authority": (UNUSABLE, integer(0)),
        "a path length for an authority written as false": (UNUSABLE, FALSE + integer(0))}
    for note, (answer, value) in limits.items():
        serves(note, answer, [*serving(), extension("2.5.29.19", sequence(value))])
    through("an issuer written as no authority", UNTRUSTED,
        [extension("2.5.29.19", sequence(FALSE), True), usage("keyCertSign")])
    below = extension("2.5.29.19", sequence(TRUE, integer(-1)), True)
    through("a path length below 0", UNTRUSTED, [below, usage("keyCertSign")])
    serves("constraints in a server's certificate", UNUSABLE, [*serving(), within(permitted=[HOST])])


def organization(tag, text):
    encoding = {0x1E: "utf-16-be", 0x14: "latin-1"}.get(tag, "utf-8")
    return part("2.5.4.10", tag, text.encode(encoding))


def constrained(note, answer, constraint, names=(HOST,), host=HOST, subject=name(HOST)):
    """A server's certificate whose issuer has name constraints."""
    chain = [server(extensions=serving(*names), subject=subject), issuing(extensions=[*ISSUING, constraint])]
    claim("constraint: " + note, answer, chain, host=host)


def name_constraints():
    permitted = {
        "itself": (ACCEPTED, [HOST]),
        "above": (ACCEPTED, ["test"]),
        "another": (UNTRUSTED, ["else.test"]),
        "one of two": (ACCEPTED, ["else.test", HOST]),
        "a like ending": (UNTRUSTED, ["ood.test"]),
        "upper case": (ACCEPTED, ["GOOD.TEST"]),
        "below alone": (UNTRUSTED, ["a.good.test"]),
        "a first dot, a name below": (ACCEPTED, [".test"]),
        "a first dot, the name itself": (UNTRUSTED, [".good.test"]),
        "a mail address, and none present": (ACCEPTED, [mail("b.test")]),
    }
    for note, (answer, bases) in permitted.items():
        constrained(note, answer, within(permitted=bases))
    excluded = {
        "excluded": (UNTRUSTED, [HOST]),
        "excluded above": (UNTRUSTED, ["test"]),
        "another excluded": (ACCEPTED, ["else.test"]),
        "everything excluded": (UNTRUSTED, [""]),
        "an underscore": (ACCEPTED, ["_a.else.test"]),
        "a first dot excluded, the name itself": (UNTRUSTED, [".good.test"]),
    }
    for note, (answer, bases) in excluded.items():
        constrained(note, answer, within(excluded=bases))
    constrained("permitted and excluded", UNTRUSTED, within(permitted=["test"], excluded=[HOST]))
    constrained("a second name outside", UNTRUSTED, within(permitted=[HOST]), names=(HOST, "else.test"))
    with_mail = (HOST, mail("a@b.test"))
    constrained("a mail address, and one present", UNTRUSTED, within(permitted=[mail("b.test")]), names=with_mail)
    constrained("an excluded mail address, and one present", UNTRUSTED, within(excluded=[mail("b.test")]), names=with_mail)
    constrained("empty", UNTRUSTED, extension("2.5.29.30", sequence(), True))
    least = tlv(0xA0, sequence(dns(HOST), tlv(0x80, b"\1")))
    constrained("a least distance", UNTRUSTED, extension("2.5.29.30", sequence(least), True))

    star = {"names": ("*.good.test",)}
    below = {**star, "host": "b.good.test"}
    constrained("a wildcard inside", ACCEPTED, within(permitted=[HOST]), **below)
    constrained("a wildcard that reaches outside", UNTRUSTED, within(permitted=["a.good.test"]), **star, host="a.good.test")
    constrained("a wildcard that reaches an excluded name", UNTRUSTED, within(excluded=["a.good.test"]), **below)
    constrained("a first dot excluded, a wildcard for that name", UNTRUSTED, within(excluded=[".a.good.test"]), **below)
    constrained("a wildcard beside an excluded name", ACCEPTED, within(excluded=["b.a.good.test"]), **below)
    constrained("a wildcard beside an excluded name elsewhere", ACCEPTED, within(excluded=["a.else.test"]), **below)

    strange = issuing(subject=ROOT, key=root_key, extensions=[*ISSUING, within(permitted=["else.test"])])
    claim("constraint: in the root", UNTRUSTED, [good, middle], roots=(strange,))
    above = issuing(extensions=[*ISSUING, within(permitted=["else.test"])])
    claim("constraint: two levels up", UNTRUSTED, [under_lower, lower, above])
    named = server(issuer=name("Test Lower", "Evil"), signer=lower_key)
    for note, held, base in (("subject", [], directory(name(None, "Evil"))),
        ("DNS name", [for_names("evil.test")], "evil.test")):
        between = issuing(subject=name("Test Lower", "Evil"), key=lower_key, issuer=MIDDLE, signer=middle_key,
            extensions=[*ISSUING, *held])
        claim(f"constraint: an authority's own {note} excluded", UNTRUSTED,
            [named, between, issuing(extensions=[*ISSUING, within(excluded=[base])])])
    claim("constraint: a server's certificate named as its issuer", UNTRUSTED, [server(subject=MIDDLE), above])
    left_out = within(permitted=[HOST], excluded=[directory(name("Test Lower"))])
    claim("constraint: an authority named as its issuer is left out", ACCEPTED,
        [server(signer=lower_key), again, issuing(extensions=[*ISSUING, left_out])])

    # A constraint that cannot be read for certain, and one of a kind that does not exist.
    for base in ("else.test.", "..else.test", ".", "else..test", "else.test ", "*.else.test", "https://else.test",
        "a@else.test", "else.test\0"):
        constrained(f"{base!r} excluded", UNTRUSTED, within(excluded=[base]))
        constrained(f"{base!r} permitted too", UNTRUSTED, within(permitted=[HOST, base]))
    for tag in (0xA2, 0x30, 0x89, 0x04):
        base = tlv(tag, dns("else.test") if tag & 0x20 else b"else.test")
        constrained(f"tag {tag:02x} excluded", UNTRUSTED, within(excluded=[base]))


def address_constraints():
    def bounded(note, answer, constraint, data, host):
        constrained(note, answer, constraint, names=(address(data),), host=host)

    one = (FOUR, "192.0.2.7")
    near, far = (address(bytes([192, 0, third, 0, 255, 255, 255, 0])) for third in (2, 3))
    bounded("an address inside", ACCEPTED, within(permitted=[near]), *one)
    bounded("an address outside", UNTRUSTED, within(permitted=[far]), *one)
    bounded("an excluded address", UNTRUSTED, within(excluded=[near]), *one)
    bounded("an IPv6 address for IPv4", UNTRUSTED, within(permitted=[address(SIX + b"\xff" * 16)]), *one)
    another = within(excluded=[address(FOUR + b"\xff" * 4)])
    bounded("another address excluded", ACCEPTED, another, SIX, "2001:db8::7")
    beyond = within(excluded=[address(FOUR + b"\xff\xff\xff\0")])
    bounded("an excluded range with bits past its mask", UNTRUSTED, beyond, bytes([192, 0, 2, 9]), "192.0.2.9")
    hole = within(excluded=[address(FOUR + b"\xff\0\xff\xff")])
    bounded("a mask with a hole, inside", UNTRUSTED, hole, bytes([192, 9, 2, 7]), "192.9.2.7")
    bounded("a mask with a hole, outside", ACCEPTED, hole, bytes([192, 9, 3, 7]), "192.9.3.7")
    constrained("a name where only addresses are named", ACCEPTED, within(permitted=[near]))
    constrained("a mask of 3 bytes", UNTRUSTED, within(permitted=[address(FOUR + b"\xff" * 3)]))
    constrained("a mask of 5 bytes", UNTRUSTED, within(excluded=[address(FOUR + b"\xff" * 5)]))
    constrained("an IPv4 range in IPv6 form", UNTRUSTED, within(excluded=[address(MAPPED + b"\xff" * 16)]))


def directory_constraints():
    subject = name(HOST, "Good")
    bounded = {
        "inside": (ACCEPTED, {"permitted": [directory(name(None, "Good"))]}),
        "permitted in upper case": (ACCEPTED, {"permitted": [directory(name(None, "GOOD"))]}),
        "outside": (UNTRUSTED, {"permitted": [directory(name(None, "Else"))]}),
        "excluded": (UNTRUSTED, {"excluded": [directory(name(None, "Good"))]}),
    }
    for note, (answer, bases) in bounded.items():
        constrained("directory: " + note, answer, within(**bases), subject=subject)

    evil, fine = organization(0x0C, "Evil Inc"), organization(0x0C, "Good Inc")
    constrained("directory: a subject in UTF-16, and another permitted", UNTRUSTED,
        within(permitted=[directory(sequence(fine))]), subject=sequence(organization(0x1E, "Good Inc")))
    two_in_one = tlv(0x31, evil[2:], name("x")[4:])
    # What is excluded, and the subject's one part.
    shut = {
        "the same": (UNTRUSTED, evil, evil),
        "another": (ACCEPTED, evil, fine),
        "upper case": (UNTRUSTED, evil, organization(0x0C, "EVIL INC")),
        "another kind of string": (UNTRUSTED, evil, organization(0x13, "Evil Inc")),
        "more spaces": (UNTRUSTED, evil, organization(0x0C, " Evil   Inc ")),
        "a subject in UTF-16": (UNTRUSTED, evil, organization(0x1E, "Evil Inc")),
        "a subject in Teletex": (UNTRUSTED, evil, organization(0x14, "Evil Inc")),
        "a subject not in ASCII": (UNTRUSTED, evil, organization(0x0C, "Evil Incé")),
        "two in one part of the subject": (UNTRUSTED, evil, two_in_one),
        "a base not in ASCII": (UNTRUSTED, organization(0x0C, "Böse"), fine),
        "a base in UTF-16": (UNTRUSTED, organization(0x1E, "Evil Inc"), fine),
        "two in one part of the base": (UNTRUSTED, two_in_one, fine),
    }
    for note, (answer, base, held) in shut.items():
        constraint = within(excluded=[directory(sequence(base))])
        constrained("directory: " + note, answer, constraint, subject=sequence(held))


def keys_and_signatures():
    by_rsa = issuing(key=rsa)
    for name_ in ("sha256", "sha384", "sha512"):
        claim(f"P-256 authority, {name_}", ACCEPTED, [server(algorithm=("ecdsa", name_)), middle])
        by_root = server(issuer=ROOT, signer=root_key, algorithm=("ecdsa", name_))
        claim(f"P-384 authority, {name_}", ACCEPTED, [by_root])
        claim(f"RSA authority, {name_}", ACCEPTED, [server(signer=rsa, algorithm=("pkcs1", name_)), by_rsa])
        claim(f"RSA authority, PSS, {name_}", ACCEPTED, [server(signer=rsa, algorithm=("pss", name_)), by_rsa])
    claim("SHA-1 with RSA", UNTRUSTED, [server(signer=rsa, algorithm=("pkcs1", "sha1")), by_rsa])
    claim("SHA-1 with ECDSA", UNTRUSTED, [server(algorithm=("ecdsa", "sha1")), middle])

    large, LARGE = RsaKey(4096), name("RSA Root")
    chain = [server(issuer=LARGE, signer=large)]
    for note, name_ in (("RSA of 4,096 bits", "sha256"), ("a root signed with SHA-1", "sha1")):
        own = issuing(subject=LARGE, key=large, issuer=LARGE, signer=large, algorithm=("pkcs1", name_))
        claim(note, ACCEPTED, chain, roots=(own,))
    claim("an RSA key for the server", ACCEPTED, [server(key=rsa), middle])
    small = RsaKey(1024)
    claim("RSA of 1,024 bits for the server", UNUSABLE, [server(key=small), middle])
    claim("RSA of 1,024 bits for the authority", UNTRUSTED, [server(signer=small), issuing(key=small)])
    for exponent in (3, 43147, 65537, 1, 4, 65539, 2 ** 24 + 1, 2 ** 32 - 5, -3):
        answer = ACCEPTED if exponent in (3, 43147, 65537) else UNUSABLE
        claim(f"RSA with the exponent {exponent}", answer, [server(public=rsa_public(rsa.modulus, exponent)), middle])

    claim("a P-521 key for the server", UNUSABLE, [server(key=ec(P521)), middle])
    edwards = sequence(sequence(identifier("1.3.101.112")), bits(P256.written(ec().point[0])))
    claim("Ed25519 for the server", UNUSABLE, [server(public=edwards), middle])
    x, y = server_key.point
    claim("a key off the curve", UNUSABLE, [server(public=P256.key((x, y ^ 1))), middle])
    claim("two names for the signature", UNUSABLE, [server(outer=ALGORITHMS["ecdsa", "sha384"]), middle])
    claim("bits left over in the signature", UNUSABLE, [server(unused=1), middle])


def encoding():
    def read(note, answer, first):
        claim("DER: " + note, answer, [first, middle])

    read("nothing", UNUSABLE, b"")
    read("a byte after", UNUSABLE, good + b"\0")
    read("cut", UNUSABLE, good[:-1])
    read("a set", UNUSABLE, b"\x31" + good[1:])
    read("a long length of 3 bytes", UNUSABLE, b"\x30\x83\0" + good[2:])
    read("no end", UNUSABLE, b"\x30\x80" + good[4:] + b"\0\0")
    read("version 1", UNUSABLE, server(version=None))
    read("version 2", UNUSABLE, server(version=1))
    read("version 4", UNUSABLE, server(version=3))
    bare = certificate(name(HOST), server_key, MIDDLE, middle_key, START, END, None)
    read("no extensions at all", WRONG_NAME, bare)
    first, second = tlv(0x81, b"\0\1"), tlv(0x82, b"\0\1")
    read("unique ids", ACCEPTED, server(ids=first + second))
    read("unique ids out of order", UNUSABLE, server(ids=second + first))
    read("a field not known", UNUSABLE, server(ids=tlv(0xA4, NULL)))

    body = lambda data: data[2 + (data[1] & 127 if data[1] & 128 else 0):]
    read("a tag of two bytes", UNUSABLE, server(mend=lambda data: sequence(body(data), b"\xbf\x24\2\5\0")))
    # RFC 5280 asks that a reader take a negative serial number.
    serials = {
        "a serial of 0": (ACCEPTED, b"\2\1\0"),
        "a serial above 127": (ACCEPTED, b"\2\2\0\x85"),
        "a negative serial": (ACCEPTED, b"\2\1\xfb"),
        "a serial with a needless 0": (UNUSABLE, b"\2\2\0\5"),
        "a negative serial with a needless FF": (UNUSABLE, b"\2\2\xff\xfb"),
        "a serial with a needless length byte": (UNUSABLE, b"\2\x81\1\5"),
        "an empty serial": (UNUSABLE, b"\2\0"),
    }
    for note, (answer, serial) in serials.items():
        # The version before it is 5 bytes, and the serial 5 itself 3.
        read(note, answer, server(serial=5, mend=lambda data: sequence(body(data)[:5], serial, body(data)[8:])))


def bundles():
    text, other = pem(root), pem(old_root)
    lines = text.splitlines()

    def bundled(note, answer, bundle):
        claim("bundle: " + note, answer, [good, middle], roots=bundle if isinstance(bundle, bytes) else bundle.encode())

    for mark in ("#", "# ", "trusted until May: ", " ", "\\"):
        bundled(f"{mark!r} before BEGIN", UNTRUSTED, mark + text)
        bundled(f"{mark!r} before END", UNTRUSTED, text.replace("-----END", mark + "-----END"))
    bundled("every line commented out", UNTRUSTED, "".join(f"#{line}\n" for line in lines))
    bundled("a comment on BEGIN's line", UNTRUSTED, text.replace("BEGIN CERTIFICATE-----", "BEGIN CERTIFICATE----- # old"))
    bundled("one commented out, then a good one", ACCEPTED, "#" + other + text)
    bundled("a good one, then one commented out", ACCEPTED, text + "#" + other)
    no_end = other.replace("-----END CERTIFICATE-----\n", "")
    bundled("one commented out inside another that has no END", UNTRUSTED, no_end + "#" + text)
    bundled("spaces at the ends of lines", ACCEPTED, "".join(line + " \t \n" for line in lines))
    bundled("CRLF", ACCEPTED, text.replace("\n", "\r\n"))
    bundled("no line end at the end", ACCEPTED, text.rstrip("\n"))
    cut = "".join(other.splitlines(True)[:4])
    bundled("BEGIN with no END, then a good one", ACCEPTED, cut + text)
    bundled("a good one, then BEGIN with no END", ACCEPTED, text + cut)
    bundled("no END", UNTRUSTED, text[:text.index("-----END")])
    bundled("END alone, then a good one", ACCEPTED, "-----END CERTIFICATE-----\n" + text)
    latin = b"# Autorit\xe9\n" + other.encode() + b"\xff\xfe\n" + text.encode()
    bundled("text between that is not UTF-8", ACCEPTED, latin)
    bundled("another kind of block", UNTRUSTED, text.replace("CERTIFICATE", "TRUSTED CERTIFICATE"))
    bundled("rubbish in the block", UNTRUSTED, text.replace(lines[2], lines[2][:-1] + "!"))
    bundled("empty", UNTRUSTED, "")


def handshakes():
    said = b" " * 64 + b"TLS 1.3, server CertificateVerify\0" + bytes(range(32))
    by_rsa, by_384 = server(key=rsa), server(key=lower_key)

    def proven(note, answer, held, scheme, key, algorithm, signed=said):
        signature = key.sign(signed, algorithm)
        claim("handshake: " + note, answer, [held, middle], proof=(scheme, said, signature))

    small, wide = ("ecdsa", "sha256"), ("ecdsa", "sha384")
    proven("P-256", ACCEPTED, good, 0x0403, server_key, small)
    proven("P-384", ACCEPTED, by_384, 0x0503, lower_key, wide)
    for scheme, name_ in ((0x0804, "sha256"), (0x0805, "sha384"), (0x0806, "sha512")):
        proven(f"RSA, PSS with {name_}", ACCEPTED, by_rsa, scheme, rsa, ("pss", name_))
    proven("something else was signed", FORGED, good, 0x0403, server_key, small, signed=said + b"x")
    proven("another's key", FORGED, good, 0x0403, other_key, small)
    claim("handshake: no signature", FORGED, [good, middle], proof=(0x0403, said, b""))
    proven("P-256 that says P-384", FORGED, good, 0x0503, server_key, wide)
    proven("P-384 that says P-256", FORGED, by_384, 0x0403, lower_key, small)
    wrong = ((0x0401, "pkcs1", "sha256"), (0x0501, "pkcs1", "sha384"), (0x0601, "pkcs1", "sha512"),
        (0x0201, "pkcs1", "sha1"), (0x0809, "pss", "sha256"), (0x0805, "pss", "sha256"))
    for scheme, kind, name_ in wrong:
        proven(f"RSA, {kind} with {name_} as {scheme:04x}", FORGED, by_rsa, scheme, rsa, (kind, name_))
    for scheme in (0x0807, 0x0203, 0x0603, 0x0804, 0xFFFF):
        proven(f"P-256 as {scheme:04x}", FORGED, good, scheme, server_key, small)


for group in (ways_to_a_root, bounds, dates, names, uses, extensions, name_constraints, address_constraints,
    directory_constraints, keys_and_signatures, encoding, bundles, handshakes):
    group()

asked = [one for one in claims if one.proof is None]
openssl_says, go_says = openssl_answers(asked), go_answers(asked)
for one, by_openssl, by_go in zip(asked, openssl_says, go_says):
    alone = one.answer == ACCEPTED and not by_openssl and not by_go
    assert alone == (one.note in MACOS_ALONE_AGREES), one.note
for judge, says in (("openssl", openssl_says), ("Go", go_says)):
    agree = sum((one.answer == ACCEPTED) == said for one, said in zip(asked, says))
    print(f"{judge} agrees on {agree} of {len(asked)}")
file = ClaimsFile()
for one in claims:
    file.add(one)
file.save(pathlib.Path(sys.argv[1]))
