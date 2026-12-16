"""wycheproof.py PROGRAM VECTORS -- gives PROGRAM every vector of the four files in the folder
VECTORS and judges its answers. Run with python3 -I, since the vectors are downloaded."""
import collections, json, pathlib, subprocess, sys

program, vectors = sys.argv[1], pathlib.Path(sys.argv[2])
NONCE_BYTES, TAG_BITS = 12, 256
lines, judges, skipped = [], {}, collections.Counter()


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


for _, test, good in tests("chacha20_poly1305"):
    if len(test["iv"]) != 2 * NONCE_BYTES:
        assert test["result"] == "invalid" and "InvalidNonceSize" in test["flags"]
        skipped["a nonce that the library's type cannot hold"] += 1
        continue
    sealed = test["ct"] + test["tag"]
    opened = f"some:{test['msg']}" if good else "none"
    ask("aead", test,
        lambda given, sealed=sealed, good=good, opened=opened: (given[0] == sealed) == good and given[1:] == [opened],
        test["key"], test["iv"], test["aad"], test["msg"], sealed)

for _, test, _ in tests("x25519"):
    # RFC 8446, section 7.4.2: a share that gives zeros is refused.
    zeros = set(test["shared"]) == {"0"}
    ask("x25519", test, exactly("none" if zeros else f"some:{test['shared']}"), test["private"], test["public"])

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
for line in wrong[:20]:
    print("wrong:", line)
if judges or run.returncode or run.stderr:
    print(f"unanswered: {len(judges)}; exit {run.returncode}; {run.stderr[-600:]}")
sys.exit(bool(wrong or judges or run.returncode or run.stderr))
