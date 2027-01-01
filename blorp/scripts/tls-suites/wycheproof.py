"""wycheproof.py PROGRAM VECTORS -- gives PROGRAM every vector of the six files in the folder
VECTORS and judges its answers. Run with python3 -I, since the vectors are downloaded."""
import collections, json, pathlib, subprocess, sys

program, vectors = sys.argv[1], pathlib.Path(sys.argv[2])
NONCE_BYTES, TAG_BITS = 12, 256
# What TLS_AES_128_GCM_SHA256 takes (RFC 5116, section 5.1), and why a vector with
# another size does not apply. A vector is counted under the first that it misses.
AES_GCM_SIZES = [("key", 16, "an AES key of another size"),
                 ("iv", NONCE_BYTES, "an AES-GCM nonce of another size"),
                 ("tag", 16, "an AES-GCM tag of another size")]
SCALAR_BYTES = 32
lines, judges, skipped, acceptable = [], {}, collections.Counter(), collections.Counter()


def tests(name):
    for group in json.loads((vectors / f"{name}_test.json").read_text())["testGroups"]:
        for test in group["tests"]:
            yield group, test, test["result"] == "valid"


def ask(kind, test, judge, *fields, count=None):
    """Adds a line for PROGRAM, whose fields are hex, and what its answer must satisfy."""
    for field in fields:
        bytes.fromhex(field)
    tail = [] if count is None else [str(count)]
    lines.append(",".join([kind, str(test["tcId"]), *fields, *tail]))
    judges[kind, test["tcId"]] = judge


def exactly(*answer):
    return lambda given: given == list(answer)


def aead(kind, test, good):
    """Asks PROGRAM to seal the plain bytes and open the sealed ones: a valid vector seals
    to its bytes and opens to its plain ones, and an invalid one does neither."""
    sealed = test["ct"] + test["tag"]
    opened = f"some:{test['msg']}" if good else "none"
    ask(kind, test,
        lambda given, sealed=sealed, good=good, opened=opened: (given[0] == sealed) == good and given[1:] == [opened],
        test["key"], test["iv"], test["aad"], test["msg"], sealed)


for _, test, good in tests("chacha20_poly1305"):
    if len(test["iv"]) != 2 * NONCE_BYTES:
        assert test["result"] == "invalid" and "InvalidNonceSize" in test["flags"]
        skipped["a nonce that the library's type cannot hold"] += 1
        continue
    aead("chacha20_poly1305", test, good)

for _, test, good in tests("aes_gcm"):
    unfit = next((reason for field, size, reason in AES_GCM_SIZES if len(test[field]) != 2 * size), None)
    if unfit:
        skipped[unfit] += 1
        continue
    aead("aes_gcm", test, good)

for _, test, _ in tests("x25519"):
    # RFC 8446, section 7.4.2: a share that gives zeros is refused.
    zeros = set(test["shared"]) == {"0"}
    ask("x25519", test, exactly("none" if zeros else f"some:{test['shared']}"), test["private"], test["public"])

for _, test, good in tests("ecdh_secp256r1_ecpoint"):
    # What TLS 1.3 cannot send: a compressed point (RFC 8446, section 4.2.8.2), and an empty
    # share, which a key_share cannot hold (section 4.2.8).
    if len(test["public"]) == 2 * (1 + SCALAR_BYTES) and test["public"][:2] in ("02", "03"):
        skipped["a compressed P-256 point"] += 1
        continue
    if not test["public"]:
        skipped["an empty P-256 share"] += 1
        continue
    # Wycheproof writes a private key as DER writes a number: a 0 before a top bit of 1, and
    # no leading zeros. TLS's is 32 bytes.
    private = test["private"].rjust(2 * SCALAR_BYTES, "0")
    assert len(private) == 2 * SCALAR_BYTES or (len(private) == 2 * SCALAR_BYTES + 2 and private[:2] == "00"), test["tcId"]
    private = private[-2 * SCALAR_BYTES:]
    # The pinned file's one acceptable vector is a compressed point, skipped above; this
    # judges any that another version of the file adds.
    if test["result"] == "acceptable":
        def counted(given, test=test):
            acceptable[" ".join(test["flags"]) + (": refused" if given == ["none"] else ": accepted")] += 1
            return given == ["none"] or given == [f"some:{test['shared']}"]
        ask("ecdh_p256", test, counted, private, test["public"])
    else:
        ask("ecdh_p256", test, exactly(f"some:{test['shared']}" if good else "none"), private, test["public"])

for _, test, good in tests("hkdf_sha256"):
    ask("hkdf", test, exactly(test["okm"] if good else "refused"), test["salt"], test["ikm"], test["info"], count=test["size"])

for group, test, good in tests("hmac_sha256"):
    # The library takes whole tags alone, so a shorter one is refused even when it is right.
    verdict = "accepted" if good and group["tagSize"] == TAG_BITS else "refused"
    ask("hmac", test,
        lambda given, test=test, good=good, verdict=verdict: given[0].startswith(test["tag"]) == good and given[1:] == [verdict],
        test["key"], test["msg"], test["tag"])

run = subprocess.run([program], input="\n".join(lines) + "\n", capture_output=True, text=True, timeout=600)
passed, wrong = collections.Counter(), []
for line in run.stdout.splitlines():
    kind, number, *given = line.split(" ")
    # Each is judged once, so a second answer to one is an error.
    if judges.pop((kind, int(number)))(given):
        passed[kind] += 1
    else:
        wrong.append(line[:200])

print(f"passed {sum(passed.values())} of {len(lines)}: {dict(passed)}; not applicable: {dict(skipped)}")
if acceptable:
    print(f"acceptable, by their flags: {dict(acceptable)}")
for line in wrong[:20]:
    print("wrong:", line)
if judges or run.returncode or run.stderr:
    print(f"unanswered: {len(judges)}; exit {run.returncode}; {run.stderr[-600:]}")
sys.exit(bool(wrong or judges or run.returncode or run.stderr))
