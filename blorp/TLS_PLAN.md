# TLS 1.3 in Blorp

Status: approved, 2026-12-15 (T1 to T5, each (a)). Stage 1 landed on 2026-12-16
("Results by landing"). A security review found a blocker, and the plan has its fix
and the others ("Review"). It replaces the version for macOS that HC1 (b) approved,
through Secure Transport, which was built and did not land. Stage 2, for Linux, landed
with it and has its own plan, [`CERTIFICATES_PLAN.md`](CERTIFICATES_PLAN.md). Stage 3 has
its own too, [`AES_AND_P256_PLAN.md`](AES_AND_P256_PLAN.md).

## Problem

`http.get` of an `https` URL gives `HttpsUnavailable`, and most of the web is
`https`. The version on hold uses Secure Transport, Apple's TLS library. A check
against the specifications on 2026-12-15 found faults inside that library, which
our code cannot repair:

- It stops at TLS 1.2. Apple deprecated it in 10.15.
- It accepts SHA-1 signatures in the key exchange (forbidden by RFC 9155), a
  missing or wrong `renegotiation_info` (RFC 9325, section 3.5), and an extension
  that the client did not ask for (RFC 5246, section 7.4.1.4).
- It offers no ALPN (RFC 9325, section 3.8).

Our tests had not looked for these, and we had run no public TLS test suite.

## Background

- **No third-party code,** linked or vendored, even where the system ships it
  (`LIBRARY_DOMAINS_PLAN.md`, LD3). Its option (d) is TLS in Blorp, "as Go wrote
  its own: cryptography that must run in constant time".
- **The client's interface does not change.** `HttpError` keeps the cases that the
  version on hold added: `CertificateRefused(CertificateFault)` and
  `HandshakeFailed`. One connection serves one request and one response.
- **A fetch needs only `Clock` and `Network`** (HC4).
- **The specifications:** RFC 8446 (TLS 1.3), 8439 (ChaCha20-Poly1305), 7748
  (X25519), 5869 (HKDF), 9325 (advice for TLS) and 9112 (HTTP/1.1). A bare section
  number is RFC 8446's.

## Proposed solution

Three stages. Each is useful alone, and only the first is designed here. Stages 2
and 3 get a brief and a review of their own.

1. **The protocol in Blorp, on macOS.** macOS still judges the server's
   certificate, and the signature that proves the server holds its key, through
   `SecTrust` and `SecKey`. These are current and not part of Secure Transport.
2. **Certificates in Blorp** ([`CERTIFICATES_PLAN.md`](CERTIFICATES_PLAN.md)): X.509,
   RSA and ECDSA verification and the system's roots. This brings Linux. macOS should
   probably keep asking `SecTrust`, which knows the certificates that a user or company
   added.
3. **AES-128-GCM and P-256 key exchange,** which RFC 8446, section 9.1, requires
   of every implementation.

### The protocol is a value

Bytes from the server go in. Bytes to send, a question or a finished session come
out. It reaches no network and no clock, so everything in it is `pure`:

```blorp
union Progress:
    -- Give `handshake` more of the server's bytes, after these are sent.
    Waiting(Handshake, Bytes)
    Judging(Unjudged, Claim)
    -- The session, after these bytes are sent.
    Agreed(Session, Bytes)
    -- Why, after this alert is sent, if any.
    Failed(Failure, Bytes)


-- Starts a session: the hello to send. An Entropy is three Bytes32 from the operating system: a secret, a random and
-- a session id. It is used once.
pure func begin(name: Option[String], entropy: Entropy) -> Progress


-- Reads the server's next bytes, as far as they go.
pure func given(handshake: Handshake, data: Bytes) -> Progress


-- Goes on once the platform has accepted the claim.
pure func judged(unjudged: Unjudged) -> Progress
```

- **A test plays any server by giving it bytes,** with no socket and no certificate.
- **No path goes round the check.** `Session` is private to create. It comes only
  from `Agreed`, which needs the server's Finished, which is read only after
  `judged` has taken the one value that `Judging` gave.

