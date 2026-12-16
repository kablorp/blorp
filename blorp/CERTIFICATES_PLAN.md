# Certificates in Blorp

Status: approved, 2026-12-15, with C1 to C4 each (a). It landed on 2026-12-16
("Results"). This is stage 2 of [`TLS_PLAN.md`](TLS_PLAN.md), and it brings
`https` to Linux.

## Problem

Stage 1 asks macOS whether a server is who it says. Linux has no such service, and
Blorp allows no third-party code, so `http.get` of an `https` URL there still gives
`HttpsUnavailable`. Blorp has to judge certificates itself.

A mistake here is silent, since a forged server looks like a good one.

## Background

- **The judge is a separate step.** Stage 1's protocol stops at `Judging(Unjudged,
  Claim)` and goes on only through `judged`.
- **The library lacks** SHA-384, SHA-512, integers of more than 64 bits, and a
  clock that tells the date.
- **The specifications:** RFC 5280 (certificates), 9525 (names), 8017 (RSA), 8446
  (TLS 1.3), FIPS 186-5 (ECDSA), FIPS 180-4 (SHA-2), and the CA/Browser Forum's
  Baseline Requirements. A bare section number is RFC 5280's.

## Proposed solution

### The judge is one pure function

```blorp
-- Why a server is not who a client asked for. When several hold, it is the first of these.
fixed union Refusal:
    -- The server's certificate cannot be read, or is not for a web server.
    Unusable
    -- No way leads from it to a root.
    Untrusted
    -- Every way that does is out of date.
    Expired
    WrongName
    -- The handshake's signature is not by the certificate's key.
    Forged


-- Whether the server is `host`, or why not. Ok alone means yes, so a slip in a caller
-- refuses.
pure func judge_claim(
    claim: Claim,
    host: Host,
    roots: List[Root],
    now: Instant
) -> Result[Void, Refusal]
```

`Claim` is stage 1's: the chain as DER, and the proof that the server signed.

A test gives it any chain, root and date. `Forged` becomes `HandshakeFailed`, with the
alert `decrypt_error`.

**Constant time is not needed.** Every input is public: the certificates, roots, date,
host (which the hello shows) and a hash of the handshake's messages, with no secret in
it.

### Reading

The reader takes strict DER, and only what judging needs:

```blorp
-- The element at `at`, which must end by `limit`. `limit` is at most the data's length.
private pure func element_at(data: Bytes, at: Int, limit: Int) -> Option[Element]:
    tag = byte_at(data, at)
    first = byte_at(data, at + 1)

    sized = if first < LONG_LENGTH:
        Some((first, at + 2))
    else:
        long_length(data, at + 2, first - LONG_LENGTH)

    lengths ?= sized
    (length, content) = lengths

    if (
        (tag.bit_and(HIGH_TAG) == HIGH_TAG)
            .or(content > limit)
            .or(length > limit - content)
    ):
        None
    else:
        Some({ tag = tag, start = at, content = content, end = content + length })
```

| Refused | |
| --- | --- |
| DER | a length that is indefinite, too long or past the end; bytes left over; a tag of two bytes; a number, Boolean or identifier not in its one form |
| Certificate | any version but 3; two different signature algorithms; a date in neither of section 4.1.2.5's forms; an unknown field |
| Extensions | a critical one that is not read; one that comes twice; an empty list; more than 64; a path length or name constraints without an authority; a constraint that cannot be read for certain ("Names") |
| Key | RSA under 2,048 or over 8,192 bits, or with an exponent that is even, under 3 or over 65,537; a point off its curve; any other kind |

- **In the server's own certificate** each of these is `Unusable`. **Any other** such
  certificate is passed over as if it was not sent.
- **Five extensions are read:** names, basic constraints, key usage, extended key
  usage and name constraints.
- **Three rules had to bend,** because roots in use break them. Of 128 on this Mac, two
  write needless zero bits in their key usage, and one starts its constraints with a
  dot. Of the 121 in Mozilla's bundle of September 2026, one writes years before 2050 in
  four digits. A negative serial number is read too, as the RFC asks.
- **A false that DER leaves out is read as if it was left out.** Go and OpenSSL take it
  too, and it says the same as nothing.

### Signatures

| | In | Out |
| --- | --- | --- |
| In certificates | ECDSA on P-256 and P-384, RSA PKCS #1 and RSA-PSS, with SHA-256, 384 or 512 | SHA-1 and Ed25519 (Baseline Requirements, 7.1.3), P-521, RSA-PSS keys |
| In the handshake | the five that stage 1's hello offers; PKCS #1 is refused | |

A root's signature on itself is not checked, so an old root signed with SHA-1 still
works. The PKCS #1 block is built again and compared whole, since verifiers that read
it in parts have let forgeries through:

```blorp
pure func signed_by_pkcs1(key: RsaKey, hash: Hash, digest: Bytes, signature: Bytes) -> Option[Void]:
    block ?= opened(key, signature)
    ending = from_list([0]) + digest_prefix(hash) + digest
    filler: UInt8 = 0xFF

    require(
        (
            block
            == from_list([0, 1]) + from_list(repeat(filler, block.length() - ending.length() - 2)) + ending
        )
    )
