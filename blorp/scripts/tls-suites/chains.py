"""chains.py PROGRAM limbo FILE, or chains.py PROGRAM nist FOLDER -- gives PROGRAM every chain of
x509-limbo's FILE, or of NIST's suite in FOLDER, and compares its answers. Each difference must
be in SUITE_differences.txt here, under its reason, and each that is there must still be one.
Run with python3 -I, since the suites are downloaded."""
import base64, collections, datetime, json, pathlib, sys

HERE = pathlib.Path(__file__).parent
sys.path.insert(0, str(HERE))
from judge import differing

program, suite, source = sys.argv[1], sys.argv[2], pathlib.Path(sys.argv[3])
# For the cases that mean now. Both suites' certificates outlast it, but a later day would end
# NIST's.
TODAY = int(datetime.datetime(2026, 12, 16, tzinfo=datetime.timezone.utc).timestamp())
# The host of a case that names none. The library looks for the name last, so one that is
# refused for its name alone has a good chain.
NO_HOST = "no-host.test"
# What NIST's other sections need: revocation (4, 14 and 15) and policies (8 to 12).
NIST_SECTIONS = {"1", "2", "3", "5", "6", "7", "13", "16"}

lines, names, good, good_answers, skipped = [], {}, {}, {}, collections.Counter()


def known(der):
    """The name of a certificate, which a line gives once."""
    if der not in names:
        names[der] = f"c{len(names)}"
        lines.append(f"let {names[der]} - 0:0:{der.hex()}")
    return names[der]


def ask(note, is_good, seconds, roots, chain, host=NO_HOST):
    # With an answer of ? that none is, PROGRAM gives back each answer.
    roots, chain = ",".join(map(known, roots)), ",".join(map(known, chain))
    assert not set(" ,\n") & set(host + note), note
    lines.append(f"claim ? {host} {seconds} {roots} {chain} - {note}")
    good[note] = is_good
    good_answers[note] = {"accepted", "wrong-name"} if host == NO_HOST else {"accepted"}


def to_der(pem):
    return base64.b64decode("".join(line for line in pem.splitlines() if not line.startswith("-----")))


def limbo():
    for case in json.loads(source.read_text())["testcases"]:
        if case["validation_kind"] != "SERVER":
            skipped["of a client's certificate"] += 1
        else:
            when, name = case["validation_time"], case["expected_peer_name"]
            ask(case["id"], case["expected_result"] == "SUCCESS",
                int(datetime.datetime.fromisoformat(when).timestamp()) if when else TODAY,
                map(to_der, case["trusted_certs"]), map(to_der, [case["peer_certificate"], *case["untrusted_intermediates"]]),
                name["value"] if name else NO_HOST)


def nist():
    for case in json.loads((source / "vectors.json").read_text()):
        number, *words = case["Name"].split(" ")
        if number.split(".")[1] not in NIST_SECTIONS:
            skipped["of revocation or policies"] += 1
        else:
            root, *rest = [(source / "certs" / name).read_bytes() for name in case["CertPath"]]
            ask("_".join([number, *words]), case["ShouldValidate"], TODAY, [root], reversed(rest))


{"limbo": limbo, "nist": nist}[suite]()
given = dict(note.rsplit(" ", 1) for note in differing(program, "claims", lines, len(good)))
assert given.keys() == good.keys()
differences = {note for note in good if good[note] != (given[note] in good_answers[note])}
explained = {line for line in (HERE / f"{suite}_differences.txt").read_text().splitlines() if line and not line.startswith("#")}

laxer = sum(not good[note] for note in differences)
print(f"{len(good) - len(differences)} of {len(good)} agree: {sum(good.values())} good chains and {len(good) - sum(good.values())} bad; "
    f"{laxer} bad ones accepted, {len(differences) - laxer} good ones refused; left out: {dict(skipped)}")
for note in sorted(differences - explained):
    print(f"not explained: {note}, which is {'good' if good[note] else 'bad'}: {given[note]}")
for note in sorted(explained - differences):
    print(f"explained, but no longer different: {note}")
sys.exit(differences != explained)