### What may come next is in the type

Each stage of the handshake has only what reading the next message needs. One
function decides, so no message can be skipped, repeated or taken early:

```blorp
union Stage:
    AwaitingHello(Sent)
    -- Whether the hello named the server.
    AwaitingExtensions(HandshakeKeys, Bool)
    -- Whether the server has asked for a certificate of the client's.
    AwaitingCertificate(HandshakeKeys, Bool)
    AwaitingProof(HandshakeKeys, Bool, List[Bytes])
    AwaitingFinished(HandshakeKeys, Bool)


private pure func take_hello(handshake: Handshake, sent: Sent, one: Message) -> Result[Progress, Alert]:
    _ ?= require(one.kind == SERVER_HELLO, UnexpectedMessage)
    answer ?= read_server_hello(one.body, sent.offer)
    -- Keys change here, and no message may reach across the change (section 5.1).
    _ ?= require(handshake.incoming.messages.remaining() == 0, UnexpectedMessage)

    match answer:
        Hello(theirs): agree(handshake, sent, one, theirs)
        Retry(cookie): retry(handshake, sent, one, cookie)


private pure func agree(handshake: Handshake, sent: Sent, one: Message, theirs: Bytes32) -> Result[Progress, Alert]:
    -- None for a share of small order, whose secret anyone knows (RFC 7748, section 6.1).
    shared ?= shared_secret(sent.secret, theirs).to_result(Alert.IllegalParameter)
    agreed = handshake_keys(shared, handshake.transcript + one.whole)
    next = moved(handshake, one, AwaitingExtensions(agreed, sent.offer.name.is_some()))
    Ok(Waiting({ next | incoming = { next.incoming | keys = Some(agreed.server) } }, EMPTY))
```

Each `require` names the alert that the server is owed. A key is a `Bytes32`, which
is always 32 bytes and compares in constant time, and an iv has a type of its own, so
the two cannot change places.

### No nonce can be used twice

Two records sealed under one key and nonce let anyone forge more. Blorp copies
values, so an old copy of a session's keys could seal again. So the sending keys
never leave one function of `network/_tls.brp`, and a caller gets none to copy:

```blorp
-- Shakes hands, has the platform judge the server, sends the whole of `request`, and runs `body` with what the
-- server has sent so far. Then it sends the last message: the alert that `body` failed with, or the closing one
-- that a client owes (RFC 9112, section 9.8).
func with_answer(
    connection: Connection,
    host: String,
    request: Bytes,
    deadline: Duration,
    body: scoped (Incoming) -> Result[t, TlsError]
) -> Result[t, TlsError]:
    session ?= shake_hands(connection, host, deadline)
    keys ?= send_request(session, connection, request, deadline)
    outcome = body(session.incoming)

    last = match outcome:
        Err(TlsError.ServerBroke(alert)): sealed_alert(keys, alert)
        Err(TlsError.Closed): from_list([])
        _: farewell(keys)

    send_last(connection, last, deadline)
    outcome


-- The server's next data. It sends nothing: `with_answer` sends the alert of a `ServerBroke`.
func receive(
    incoming: Incoming,
    connection: Connection,
    timeout: Duration
) -> Result[(Incoming, Received), TlsError]
```

- **`Incoming` has only the keys that open,** so using an old copy is harmless.
- **`shake_hands` draws the randomness itself.** The same randomness twice would
  repeat a whole session.
- **A server may answer before it has read the whole request,** such as with a 413,
  and close. So `body` runs even when the request was cut off.

The receive loops in `network/_reading.brp` carry their source's state, which is
`Void` for plain TCP. A trial of this shape compiles and runs for both:

```blorp
func receive_until_read(
    receive: scoped (s, Duration) -> Result[(s, Received), e],
    source: s,
    received: Bytes,
    start: Int,
    deadline: Duration,
    step: pure (Bytes, Int, Int) -> ReadOutcome[t, f]
) -> Result[(s, Reading[t, f]), e]
```

