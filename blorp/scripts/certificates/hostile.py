"""hostile.py PROGRAM... -- times what Blorp takes to refuse or accept chains that a server could
send to make it work hard. Each PROGRAM is the certificates suite's; README.md says how to build
it. A server can send 128 KiB, so every chain fits that. It needs openssl."""
import pathlib, random, subprocess, sys, time

from claims_file import Claim, ClaimsFile
from making import (P256, P384, SERVER, EcKey, RsaKey, address, authority, certificate, directory, extension,
    for_names, integer, name, part, purposes, sequence, usage, within, work)

random.seed(5)
MOST_BYTES = 128 * 1024
DAY = 86400
NOW = 1797000000
START, END = NOW - 30 * DAY, NOW + 900 * DAY
ISSUING = [authority(), usage("keyCertSign")]
FOR_SERVERS = [usage("digitalSignature"), purposes(SERVER)]
FILLER = "1.3.6.1.4.1.1"
HOST = "good.test"
root_key, middle_key = (EcKey(P384, random.randrange(1, P384.n)) for _ in range(2))
server_key = EcKey(P256, random.randrange(1, P256.n))
# The key that costs most to check with.
large_key = RsaKey(8192)
ROOT, MIDDLE, LARGE, SERVED = name("Root"), name("Middle"), name("Large"), name(HOST)
BY_NONE = sequence(integer(random.getrandbits(380)), integer(random.getrandbits(380)))
BY_NONE_LARGE = (12345).to_bytes(1024, "big")
WIDE = {"algorithm": ("pkcs1", "sha512")}
root = certificate(ROOT, root_key, ROOT, root_key, START, END, ISSUING)
chains = {}


def server(extensions, subject=SERVED, issuer=ROOT, signer=root_key, **options):
    return certificate(subject, server_key, issuer, signer, START, END, extensions, **options)


def middle(place=0, issuer=ROOT, signer=root_key, **options):
    return certificate(MIDDLE, middle_key, issuer, signer, START + place, END, ISSUING, **options)


def large(place, issuer, signer, *more):
    """An authority with the large key. Each place makes another certificate."""
    return certificate(LARGE, large_key, issuer, signer, START + place, END, [*ISSUING, *more],
        algorithm=("pkcs1", "sha512") if signer is large_key else signer.usual)


def filled(count):
    return extension(FILLER, b"x" * count)


def of_one_name():
    """Many authorities that could each have issued the server's certificate."""
    plain = [*FOR_SERVERS, for_names(HOST)]
    served = server(plain, issuer=MIDDLE, signature=BY_NONE)
    chains["15 that the root did not sign"] = [served, *(middle(at, signature=BY_NONE) for at in range(15))]
    chains["15 that the root signed"] = [served, *(middle(at) for at in range(15))]
    own = [middle(at, MIDDLE, middle_key, signature=BY_NONE) for at in range(15)]
    chains["15 that issue each other"] = [served, *own]
    heavy = server([*plain, filled(110000)], issuer=MIDDLE, signature=BY_NONE)
    chains["15 that the root signed, and 110 KB to hash"] = [heavy, *(middle(at) for at in range(14))]
    for size in (0, 14000, 110000):
        served = server([*plain, filled(size)], issuer=LARGE, signature=BY_NONE_LARGE, **WIDE)
        authorities = [large(at, LARGE, large_key) for at in range(5)]
        chains[f"5 large keys in turn, {size} bytes to hash"] = [served, *authorities, large(0, ROOT, root_key)]