```

Large numbers are lists of 30-bit limbs with Montgomery's product. The curves are
constants, for which the compiler learned to compute bit operations in them.

### The way to a root

Names say only where to look, and a signature decides. The search climbs from the
server's certificate through those it sent, in any order, until an issuer's name is a
root's. Each whole way is then checked in this order:

1. Each issuer is an authority, may sign certificates for servers, and has no more
   authorities below it than its path length allows (section 6.1.4).
2. The signatures, **from the root down**, so no key is used before a trusted key has
   signed for it.
3. Name constraints, of every issuer on every certificate below.
4. Dates, the root's included.

When a way fails the next is tried, which cross-signed roots need. A server's
certificate that is itself in the bundle needs no issuer.

**The server chooses the chain, and no deadline can interrupt pure code.** So the work
is bounded by its cost, and running out is `Untrusted`:

```blorp
-- How much a server can make the search do. Real servers send 1 to 5 certificates, with 1 or 2 authorities between
-- theirs and the root.
private MOST_CERTIFICATES: Int = 16
private MOST_AUTHORITIES: Int = 6
private MOST_CLIMBS: Int = 64
-- A use of a key is one step, and so is each whole BYTES_IN_A_STEP that the signature covers.
private MOST_SIGNATURE_STEPS: Int = 12
private BYTES_IN_A_STEP: Int = 16_384
-- One name against one constraint.
private MOST_NAME_CHECKS: Int = 20_000
```

### Names

- **A host matches a DNS name byte for byte,** in lowercase and without a last dot. A
  wildcard is a whole first label and stands for exactly one. An address matches only
  an address. The common name is never read.
- **A host that is not a plain name matches nothing,** nor does one that ends in a
  number and is no address, such as `192.0.519`.
- **A constraint covers a name and those below it.** A name of a kind that is not
  read, such as a mail address, is refused when a constraint speaks of its kind.
- **An exclusion that is misread lets in what it excludes.** So a certificate is
  refused if a constraint's base is not a plain DNS name, an address with its mask, a
  comparable directory name, or of another known kind, whose inside is not read.
- **Directory names** are compared as section 7.1 asks, without case, extra spaces or
  the kind of string, but only in ASCII. Any other part of a subject counts as
  excluded, and never as permitted.
- **Issuers are compared byte for byte,** as Go does. That is safe for issuers alone: a
  difference can lose a way to a root, and never make one.

```blorp
-- Whether a name that `name` stands for may be in the constraint. `*.good.test` stands for `a.good.test`, an excluded
-- `.a.good.test` may mean `a.good.test` too, and a part of a name that cannot be compared may be any.
private pure func is_touched(name: GeneralName, base: GeneralName) -> Bool:
    match (name, base):
        (DnsName(one), DnsName(limit)):
            top = without_first_dot(limit)
            is_below(one, top).or(is_wildcard(one).and(parent(one) == parent(top)))
        (Address(one), Address(range)):
            is_within(one, range)
        (DirectoryName(parts), DirectoryName(first)):
            (first.length() <= parts.length()).and(
                first
                    .zip(parts)
                    .all(
                        pure func(pair: (Option[String], Option[String])) -> Bool: pair[1]
                            .is_none()
                            .or(pair[1] == pair[0])
                    )
            )
        _:
            True