### Judging the server, in stage 1

One native takes the chain, the host, the signature's scheme, the signature and
the signed content. It answers with nothing or a fault. It keeps the rules that
the review of the version on hold settled:

- It makes the trust from the chain with `SecTrustCreateWithCertificates`, under
  `SecPolicyCreateSSL(true, name)`. A host that cannot be a name is refused, since
  a null name checks none.
- It never fetches. A chain with a missing intermediate is `Untrusted`.
- It runs on a detached thread, which its waiter can leave at the deadline or a
  cancel.
- **New:** it verifies the server's signature with `SecKeyVerifySignature`, by the
  key of the trust that it judged. It first compares the key's type and size with
  the scheme, since `SecKeyIsAlgorithmSupported` accepts a P-384 key for P-256.
- **New:** a certificate whose key usage leaves out `digitalSignature` is refused
  (section 4.4.2.2). `SecTrust` accepts one. `SecCertificateCopyValues`
  gives the usage, and 0 when there is none. It also gives 0 for a usage that allows
  nothing and is not critical, so that one passes. RFC 5280 forbids it; stage 2's own
  reader refuses it.

Each refusal owes the alert that section 6.2 names, and a bad signature owes
`decrypt_error`.

### What the client offers

TLS 1.3 only, with ChaCha20-Poly1305, SHA-256 and X25519, and `http/1.1` by ALPN.
A server may sign with ECDSA (P-256, P-384) or RSA-PSS. RSA PKCS #1 is offered for
certificates only.

- **Not offered:** resumption, early data (an attacker can send it again), client
  certificates (a request for one gets the empty answer) and stapled status.
- **After the handshake** a ticket is passed over, and a `KeyUpdate` changes the
  server's keys. It needs no answer, since the request is already sent (section
  4.6.3).
- **Bounds:** 128 KiB for the server's whole handshake, 16 KiB for a message among
  the data, and the deadline of the call for everything else. The work is linear in
  the bytes, since no deadline can interrupt it.
- **Randomness** comes through an internal native that needs only `Network`, so HC4
  holds. `random_seed` would need `Random`.

### Constant time

ChaCha20 and X25519 are written with no branch and no index that depends on a
secret. Every comparison with a secret looks at every byte. The C compiler makes
no promise, so this is tested on the compiled program.

The check builds the emitted C with clang's coverage hooks
(`trace-pc-guard,trace-loads,trace-stores,trace-div,trace-gep`). It hashes every
block entered, address touched, index and divisor, and compares 64 secrets, which
lets a leak of one bit pass once in 2^63 runs. A fixed arena gives the program its
memory, so one secret always gives one hash. GCC has hooks for blocks alone.

It found a leak that MemorySanitizer had missed: **at `-O0`, which `blorp run` uses,
X25519 gave 600 hashes for 600 secrets.** The cause is in the runtime, where the
conversion after each signed operation branches on the sign
(`src/common/codegen/emit/emit.brp:4920`):

```c
int64_t blorp_int_signed(uint64_t value){return value<=INT64_MAX?(int64_t)value:-INT64_C(1)-(int64_t)(UINT64_MAX-value);}
```

`int64_t` is two's complement by definition, so copying the bits is exact, and it
needs no branch. `blorp_int_add` and `blorp_int32_wrap` have the same form and the
same fix:

```c
int64_t blorp_int_signed(uint64_t bits){union{uint64_t bits;int64_t value;}same={.bits=bits};return same.value;}
```

With them changed, the ciphers, the key schedule and the comparisons each gave one
hash at `-O0` and `-O2`. Both levels are needed: one leak that the review planted
showed only at `-O2`.

## Evidence

A trial of the whole client, 2026-12-15, macOS arm64. It is on the local branch
`claude/tls-trial`, which never lands.