def of_many_parts():
    many = [extension(f"{FILLER}.{place}", b"") for place in range(6000)]
    chains["6,000 extensions"] = [server([*FOR_SERVERS, for_names(HOST), *many])]
    many = [address(random.randbytes(4)) for _ in range(20000)]
    chains["20,000 names"] = [server([*FOR_SERVERS, for_names(*many)])]
    many = purposes(*(f"1.3.6.1.4.1.{place}" for place in range(9000)), SERVER)
    chains["9,000 purposes"] = [server([FOR_SERVERS[0], many, for_names(HOST)])]
    chains["a subject of 100,000 bytes"] = [server([*FOR_SERVERS, for_names(HOST)], subject=name("x" * 100000))]
    endless = sequence(integer(1 << 400000), integer(5))
    chains["a signature of 50,000 bytes"] = [server([*FOR_SERVERS, for_names(HOST)], signature=endless)]


def long_name(place, size):
    return f"{place:05d}" + "a" * 40 + "." + ("b" * 40 + ".") * max(0, size // 41 - 2) + "t"


def directory_name(last, count):
    return directory(sequence(*(part("2.5.4.10", 0x0C, text.encode()) for text in (*["x"] * count, last))))


# As many names by as many constraints as one way may have.
COUNT = 139


def by_constraints():
    kinds = {
        "wildcards by names": (lambda at: "*." + long_name(at, 100), lambda at: "." + long_name(at + COUNT, 90)),
        "wildcards by long names": (lambda at: "*." + long_name(at, 100), lambda at: "." + long_name(at + COUNT, 220)),
        "addresses by ranges": (lambda at: address(bytes(15) + bytes([at])),
            lambda at: address(bytes(14) + bytes([1, at]) + b"\xff" * 16)),
        "directory names of 4 parts": (lambda at: directory_name(f"n{at}", 3), lambda at: directory_name(f"e{at}", 3)),
        "directory names of 30 parts": (lambda at: directory_name(f"n{at}", 29), lambda at: directory_name(f"e{at}", 29)),
    }
    # Each climb reads these again, and 16 KiB of them leave a signature one step.
    many = purposes(*(f"1.3.6.1.4.1.{place}" for place in range(1000)), SERVER)
    for kind, (held, excluded) in kinds.items():
        served = server([*FOR_SERVERS, for_names(HOST, *map(held, range(COUNT)))], subject=name(), issuer=LARGE,
            signer=large_key, **WIDE)
        bound = large(0, ROOT, root_key, within(excluded=list(map(excluded, range(COUNT)))))
        chains[kind] = [served, bound]
        chains[kind + ", and 5 large keys first"] = [served, *(large(at, LARGE, large_key) for at in range(5)), bound]
        chains[kind + ", and 5 with 1,000 purposes"] = [served,
            *(large(at, LARGE, large_key, many) for at in range(5)), bound]


def seconds(program, path):
    """The least of some runs, since anything else only adds to it."""
    times = []
    for _ in range(5):
        start = time.perf_counter()
        said = subprocess.run([program, "claims", path], capture_output=True, text=True, check=True).stdout
        times.append(time.perf_counter() - start)
    return min(times), said


of_one_name()
of_many_parts()
by_constraints()
worst = [0] * len(sys.argv[1:])
for note, chain in chains.items():
    size = sum(map(len, chain))
    if size > MOST_BYTES:
        print(f"{note}: {size} bytes are too many to send")
        continue
    file = ClaimsFile()
    file.add(Claim(note, "accepted", chain, HOST, NOW, (root,), None))
    whole, names_alone = work / "whole.txt", work / "names.txt"
    whole.write_text("\n".join(file.lines) + "\n")
    names_alone.write_text("\n".join(file.lines[:-1]) + "\n")
    took = []
    for at, program in enumerate(sys.argv[1:]):
        (slow, said), (fast, _) = seconds(program, whole), seconds(program, names_alone)
        took.append(slow - fast)
        worst[at] = max(worst[at], slow - fast)
    answer = "accepted" if said.endswith("[]\n") else said.split()[-1].rstrip("]")
    print(f"{note:<52} {size:>7} bytes  {answer:<10}", "  ".join(f"{one * 1000:>6.0f} ms" for one in took))
print("the slowest:", ", ".join(f"{one * 1000:.0f} ms" for one in worst))