```

### Roots

A new native, `tls.system_roots`, returns the first of these files that it can read. It
takes no argument and needs `Network`, as `dns.lookup` does for `/etc/hosts`.

```blorp
-- Go's list. The first that can be read is the bundle.
ROOT_FILES: List[String] = [
    -- Debian, Ubuntu, Alpine and Gentoo.
    "/etc/ssl/certs/ca-certificates.crt",
    -- Fedora and RHEL.
    "/etc/pki/tls/certs/ca-bundle.crt",
    -- openSUSE.
    "/etc/ssl/ca-bundle.pem",
    -- OpenELEC.
    "/etc/pki/tls/cacert.pem",
    -- RHEL 7 and later.
    "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
    -- Alpine.
    "/etc/ssl/cert.pem"
]
```

- **Read by line.** A marker is a whole line, with at most spaces after it, so a root
  that its owner commented out is gone. A new `BEGIN` drops a block that was cut off.
- **Bounded.** A file over 8 MiB is passed over, since an allocation that fails ends the
  program. A real one is under half a megabyte.
- **Read once for each `https` connection,** since Blorp has no global state. It costs
  1.6 ms at `-O2`. A root is read in full only when a certificate names it.
- **With no bundle the fetch stops before it connects,** with `NoRoots`. This will be
  common: Ubuntu's images and our CI's have no `/etc/ssl` at all.
- **`SSL_CERT_FILE` is not read** (C3).

### Time

A second native, `clock.unix_seconds`, gives the date under `Clock`. It is internal to
`network/`: the compiler imports `time.brp`, so a new native there would wait for a seed
rotation.

### macOS keeps `SecTrust`

It knows what a user or a company added to the keychain, what Apple has withdrawn, and
a few revocations ("Results"). `/etc/ssl/cert.pem` has none of that.

```blorp
-- Who decides on this machine whether a server is who it says.
union Judge:
    -- macOS, through `SecTrust`.
    System
    -- Blorp, with the roots that the machine trusts: at least one.
    private Ours(List[Root])


-- None when the machine has no roots. Asked for before a connection is made, so that
-- then nothing is sent.
func judge_here() -> Option[Judge]:
    if native_system_judges().is_ok():
        Some(System)
    else:
        our_judge()


private func our_judge() -> Option[Judge]:
    file ?= native_system_roots().to_option()
    roots = to_roots(from_list(file))

    if roots.is_empty():
        None
    else:
        Some(Ours(roots))


-- Whether the server is `host`, or why not.
func judge(by: Judge, claim: Claim, host: String, deadline: Duration) -> Result[Void, Refusal]:
    match by:
        System:
            judge_by_system(claim, host, deadline)
        Ours(roots):
            judge_claim(claim, to_host(host), roots, from_unix_seconds(native_unix_seconds()))