| Check | Result |
| --- | --- |
| RFC 8439's and 7748's vectors, with the 1,000-round X25519 | match |
| 29 well-known sites | 28 handshakes; `nginx.org` has no TLS 1.3 |
| `openssl s_server`: a retry with a cookie, a certificate request, 20 tickets, padding, 512-byte records | page fetched in each |
| the same, with AES only, P-256 only, or `h2` only | refused by the server, as expected |
| a recorded handshake of 734 bytes, whole and one byte at a time | agreed |
| the same, cut at each length | waits for more |
| the same, with two bits of each byte changed in turn (1,468 runs) | 1,456 alerts, 4 wait for more, 8 agreed |
| the reviewer's own server, in Python: 171 hand-written cases and 20,900 damaged sessions | right, after the fixes |
| X25519 and Poly1305 against Python's integers, about 180,000 inputs at their edges | match |
| `SecTrust` and `SecKey` on 10 sites' chains | 9 trusted, 1 expired; a changed signature always refused |
| ASan, UBSan and the strict leak check | clean, on a fetch and on a refusal |

- **The 8 changes let through** are in the old version field of the two records
  that are not encrypted. Section 5.1 says to ignore it.
- **Four sites send no closing message.** Their replies are framed, so they are whole.
- **Speed:** 4 to 11 µs a KiB at `-O2`, on a busy machine, and 0.2 ms (5 MB a
  second) at `-O0`. A key exchange takes under 0.1 ms and 1.8 ms.
- **Size:** the ciphers are 976 formatted lines, the protocol 1,564 and `_tls.brp`
  235, without certificates.

## Test suites

Our own tests would repeat our own misreadings, so other people's judge each stage:

| Suite | What it judges | Stage |
| --- | --- | --- |
| RFC 8439, 7748 and 5869 vectors | the ciphers and key derivation | 1 |
| RFC 8448's recorded sessions | the key schedule; their records need AES | 1, then 3 |
| Wycheproof | edge cases of each cipher: low-order points, carries, altered tags | 1, 2, 3 |
| TLS-Anvil | RFC 8446's rules for a client, from a hostile server | 1 |
| BoringSSL's runner | broken handshakes of every kind; needs a small adapter program | 3 |
| x509-limbo, with BetterTLS | certificate chains, names and constraints | 2 |
| NIST's path validation suite | the same, from before the web's rules | 2 |

- **They run from a pinned download outside the repository,** by hand and before a
  release, not in `make test`. `scripts/tls-suites/README.md` lists each test that does
  not apply or fails, with its reason. An unexplained failure blocks the landing.
- **They run on a small program whose judge trusts the suite's own server.** The real
  judge would refuse every case, and each "must refuse" test would pass for the
  wrong reason.

## Scope and non-goals

**In scope:** `standard_library/_bytes32.brp`, `_chacha20_poly1305.brp` and
`_x25519.brp`;
`network/_tls_messages.brp`, `_tls_records.brp`, `_tls_handshake.brp`, `_tls.brp`
and `_reading.brp`; `http_client.brp`; the judging native and its thread in
`src/common/codegen/runtime/tls.brp`; the integer conversion in `emit.brp`.

**Taken from `claude/https-macos`:** the thread and its rules, `CertificateFault`
and its messages, the link flags, the redirect rules, the test servers and the
certificates made for tests.

**Not here:** Linux (stage 2), AES and P-256 (stage 3), TLS for servers, TLS 1.2,
HTTP/2, resumption, pinning, and ciphers for programs to use.

## Risks and unknowns

- **A mistake here is a security hole, and is silent.** The answers are the pure
  protocol, the public suites, a security review of each landing, and a README that
  says the code has had no outside audit.
- **Constant time is tested, not proved.** The check sees neither the compiler's last
  steps nor how long one instruction takes. A new compiler can bring back a branch,
  so it stays in `make test` on hosts with clang.
- **Secrets are not wiped.** Values are copied and freed, and no language feature
  clears them. Sessions are short and no key outlives one.
- **Sites without TLS 1.3 fail,** 1 of the 29. The message says so.
- **A server may lack what stage 1 offers** (T3).
- **A site may show its certificate's public logging only in the handshake,** which
  the client does not ask for. macOS may refuse it. None of the 10 chains did this.
