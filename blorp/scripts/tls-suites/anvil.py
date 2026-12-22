"""anvil.py CLIENT OUT STRENGTH -- runs TLS-Anvil's client tests against CLIENT.

TLS-Anvil is the server, in a container. Before each handshake it asks for a URL here, which
starts CLIENT once. The ports are on loopback alone.
"""
import collections, http.server, itertools, json, pathlib, subprocess, sys, threading, time

IMAGE = "ghcr.io/tls-attacker/tlsanvil@sha256:7137ab5b38cde07c697b9950a55bb1361e367b67cb328a11f7581d6f9272042a"
CONTAINER = "blorp-tls-anvil"
SERVER_PORT, TRIGGER_PORT = 18443, 18090
PATIENCE_SECONDS = 60
# Its two tests never run, so a run of it is the scan of the client and no more.
SCAN_ALONE = "de.rub.nds.tlstest.suite.tests.both.configuration_options"

# The failures that README.md explains, each with the texts that it may say: the same test
# failing for another reason fails this run, as any other failure does.
EXPLAINED = {
    "KeyUpdate.respondsWithValidKeyUpdate": (
        # The client sent nothing, so it did not refuse the server's update either.
        "Expected: APPLICATION, KEY_UPDATE| Actual:  |",
        # The client's request, sealed before it read anything after the handshake, came
        # after the server's update: data under the old key, with no update of its own.
        "Expected: APPLICATION, KEY_UPDATE| Actual: APPLICATION |",
    ),
    "KeyUpdate.appDataUnderNewKeysSucceeds": ("Did not receive a KeyUpdate in response",),
    "ClientAuthentication.serverSendsCertificateRequestWithNonZeroPostHandshakeAuthInHandshake": (
        # With no retry, the client's change of cipher comes before its last flight.
        "received CHANGE_CIPHER_SPEC,CERTIFICATE,FINISHED,APPLICATION and socket is still open",
        # After a retry, it went before the second hello instead (RFC 8446 appendix D.4).
        "received CERTIFICATE,FINISHED,APPLICATION and socket is still open",
    ),
}
# How many tests this version of the suite has for what the client offers. Fewer means that
# some were switched off, which is no failure to the suite.
TESTS_THAT_APPLY = 115

client, out, strength = sys.argv[1], pathlib.Path(sys.argv[2]), sys.argv[3]
outcomes, numbers, running = [], itertools.count(1), []


def run_client(number):
    started = time.monotonic()
    try:
        run = subprocess.run([client, f"https://localhost:{SERVER_PORT}/"], capture_output=True, text=True,
            timeout=PATIENCE_SECONDS)
        broke, said = run.returncode != 0 or run.stderr != "", (run.stdout + run.stderr).strip()
    except subprocess.TimeoutExpired:
        broke, said = True, "hung"
    outcomes.append((number, broke, f"{number} {time.monotonic() - started:.3f} {said!r}"))


class Trigger(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        run = threading.Thread(target=run_client, args=(next(numbers),))
        running.append(run)
        run.start()
        self.send_response(200)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def log_message(self, *_):
        pass


def docker(*arguments):
    subprocess.run(["docker", "run", "--rm", "--platform", "linux/amd64", "-v", f"{out}:/output", *arguments],
        check=True, stdout=subprocess.DEVNULL)


def anvil(*options):
    docker("--name", CONTAINER, "-p", f"127.0.0.1:{SERVER_PORT}:8443", IMAGE, "-identifier", "blorp", "-strength", strength,
        "-parallelTests", "3", "-parallelHandshakes", "3", *options, "client", "-port", "8443", "-triggerScript",
        "curl", "--connect-timeout", "2", "-s", f"http://host.docker.internal:{TRIGGER_PORT}/")


def name(test):
    return test["TestClass"].split(".")[-1] + "." + test["TestMethod"]


def reasons(test):
    """What each case that did not pass strictly says, or the test itself when it has no cases."""
    cases = [case for case in test["TestCases"] if case["Result"] != "STRICTLY_SUCCEEDED"]
    said = [(case["Stacktrace"], case["AdditionalResultInformation"]) for case in cases] or [(test["FailedReason"], None)]
    return {f"{str(reason).splitlines()[0]} {more or ''}" for reason, more in said}


out.mkdir(parents=True, exist_ok=True)
trigger = http.server.ThreadingHTTPServer(("127.0.0.1", TRIGGER_PORT), Trigger)
threading.Thread(target=trigger.serve_forever, daemon=True).start()

# The scan is kept in OUT/cache, and the tests read it from there once it is corrected.
for cached in out.glob("cache/client_*"):
    cached.unlink()
anvil("-testPackage", SCAN_ALONE)
[scan] = out.glob("cache/client_*.ser")
here = pathlib.Path(__file__).resolve().parent
docker("-v", f"{here}:/here:ro", "--entrypoint", "java", IMAGE, "-cp", "/apps/TLS-Anvil.jar:/apps/lib/*",
    "/here/SplitRecords.java", f"/output/cache/{scan.name}")
before = set(out.glob("Results_*"))
anvil()
[results] = set(out.glob("Results_*")) - before
for run in running:
    run.join()

(out / "clients.log").write_text("\n".join(said for _, _, said in sorted(outcomes)) + "\n")
broken = [said for _, broke, said in outcomes if broke]
tests = [json.loads(path.read_text()) for path in results.glob("results/*/_testRun.json")]
counts = collections.Counter(test["Result"] for test in tests)
failed = sorted((name(test), reasons(test)) for test in tests if test["Result"] not in ("DISABLED", "STRICTLY_SUCCEEDED"))
unexplained = [test for test, said in failed
    if not all(any(text in reason for text in EXPLAINED.get(test, ())) for reason in said)]
applied = sum(counts.values()) - counts["DISABLED"]
off = collections.defaultdict(list)
for test in tests:
    about_1_2 = any("tls12" in part.lower() for part in (test["TestClass"], test["TestMethod"]))
    about_others = any(part in test["TestClass"] for part in (".dtls.", ".server.")) or "EndpointMode" in (test["DisabledReason"] or "")
    if test["Result"] == "DISABLED" and not about_1_2 and not about_others:
        off[test["DisabledReason"]].append(name(test))

print(f"{results}\n{sum(len(test['TestCases']) for test in tests)} cases, {len(outcomes)} handshakes, {len(broken)} broken clients")
print(dict(counts))
print("\nFailed, or passed in part:")
for test, said in failed:
    print(f"  {'UNEXPLAINED' if test in unexplained else 'explained'} {test}: {'; '.join(sorted(said))[:300]}")
print("\nNot run, of the tests that are not about TLS 1.2, DTLS or servers:")
for reason, names in sorted(off.items()):
    print(f"  {reason[:150]}\n    " + "\n    ".join(sorted(names)))
for said in broken[:10]:
    print("broken client:", said)

# Without one good handshake, every "must refuse" test would pass for the wrong reason.
shook = any(name(test) == "HappyFlow.happyFlow" and test["Result"] == "STRICTLY_SUCCEEDED" for test in tests)
if not shook:
    print("no good handshake, so no result means anything")
if applied < TESTS_THAT_APPLY:
    print(f"{applied} tests applied, fewer than {TESTS_THAT_APPLY}")
sys.exit(bool(broken or unexplained or not shook or applied < TESTS_THAT_APPLY))