```

- **`native_system_judges` is stage 1's `tls.available`, renamed `tls.system_judges`:**
  fixed at compile time, and `Ok` on macOS alone. A native's result has no `Bool`, so an
  error can only choose Blorp, and every failure to read the roots is `NoRoots`.
- **A wrong `System` believes nobody.** On Linux `judge_by_system` calls stage 1's
  `blorp_tls_judge`, which stops the program there.

### What is not checked

- **Revocation.** Whoever steals a server's key, and can stand between the program and
  the server, is believed until the certificate expires, even if it was revoked. Go and
  curl do the same.
- **Certificate transparency.** A certificate that an authority issued in secret is
  accepted, as we believe Go and curl do.
- **Policies.** An authority whose certificate marks its policies critical is passed
  over, as the RFC allows, though Go and OpenSSL take it. No site tried needs one.
- **Roots trusted only up to a date.** Browsers refuse newer certificates from some
  roots. A bundle has no place for that date.

### What a program sees

`CertificateFault` is stage 1's, with its messages:

| Fault | From macOS | From Linux |
| --- | --- | --- |
| `Expired`, `WrongName`, `Untrusted` | yes | yes |
| `Revoked`, `OtherCertificateFault` | yes | never |
| `Unusable` | it cannot be read, or its key may not sign | also: it is not for a web server |

`HttpError` gains `NoRoots` (C1), for a `judge_here` of `None`: no bundle, or nothing
readable in it. It is no `CertificateFault`, since no certificate was refused. A program
prints the line below, and the README lists the places that are tried:

```text
this machine has no list of certificate authorities to check an https server by, so that server was sent nothing; install the ca-certificates package, then try again
```

## Evidence

The trial, 2026-12-15, on an Apple M4.

| Check | Result |
| --- | --- |
| SHA-2 of 402 files against `openssl`; 9,000 large sums against Python | same |
| 1,031 signatures against `openssl` | the trial alone refuses 14: 4 points in a short form, 10 RSA keys outside the bounds |
| 323 claims made here: chains, hosts, bundles, and 21 handshake signatures | each as expected, on Linux too |
| the 302 without a handshake against `openssl`, Go and `SecTrust` | 220, 249 and 220 agree; the trial alone accepts none |
| seven sites, with other hosts, dates and orders (56 claims) | all agree |
| 11,787 changes to two certificates' parts, each signed again, against Go | see below |
| 31,264 changes to `www.python.org`'s two, not signed again | none accepted |
| NIST's path validation suite, without revocation and policies: 95 tests | 76 agree; see below |
| stage 1's whole client against `openssl s_server`, on macOS and Linux | 6 good servers fetched, 6 bad refused |
| `judge_here` with stand-ins and six bad bundles, on macOS and Linux | `NoRoots` |
| ASan, UBSan and the strict leak check | clean |

- **What the changes show.** The 31,264 show only that the signature covers every byte
  and that the reader never crashes, since the signature refuses each. Those signed
  again test the rules. Go refuses 197 that the trial accepts: 74 have a mail, web or
  malformed name beside the right one; 56 a mask with a hole, applied bit by bit; 35 a
  subject that is not text; 28 constrain a kind of name that the server lacks; 2 have a
  negative serial number; and 2 a broken policy that is not critical.
- **Ten of the 28 accept the name or address that the unchanged certificate excludes,**
  since the change gave the exclusion the tag of a kind that is not read. That is no
  hole: the issuer signed that kind, and the server has no name of it.
- **NIST's 19 differences.** The trial refuses 13 good chains: 5 have issuers that
  differ in case or spaces, 6 constrain mail or web addresses, and 2 use DSA. It accepts
  6 bad ones: 5 that need revocation lists, and 1 with a wrong mail address.

| Work | `-O2` | `-O0` |
| --- | --- | --- |
| a P-256 or a P-384 signature | 1.2 or 2.9 ms | 25 or 68 ms |
| an RSA signature of 2,048, 4,096 or 8,192 bits | 0.3, 1.0 or 3.9 ms | 7, 28 or 115 ms |
| the bundle: 333 KB, 128 roots | 1.6 ms | 45 ms |
| judging each of the seven sites | 1 to 10 ms | 22 to 254 ms |
| the worst hostile chain found, within stage 1's 128 KiB | about 65 ms | about 1.5 s |

That one is the reviewer's: RSA keys of 8,192 bits, long wildcards, and purposes that
each climb reads again. It is not a proven worst.

**Size:** 2,789 formatted lines. A program that fetches grows by 1.1 MB of C and 260 KB
of binary.

## Public test suites

They run as TLS_PLAN's do, by hand and before a release. `scripts/tls-suites/README.md`
has how, and the results, and beside it two files name every chain where Blorp differs,
with the reason.

| Suite | Same answer | Bad ones accepted |
| --- | --- | --- |
| Wycheproof's ECDSA, RSA and RSA-PSS vectors | 6,804 of 6,804 | none |
| x509-limbo, with BetterTLS | 9,725 of 9,797 chains | 58 |
| NIST's, from Go's source | 76 of 95 chains | 6 |

- **The 64 accepted:** 20 need revocation lists (C4), 2 a setting that Blorp lacks, and 1
  has a mail address that is not allowed. The other 41 break a rule for who issues a
  certificate, such as key identifiers, not for who reads it. Go and openssl both refuse
  one of the 64, the mail address. A security review agreed to each.
- **`*.com` is accepted for `example.com`,** as Go does and openssl does not. A public
  authority needs proof that all of `.com` is the applicant's, and to know `*.co.uk` too
  takes a list that changes weekly.
- **Nine good chains are past the limits on a search:** eight send 35 certificates, and one
  a mesh of six. Each is accepted with the limits raised.

## Scope and non-goals

**In scope:** `standard_library/_sha512.brp`, `_digests.brp`, `_big_numbers.brp`,
`_der.brp`, `_rsa.brp` and `_elliptic.brp`; `network/_public_keys.brp`, `_certificate_names.brp`,
`_certificates.brp`, `_certificate_paths.brp` and `_roots.brp`; `_tls.brp` and
`http_client.brp`; two natives, and stage 1's `tls.random`, which Linux lacks; the
README.

**Not here:** certificates from a program's own roots, pinning, client certificates,
revocation, public SHA-512 or signatures for programs, faster arithmetic, and P-256 key
exchange (stage 3, which can use `_elliptic.brp` only after a constant-time review).

## Risks and unknowns

- **A wrong "accept" is silent.** The answers are three other verifiers, the suites, the
  bites, and a README that says nobody outside has audited it.
- **A wrong "refuse" breaks a real site.** Only the trial's 16 and stage 1's 29 were
  tried. No certificate of theirs breaks a rule above. Of the roots in both bundles one is lost:
  e-Szigno's of 2023, whose key is P-521.
- **Judging holds its carrier.** Other fibers on it wait for 1 to 10 ms at `-O2`, and
  up to a quarter of a second under `blorp run`. A call can pass its deadline by the
  worst case above.
- **One thread runs every fiber,** so 120 judgings at once take their sum: 16 s at `-O0`
  with ASan, and under half a second at `-O2`.

## Testing

- **In `make test`:** signatures that `openssl` judged; 340 claims, which hold the
  trial's and try each bound at its edge; and 794 changes that were signed again, with
  Go's answers but for 88 that are named. At `-O0` with sanitizers the claims take 54 s,
  so the suite builds its program once more at `-O1`, where all of it takes 5 s.
- **Hostile chains are timed by hand,** with `scripts/certificates/hostile.py`. A
  ceiling of allocations for each would say nothing of the arithmetic, which is most of
  their time.
- **The scripts stay** in `scripts/certificates/`, and the keys that they make are
  thrown away.
- **End to end on Linux:** stage 1's `https` suite, with its bad certificates, and 13
  machines with good, bad, huge and missing bundles. The test build opens its own in their
  place. The test server makes its own keys, certificates and signatures, since stage 1's
  asked macOS for them.
- **Bites.** 48 breaks were tried on the trial, and named tests caught 47. Among them:

| Break | Caught by |
| --- | --- |
| take a root by its name | "an authority that the root did not sign" |
| read a root that is commented out | "'#' before BEGIN" |
| accept an unknown handshake scheme | "P-256 as 0807" |
| accept PKCS #1 in the handshake | "RSA, sha256 as 0401" |
| let a P-256 key say 0x0503 | "P-256 that says P-384" |
| free a server named as its issuer from constraints | "a server's certificate named as its issuer" |

The other allows an ECDSA `r` or `s` of 0, which a later check refuses too.

## Acceptance criteria

- [x] `make -C blorp test` passes with the suites above, under ASan and with
  `BLORP_LEAK_CHECK=strict`, and every bite but the one above fails its named test.
- [x] Wycheproof and x509-limbo pass, with committed result files.
- [x] `blorp run` of a program that calls `http.get("https://example.com/")` prints
  status 200 in an Ubuntu container with `ca-certificates`, on arm64 and amd64.
- [x] On Linux with no bundle, an unreadable one, or a directory in its place, it prints
  `NoRoots`' message and sends nothing.
- [x] By hand, on Linux: at least 26 of stage 1's 29 sites fetch, and `info.cern.ch` is
  `Expired`.
- [x] Each bad certificate of stage 1's `https` suite gives its own fault on Linux,
  from a local server. The revoked one is accepted, and the README says so.
- [x] On an idle M4, no hostile chain takes over 0.1 s at `-O2` or 2 s at `-O0`.
- [x] A fetch still needs only `Clock` and `Network`.
- [x] A program that does not fetch emits the same C as before.
- [x] Production lines: at most +3,200. The four landings have 3,055, and the compiler's
  bit operations in constants, which the plan did not foresee, 28. The ceiling was
  3,000 until the first review's fixes added 232 lines.

## Results

2026-12-16, of landing 4's build.

| Check | macOS | Ubuntu, arm64 | Ubuntu, amd64 (emulated) |
| --- | --- | --- | --- |
| the `https`, `network` and runtime `tls` suites | pass | pass, GCC and Clang | pass, GCC, with the rest of CI's job |
| 29 real sites | 27 fetch | 25 fetch, and 1 more on a second try | 26 fetch |

- **The sites that fail do so on macOS too:** `info.cern.ch` is `Expired`, `nginx.org` has
  no TLS 1.3, and `neverssl.com` closes on curl as well. Cloudflare's sends 18.6 KB of
  fields about once in 40 times, past the client's 16 KiB limit of that day, since raised.
- **The slowest hostile chain** takes 46 ms at `-O2` and 1.18 s at `-O0`.
- **Found in stage 1 by Linux's larger buffers:** a large upload to a server that kept
  reading passed its deadline. It is fixed there, with a case that fails on both.
- **Revoked certificates:** three real sites that show one were fetched on Linux, and on
  macOS too, so neither can be relied on to refuse one.
- **A server of one's own** is trusted through `update-ca-certificates`, as the README
  says, and a certificate that its key signs is not.

## Decisions

Keith chose (a) for each on 2026-12-15.

**C1. A machine with no roots.** (a) Add `NoRoots` to `HttpError` in this plan's last
landing, and remove `HttpsUnavailable` there, since no platform gives it any more, so a
program that names it drops an arm. (b) Call it `Untrusted`. Nothing changes, but a
container without `ca-certificates` gets misleading advice. **Recommended: (a).** It
waits for Linux, since nothing on macOS could give it or test it.

**C2. Who judges on macOS.** (a) `SecTrust`, as in stage 1. (b) Blorp on both, so they
answer alike, but a company's own roots and Apple's withdrawals stop counting.
**Recommended: (a).**

**C3. `SSL_CERT_FILE`.** (a) Not read. A machine's owner adds a root with the system's
own tool, such as `update-ca-certificates`. (b) Read it, as Go, curl and OpenSSL do. It
helps without root access, but the environment could then change whom a program trusts,
and a fetch would need `Environment` or hide that it reads it. **Recommended: (a),**
until someone needs it.

**C4. No revocation on Linux.** (a) Land without it and say so in the README. (b) Hold
Linux until it is checked. That needs lists or requests to each authority, and a plan
of its own. **Recommended: (a),** which is what Go and curl do.

## Release strategy

Each landing is reviewed for soundness and waits for Keith's word. Landings 1 to 3 need
nothing from stage 1.

| # | Landing | Lines | Why here |
| --- | --- | --- | --- |
| 1 | SHA-384 and SHA-512 | 363 | judged alone |
| 2 | The DER reader, RSA and ECDSA verification; Wycheproof | 1,137 | pure, and nothing uses it yet |
| 3 | Certificates, names and the way to a root; x509-limbo | 1,375 | the part to review hardest |
| 4 | Roots, the date and the client | 180 | `https` works on Linux; after stage 1 |

Landings 2 and 3 each ask for their download (T5). Until landing 4, Linux stays
`HttpsUnavailable`.

## Review

One for security, with a recheck. Each finding is fixed and has a test:

- **Blocker:** a root that its owner had commented out was still trusted.
- **Failing open:** the answer was an `Option` whose `None` meant yes, a native's error
  could choose macOS's judge, and constraints that could not be read were passed over.
- **Cost:** the bounds ignored what a signature costs. A chain took up to 3.9 s at
  `-O0`.
- **Tests:** four breaks went unseen, and no change had been signed again.

A second, of landing 3 as built, judged 44,500 random chains with Go and a model of RFC
5280, and 27,000 changes of one byte. Nothing was accepted that should not be. It found
a written-out false refused, and four rules of constraints that no test held, which now
have claims.

A third, of landing 4, found that a file of roots too large for memory would end the
program, so one over 8 MiB is passed over. A review for ergonomics put the cause first
in `NoRoots`' message, and the commands for each system in the README.

## Handback

As TLS_PLAN's. Stop and ask if a suite refuses what Blorp accepts and no RFC settles
it, if a real site needs a rule to bend, if the work on a chain cannot be bounded, or
if the line ceiling is passed.