- **Sealing runs on the carrier.** Other fibers wait while it seals a 64 KiB slice:
  under 1 ms at `-O2` and about 13 ms at `-O0`.

## Testing

- **No program can import an internal module,** so a suite compiles its cases as part
  of a copy of the library.
- **The pure protocol,** with a server written as values. Every message out of order, twice, missing, split across records, joined
  with the next, empty, and one byte short or long. Every extension that is
  unasked, repeated or in the wrong message. Each expects its alert by name.
- **The same code builds both sides there,** so a mistake could cancel itself out.
  The recorded OpenSSL handshake and RFC 8448's secrets settle that.
- **The judging native,** in the C suite that the version on hold has, changed to
  give it a chain. Each key type against each scheme, each key usage, and a
  signature by the wrong key, over other content, and cut short.
- **Work:** as much as a server may send, in the smallest records, extensions,
  certificates, tickets and arrivals. Work that grows with the square of the bytes
  runs into the suite's time limit. Earlier drafts took 0.8 and 9 seconds.
- **End to end,** the `https` suite of the version on hold, against a TLS 1.3 peer.
- **Bites,** each of which must fail a named test: skip the judging; give the policy
  no name; skip the signature; skip the key's curve; skip the key usage; take
  Finished without comparing it; ignore an all-zero secret; leave the record number
  at 0; leave out the alert; treat a close without its message as an end;
  start the timeout again at each arrival; branch on a bit of the key; look up a
  table by a byte of the key; stop a comparison early.

## Acceptance criteria for stage 1

- [x] The suites above pass, under ASan, with `BLORP_LEAK_CHECK=strict`, and every
  bite fails, but for those that "Results by landing" explains.
- [x] The constant-time check gives one hash for 64 secrets at `-O0` and `-O2`, and
  catches each plant at both.
- [x] Wycheproof's vectors for ChaCha20-Poly1305, X25519, HKDF and HMAC pass.
- [x] TLS-Anvil's good handshakes succeed, and its client tests for TLS 1.3 pass. A
  failure may stand only where the plan leaves the feature out or the RFC allows
  the behaviour, and Keith accepts each. Keith accepted the six on 2026-12-16.
- [x] By hand: at least 26 of the 29 sites fetch. `nginx.org` has no TLS 1.3,
  `info.cern.ch` is `Expired`, and `neverssl.com` replies only sometimes.
- [x] An expired or early certificate, one for another host, one from an unknown or
  missing issuer and one whose key may not sign each gives its own
  `CertificateFault`.
- [x] A program that does not fetch emits the same C as before, except for the three
  integer helpers. `self-compile-cost --stage2` shows no rise from them.
- [x] Production lines: at most +3,850, without the README. It was +3,600, an estimate
  from the trial. The coordinator raised it on 2026-12-15, once all of it compiled, at
  3,781: the ciphers 1,104, the protocol 1,627, `_tls.brp` 426, the judging and its
  thread 296, and the wiring 328. The protocol grew by 106 for its review's findings,
  and `_tls.brp` by 191 for its errors, the alert of each refusal and its comments.
- [x] The README says what the client offers, on which systems, and that it has had no
  outside audit.

## Decisions

Keith approved each recommendation on 2026-12-15.

**T1. Build stage 1 and drop the version on hold.** (a) Yes. (b) Work around the
library's faults and land it first. That brings demos sooner, but it leaves the
faults that only Apple can repair. **Recommended: (a).**

**T2. Who judges certificates in stage 1.** (a) macOS, so Linux stays
`HttpsUnavailable` until stage 2. (b) Blorp at once, so both platforms start
together, later. **Recommended: (a).** A mistake in checking certificates is the
hardest to see, and it deserves its own plan.

**T3. Start without the mandatory cipher and curve.** (a) Yes, and say so in the
README until stage 3. (b) Do stage 3 first. **Recommended: (a).** Every TLS 1.3
site tried accepts what stage 1 offers, and AES without tables is slow.

**T4. TLS 1.3 only.** (a) Yes. (b) Add 1.2, which needs a second handshake, key
schedule and record format. **Recommended: (a).**

**T5. Use the public suites from outside the repository.** (a) Download them,
pinned, when a stage needs them; each download is asked for then. TLS-Anvil's
image is 352 MB and for amd64 only. (b) Only our own tests. **Recommended: (a).**

## Results by landing

1. **Integer conversion.** `self-compile-cost dd0b715c4 8892b2bbe --rounds 3
   --stage2`, M4: allocations unchanged, stage-2 retired instructions -0.012% and
   the seed's +0.086%, and stage 2's own C identical.
2. **Ciphers.** 1,104 lines. One way for 64 secrets at both levels with Apple Clang,
   and with Clang 21 and GCC 15.2 on arm64 and amd64 Linux. Of 51 breakages, 49 fail
   a vector and 2 cannot change a result.
3. **Protocol.** 1,627 lines. Of 148 breakages, 147 fail a named check and 1 only
   costs time. Its review found no way to `Agreed` without `judged`, and six faults,
   now fixed: among them, a hello full of extensions of chosen kinds took 11 s at
   `-O0`, so a message may have 64.
4. **Judging and the client.** 1,064 lines, so 3,795 in all.
   - Of 61 breakages of the judging, 58 fail a named check, and macOS refuses the other 3
     by itself. Of 40 of the client's module, 38 fail one; the others need a revoked
     certificate and a platform without TLS.
   - The judging's suite found that a certificate with no key usage was refused.
   - 26 of the 29 sites fetch, and the other three fail as expected.
   - `self-compile-cost bab6de2e9 5777a91c1 --rounds 3 --stage2`, M4: allocations
     unchanged, stage-2 retired instructions -0.054%, the seed's +0.048%, the same C.
   - The public suites (`scripts/tls-suites/README.md`): all 1,094 of Wycheproof's vectors
     that apply, and 97 of TLS-Anvil's 103 tests. Two want stage 3, two want an answer
     that the RFC does not, and two are the suite's faults.
   - A small fetching program: 1.18 to 2.20 MB of C, `blorp compile` 0.06 to 0.11 s,
     `cc -O2` 0.90 to 1.77 s, and the program 278 to 468 KB.

## Release strategy

Each landing is reviewed for soundness, and waits for Keith's word.

| # | Landing | Why here |
| --- | --- | --- |
| 1 | Integer conversion without a branch | a runtime change that is right by itself |
| 2 | ChaCha20-Poly1305 and X25519, with the vectors and the constant-time check | judged alone |
| 3 | The pure protocol, with its tests | nothing uses it yet |
| 4 | Judging, `_tls.brp` and the client; TLS-Anvil | `https` works on macOS |

Until landing 4, `https` stays `HttpsUnavailable`, so each can be backed out alone.

## Review

Security, twice on 2026-12-15, with its own server and attacks: 1 blocker and 10
should-fixes, all taken.
- **The blocker:** an old copy of a session could seal a second record under one
  nonce, and the review forged a record with it. The first fix still failed across
  two connections, so `with_answer` now keeps the keys. The reviews of landings 3
  and 4 found no way round it.
- **The rest:** quadratic work, twice; a retry's cookie that overflowed a record; key
  usage and curves that macOS does not compare; a TLS-Anvil run that could not fail;
  gaps in the constant-time check; and an early answer that was lost.
- **Landing 4's review,** with its own breakages and 4,500 exits during a judging, found
  no blocker: no way past the judge, no key and number used twice, no fault in the thread.
  Its one should-fix was the empty key usage ("Judging the server, in stage 1").
- **Not checked:** revoked certificates, and other versions of macOS.

## Handback

As `HTTP_CLIENT_PLAN.md`'s. Stop and ask if a suite's failure has no clear reading
in the RFC, if a check cannot be written without a branch on a secret, if a session
can be made without `judged`, or if the line ceiling is passed.
