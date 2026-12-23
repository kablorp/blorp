# AES-128-GCM and P-256 for the HTTPS client

Status: done. Approved by Keith on 2026-12-18, S1 to S3 as recommended, after one
soundness review ("Review"). This is [`TLS_PLAN.md`](TLS_PLAN.md)'s stage 3, which that
plan left for a brief and review of its own. Landing 1, AES-128-GCM, and landing 2, P-256
key exchange, landed on 2026-12-18, and landing 3, the protocol, completed the stage on
2026-12-21 ("Results by landing").

## Problem

The client speaks TLS 1.3 with ChaCha20-Poly1305 and X25519 alone (TLS_PLAN's T3).
RFC 8446, section 9.1, requires every client to implement `TLS_AES_128_GCM_SHA256`
and the secp256r1 (P-256) group, and some servers accept nothing else:

```bash
openssl s_client -tls1_3 -ciphersuites TLS_CHACHA20_POLY1305_SHA256 -connect microsoft.com:443 </dev/null
# ... tls alert handshake failure ... SSL alert number 40
```

A probe on 2026-12-18 of 38 well-known sites, offering what this plan offers
(ChaCha20-Poly1305, then AES-128-GCM; an X25519 share, with P-256 also listed):

| Sites | What they chose |
| --- | --- |
| 31, among them Google, Cloudflare, GitHub, Amazon, Apple, Wikipedia | ChaCha20-Poly1305 and X25519, as today |
| `aws.amazon.com`, `oracle.com`, `yahoo.com` | AES-128-GCM and X25519. They accept ChaCha20 when it is all that is offered |
| `microsoft.com`, `bing.com`, `live.com`, `office.com` | AES-128-GCM, and P-256 through a HelloRetryRequest. They refuse ChaCha20 and X25519, so **today's client cannot fetch them** |

Every site accepts P-256. TLS_PLAN's 29 sites did not include Microsoft's, so T3's "every
TLS 1.3 site tried accepts what stage 1 offers" no longer holds.

## Background

- **Stage 1** (TLS_PLAN, "Proposed solution"): the protocol is a pure value; the sending
  keys never leave `with_answer`; and the compiled ciphers must go one way for 64 secrets
  at `-O0` and `-O2` (`test/test_compile/ciphers.test.brp`).
- **What stage 2 built** ([`CERTIFICATES_PLAN.md`](CERTIFICATES_PLAN.md)):
  `_elliptic.brp` verifies P-256 and P-384 signatures through `_big_numbers.brp`. Every
  input there is public, so it is variable-time, and it cannot hold a secret scalar.
- **No third-party code.** Each algorithm is written here from its published
  description.
- **RFC 8448, section 5,** records exactly the new path: the client's first hello
  shares X25519; the server prefers P-256 and sends a HelloRetryRequest for it, with a
  cookie; the session runs on AES-128-GCM. The RFC gives both sides' P-256 private keys.
  `fixtures/tls/tls_recordings.brp` holds its messages and secrets, and section 3's
  (X25519, AES-128-GCM), but not their sealed records or the P-256 keys. Its hellos have
  an empty session id, which this client never sends, so they check the key schedule
  and the records, not the client's state machine.
- The specifications: FIPS 197 (AES), NIST SP 800-38D (GCM), SEC 1 and FIPS 186-5
  (P-256), RFC 8446, sections 4.1.4, 4.2.7, 4.2.8, 5.3 and 5.5.

## Proposed solution

Two new ciphers, each in its own internal module, and the protocol taught to offer and
use them. The client's interface does not change.

### What the client offers

```blorp
-- In the hello (section 4.1.2). ChaCha20 comes first: a server that honours the client's
-- order picks it, and it is the faster of the two here ("Evidence").
private OFFERED_SUITES: List[Int] = [CHACHA20_POLY1305_SHA256, AES_128_GCM_SHA256]
private OFFERED_GROUPS: List[Int] = [X25519, SECP256R1]
```

The first hello carries one share, X25519's (S2). A server that wants P-256 asks for it
by a HelloRetryRequest, which costs it one round trip.

### The suite chooses the record keys

Both suites use SHA-256, so the key schedule stays as it is but for the key's length.
A key is one union, so a direction cannot hold a key of one suite and seal with the
other:

```blorp
-- What seals and opens a direction's records, made once when its secret is: for AES,
-- the round keys and GHASH's key, so no record expands them again.
union RecordKey:
    ChaChaKey(Bytes32)
    AesKey(AesKey)


private pure func direction(suite: Suite, secret: Bytes32) -> Direction:
    key = match suite:
        ChaCha20Poly1305: ChaChaKey(expand_label(secret, "key", EMPTY, BYTES))
        Aes128Gcm: AesKey(to_aes_key(expand_label(secret, "key", EMPTY, AES_KEY_BYTES)))

    { secret = secret, key = key, iv = expand_label(secret, "iv", EMPTY, IV_BYTES).to_iv(), sequence = 0 }
```

`updated` (a KeyUpdate) reads the suite from the key it replaces, so the suite is
written once, by the server's hello.

**One nonce for both ciphers.** `Iv` and section 5.3's nonce (the iv XOR the record's
number) move out of `_chacha20_poly1305.brp` into a small internal module that both
ciphers import; each cipher's `seal` and `open` take the nonce. One test of the nonce,
with record numbers past 2^32, then covers both.

### A retry may ask for P-256

The server's hello names its group, and its share is read by that name, not guessed from
its length (RFC 8446, section 4.2.8):

```blorp
union Share:
    X25519Share(Bytes32)
    -- 65 bytes, not yet checked to be a point.
    P256Share(Bytes)


-- What a HelloRetryRequest asks of the next hello, which must differ from the first.
union RetryAsk:
    -- A P-256 share, and the cookie if one came.
    ShareP256(Option[Bytes])
    Cookie(Bytes)


union ServerAnswer:
    Hello(Suite, Share)
    Retry(Suite, RetryAsk)
```

What was sent is a union too, so nothing holds a P-256 secret before a retry, or a
retry's suite before there was one:

```blorp
union GroupSecret:
    X25519Secret(Bytes32)
    P256Secret(Scalar)


union Sent:
    -- The first hello shares X25519. P-256's seed waits for a retry that asks for it.
    FirstHello(Offer, Bytes32, Bytes32)
    -- A server's hello must name this suite (section 4.1.4), and share this secret's
    -- group; a second retry is refused.
    Retried(Offer, Suite, GroupSecret)
```

`Offer` loses its `share`, which repeated the secret: `client_hello` takes the share
entry it writes. `agree` matches the server's `Share` against the `GroupSecret`, and a
mismatch owes illegal_parameter. Under S2 (b) the shapes differ: `FirstHello` holds both
secrets, the hello both shares, and a retry may ask only for a cookie, since both groups
were shared.

**P-256's secret has its own entropy.** `Entropy` gains a fourth `Bytes32`, drawn with
the others and used only if a server asks for P-256. Reusing X25519's would tie two
keys to one secret.

**Each refusal names one alert** (section 6.2): an unusable share (a wrong length, a
first byte other than 4, a coordinate of p or more, a point off the curve) owes
illegal_parameter, as X25519's wrong length does today; a key_share whose own lengths
do not parse owes decode_error; a second retry owes unexpected_message.

### AES-128-GCM

`standard_library/_aes_gcm.brp`, internal, beside `_chacha20_poly1305.brp`, with the same
`seal` and `open`:

- **AES-128, bitsliced:** no table is read by a secret byte. Words of 64 bits carry four
  blocks at once, the S-box is a circuit of logic gates (Boyar and Peralta's), and
  ShiftRows and MixColumns are shifts and XORs, as Thomas Pornin describes for BearSSL.
  The key schedule runs on a secret, so it is bitsliced too.
- **GHASH** multiplies without carries by integer multiplies on words whose bits are
  spread apart, so no carry reaches a bit that counts. It needs a 64-bit multiply whose
  time does not depend on its numbers, which holds on the targets (arm64 and amd64).
- **GCM** by SP 800-38D, with a 12-byte nonce: the block J0, the nonce then 1, masks the
  tag, and the content's keystream starts at the nonce then 2. The tag is compared with
  `same_bytes`.
- **No record limit is needed** (section 5.5). AES-GCM allows 2^24.5 full records under
  one key, about 388 GiB, and the client reads one response, held in memory. A failed
  open ends the session.

### P-256 key exchange

`standard_library/_p256.brp`, internal:

```blorp
-- Any 32 bytes, read as a number. A key exchange needs no uniform scalar below n: the
-- multiplication takes any 256-bit number, and a multiple of n gives None below.
pure func to_scalar(secret: Bytes32) -> Scalar

-- 0x04, then x and y, 32 bytes each (SEC 1, 2.3.3); None when secret is a multiple of n.
pure func share(secret: Scalar) -> Option[Bytes]

-- The x coordinate of secret times their point, or None when theirs is not 65 bytes, does
-- not start with 4, has a coordinate of p or more, or is not on the curve (section
-- 4.2.8.2), or the product is the point at infinity.
pure func shared_secret(secret: Scalar, theirs: Bytes) -> Option[Bytes32]
```

- **The point at infinity** cannot arrive: the 65-byte form cannot encode it. The group
  has prime order, so a product is the point at infinity only when the scalar is a
  multiple of n, which below 2^256 means 0 or n: a chance of 2^-255 for a random seed.
  The handshake then fails with internal_error rather than send it.
- **The field** mod p in ten limbs of 28 bits, with Montgomery multiplication and each
  function's bounds stated, as `_x25519.brp` does (Spike P). Inversion is by the fixed
  exponent p - 2, since `share` and `shared_secret` invert a z that depends on the
  secret. The curve's constants live in one place, which `_elliptic.brp` shares.
- **Points** in projective coordinates with complete formulas (Renes, Costello and
  Batina, 2016), so no point needs a special case or a branch.
- **Multiplication** in fixed windows of 4 bits; each read of the table looks at every
  entry with masks.

### Constant time

Each new computation on a secret joins `ciphers.brp`'s check: AES's key expansion,
`seal` and `open`; P-256's `share` and `shared_secret`. Each must go one way for 64
secrets at `-O0` and `-O2`. Random secrets rarely reach an edge, such as a final
reduction that subtracts p, so the field's reductions and comparisons are also traced on
chosen operands: 0, 1, p - 1, p, and numbers that match p's top words. The check calls the
field's own operations, which the internal module leaves public, as `_chacha20_poly1305`
leaves `tag_of_blocks`: no function exists for the check alone.

## Evidence

- **The probe** above, with `openssl s_client` (OpenSSL 4.0.3), 2026-12-18. The
  scripts, sites and outcomes are in `build/stage3/` of the plan's worktree.
- **Spike A**, a trial of `_aes_gcm.brp` that never lands (`77db1b32e`, on
  `claude/stage3-aes-spike`; its samples in that worktree's
  `blorp/build/stage3-aes-spike/`). CPU time on an Apple M4, the median of 5 rounds, with
  `blorp run`'s C flags, for 16 KiB records:

  | | Seal, µs a KiB | Open, µs a KiB | A key, µs |
  | --- | --- | --- | --- |
  | ChaCha20-Poly1305, `-O2` | 4.50 | 5.81 | (none) |
  | AES-128-GCM, `-O2` | 6.38 | 7.75 | 0.77 |
  | ChaCha20-Poly1305, `-O0` | 181 | 198 | (none) |
  | AES-128-GCM, `-O0` | 217 | 229 | 16 |

  - **AES costs 1.4 times ChaCha20 at `-O2`, and 1.2 times at `-O0`.** A 16 MiB
    response takes about 0.13 s of CPU at `-O2` (ChaCha20: 0.10 s), and 3.7 s at `-O0`
    (3.2 s). The AES rounds are 80% of a seal, about 20 cycles a byte; GHASH is 1.1 µs a
    KiB.
  - **OpenSSL, with the CPU's AES instructions,** seals at 0.095 µs a KiB, 67 times as
    fast.
  - **Constant time:** each computation goes one way at both levels. An S-box read from a
    table goes 64 ways, and a branch on a key bit 2, though both pass every vector.
  - **Right answers:** FIPS 197's and the GCM spec's vectors, and 2,000 comparisons with
    OpenSSL's CTR and GMAC, lengths 0 to 300: no mismatch.
  - **Size:** 1,025 formatted lines, of which the S-box's circuit is 156 and GHASH 242.
    The vectors' program compiles with 458,879 allocations, up from 338,659.
- **Spike P**, a trial of `_p256.brp` that never lands (`b3c42693c`, on
  `claude/stage3-p256-spike`; its samples in that worktree's `blorp/build/p256_spike/`).
  CPU time for one operation, the median of 5 rounds, on the same machine:

  | | Share, ms, `-O0` | Share, ms, `-O2` | Shared secret, ms, `-O0` | Shared secret, ms, `-O2` |
  | --- | --- | --- | --- | --- |
  | X25519 | 1.55 | 0.045 | 1.55 | 0.045 |
  | P-256 | 4.85 | 0.115 | 4.95 | 0.115 |

  - **The field** is ten limbs of 28 bits, with Montgomery multiplication. Blorp's
    `shift_right` is logical, so a limb may never be negative; at 28 bits, 2^224 falls
    on a limb's edge and every term stays positive. Each function's bounds were checked
    with a model, limb by limb, that fails on an overflow.
  - **Right answers:** 1,000 key pairs from OpenSSL, 18 edge scalars (1, 2, n - 1, n - 2,
    2^255, runs of ones and zeros), and scalars above n, which give what k - n gives:
    1,036 lines, the same at `-O0` and `-O2`. The scalars 0 and n, and 12 unusable
    shares, give None.
  - **Constant time:** share and shared secret go one way for 64 secrets at `-O0` and
    `-O2`. A branch on a scalar bit and a table read by the window's value each go 64
    ways. A final subtraction of p made into a branch still went one way for random
    secrets, and 8 ways on chosen operands, which is why the check needs them.
  - **Size:** 757 formatted lines, of which 30 are a function that only the check calls,
    and the curve's constants repeat `_elliptic.brp`'s.

## Scope and non-goals

**In scope:** `_aes_gcm.brp`, `_p256.brp` and the shared nonce; `network/_tls_messages.brp`,
`_tls_records.brp`, `_tls_handshake.brp` and `_tls.brp`; `http_client.brp`'s
`HandshakeFailed` text; the README's account of what the client offers; the suites'
README.

**Not here:** AES-256-GCM-SHA384 (a SHOULD, which needs SHA-384's key schedule; no site
probed needed it), P-384 and other groups for key exchange, the CPU's AES instructions
unless S1 says otherwise, BoringSSL's runner (S3), TLS for servers, TLS 1.2, and
ciphers for programs to use.

**Follow-ups, not here:** making `Direction` `private_create`, so that a key and iv from
another secret cannot be put together; and the risk below from Apple's prefetcher, which
concerns stage 1's ciphers as much.

## Risks and unknowns

- **A mistake here is a security hole, and is silent.** The answers are stage 1's:
  others' vectors and suites, planted mistakes, a security review of each landing, and
  the README's word that nobody outside has audited it.
- **Software AES is slower than ChaCha20.** Three sites probed pick AES when it is
  offered, and would get slower; S1 weighs it.
- **Time that the trace check cannot see.** GHASH trusts the multiplier's time, which no
  C compiler promises. Apple's M1 and M2 prefetch memory by its values (GoFetch, 2024),
  which a constant-time program in C does not control; the M3 and later have a mode that
  stops it, which Blorp does not set.
- **A server that wants P-256 pays a round trip** under S2 (a).
- **Secrets are not wiped,** as in stage 1.

## Testing

- **Vectors:** FIPS 197, Appendix C.1; the GCM spec's AES-128 test cases with 96-bit
  nonces; Wycheproof's `aes_gcm_test.json` and `ecdh_secp256r1_ecpoint_test.json` (the
  points as TLS sends them), through `scripts/tls-suites/wycheproof.brp`. The suites'
  README lists what does not apply: other nonce, tag and key sizes, and compressed points,
  which section 4.2.8.2 refuses.
- **RFC 8448, sections 3 and 5:** landing 3 adds their sealed records and section 5's
  P-256 private keys to `tls_recordings.brp`. Every record opens and seals to the bytes
  recorded, and section 5's shared secret comes out of its keys.
- **OpenSSL's answer on the new path:** a recording of `openssl s_server -groups P-256
  -ciphersuites TLS_AES_128_GCM_SHA256` answering the fixed hello, as `OPENSSL_ANSWER`
  is for today's path, played whole, cut at each length, and with bits changed.
- **The protocol, in `tls_cases.brp`,** with a server written as values:
  - it picks AES; it asks for P-256 with a cookie and without one;
  - the second hello is the first with its key_share replaced by one P-256 entry, and
    the cookie added, byte for byte;
  - after a retry, a hello that names another suite, X25519 or a 32-byte P-256 share;
    a hello that names P-256 with no retry; a second retry;
  - a retry for X25519, for a group not offered (today's case uses P-256, so it moves to
    secp384r1), that changes nothing, or whose key_share is not two bytes;
  - a suite not offered; a P-256 share off the curve, of 64 or 66 bytes, or starting
    with 2; each with its alert by name.
- **KeyUpdate under AES:** no outside suite checks it (TLS-Anvil's tests leave it out),
  so the by-hand run against OpenSSL that sends a key update repeats with AES forced.
- **TLS-Anvil:** the tests it left out for this stage now run: `supportsAes128GcmSha256`,
  `supportsSecp256r1`, the 11 of `HelloRetryRequest`, and `rejectsPointsNotOnCurve`.
- **By hand:** the 38 sites, Microsoft's four among them, fetch.
- **Bites,** each of which must fail a named test: an S-box read from a table; a branch
  on a key bit or a scalar bit; a table entry read by its index; GCM's counter from 0 or
  1; the length block left out of GHASH; a tag compared byte by byte with an early end;
  the on-curve check skipped; a coordinate of p accepted; X25519's secret reused for
  P-256; a hello whose suite differs from the retry's accepted; a retry for X25519
  accepted; a share read by its length rather than its group; a second hello that keeps
  X25519's share; the AES key taken as 32 bytes; `updated` that always makes a ChaCha20
  key.

## Acceptance criteria

- [ ] Every vector above passes, under ASan and `BLORP_LEAK_CHECK=strict`, and every bite
  fails.
- [ ] The constant-time check gives one way for 64 secrets and for the chosen operands at
  `-O0` and `-O2`, for each new computation, and catches each plant at both.
- [ ] RFC 8448's sections 3 and 5, and OpenSSL's recorded answer, play whole.
- [ ] TLS-Anvil's newly run tests pass, or each failure has a reading in the RFC that
  Keith accepts.
- [ ] By hand, `microsoft.com`, `bing.com`, `live.com` and `office.com` fetch, and so
  do the 31 sites that fetch today; a key update under AES is read.
- [ ] A program that does not fetch emits the same C as before.
- [ ] Production lines within each landing's ceiling ("Release strategy").
- [ ] The README says what the client offers, and that nobody outside has audited it.

## Decisions

**S1. How AES runs.** (a) In Blorp alone, bitsliced. (b) Also through the CPU's AES and
carry-less multiply instructions, in runtime natives, where the CPU has them, with the
Blorp code for the rest and as the reference the natives are tested against. **Decided:
(a),** by Keith on 2026-12-18. Spike A's AES costs 1.4 times ChaCha20 at `-O2`, about 0.03
s more CPU for a 16 MiB response. The CPU's instructions would be 67 times as fast, but
save about 0.1 s on the client's largest response, for a new builtin, a seed rotation, and
natives for two architectures with a check of which the CPU has. ChaCha20 stays first in
the offer, so 31 of the 38 sites keep it.

**S2. When the client sends a P-256 share.** (a) Only when a server asks, by a
HelloRetryRequest. (b) In every first hello, beside X25519's. **Decided: (a),** by Keith
on 2026-12-18. A P-256 share costs 4.9 ms of CPU at `-O0` and 0.12 ms at `-O2`, three
times X25519's. Under (b) every connection pays it, to save one round trip to the servers
that want P-256, 4 of the 38 probed. Under (a) only those pay, by that round trip; Chrome
and Go send no P-256 share first either. At `-O2`, (b) would shorten the average wait over
this mix by a few milliseconds a connection, for CPU spent on every connection on a share
that most servers ignore.

**S3. BoringSSL's runner.** TLS_PLAN's table put it in this stage. It needs an adapter
program that answers the runner's flags, and a download of BoringSSL and Go. (a) Leave it
to a plan of its own. (b) Here. **Decided: (a),** by Keith on 2026-12-18. TLS-Anvil's
retry tests and OpenSSL's recorded answer cover the new path, and the adapter is a project
the size of a landing.

## Results by landing

1. **AES-128-GCM and the record nonce,** 2026-12-18. 1,019 production lines:
   `_aes_gcm.brp` is 1,017 and `_record_nonce.brp` 57, and ChaCha20's module is 85 shorter,
   since `Iv`, the nonce and its little-endian word reader left it. That reader, which AES
   also uses, is `_sha_blocks`'s `word_le_at`, beside its big-endian `word_at` (27 lines);
   the record layer and the library's README take 3 more.
   - **Constant time:** making an AES key, sealing, opening and refusing go one way for 64
     secrets at `-O0` and `-O2` with Apple Clang, and so do ChaCha20's. An S-box read from
     a table goes 64 ways, a branch on a key bit 2, and a tag compared byte by byte with an
     early end 16, at both levels. Every branch and loop in the two new modules turns on a
     public length or on the tag's verdict, so no path waits for chosen operands.
   - **Breakages:** of 57, 51 fail a named test, and 4 pass every vector but go more than
     one way: the three plants above, and the tag compared with Bytes' `==`, 16 ways. One,
     a key of the wrong length accepted, no longer applies: after the review, `to_aes_key`
     takes the 32 bytes that TLS expands and reads the first 16, as `to_iv` reads 12, and
     "an AES key is its first 16 bytes" checks that the rest change nothing. And one cannot
     be reached: a counter that does not wrap at 2^32 needs a record of 64 GiB. A counter
     that stepped one block for four failed only "AES-GCM seals every length to 130 bytes",
     added for it, since the spike's vectors were one step long.
   - **Wycheproof:** all 67 vectors of `aes_gcm_test.json` that apply pass; 208 have a key
     of 24 or 32 bytes and 41 a nonce of another size.
   - **OpenSSL:** no mismatch in Spike A's 2,000 comparisons with its CTR and GMAC, nor in
     2,000 whole seals compared with Python's `cryptography`, which is OpenSSL's.
   - **GCC on amd64:** `scripts/ci --host mac-studio --job linux-amd64-gcc` passed; the
     constant-time check goes one way there at `-O0` and `-O2`.
   - **The vectors' compile:** 469,313 allocations, from 342,128 on main. Its ceiling,
     `VECTORS_CEILING`, goes from 389,458 to 539,710, the cost and the 15% its comment
     allows: a routine correction by the coordinator, since the program now compiles AES.
2. **P-256 key exchange,** 2026-12-18. 722 production lines: `_p256.brp` is 719,
   `_elliptic.brp` 2 more, since it names P-256's five numbers for both modules, and the
   library's README 1. The ceiling goes from +720 to +722, a routine correction by the
   coordinator for the two lines of comment that the review asked for. Spike P's 757 lost the function for the check alone and its copies
   of the curve's numbers; a coordinate is now below p when it comes out of the field as
   it went in, so no copy of p is left.
   - **For the check,** `Field` is `private_create`, and `to_field`, `bytes_of`, `plus`,
     `minus`, `times`, `inverse` and `is_zero` are public. `to_field` takes a `Bytes32` into
     Montgomery's form and `bytes_of` brings a number out below p, so the conversion
     needs no function of its own. No module imports `_p256` yet, so no name clashes.
   - **Constant time:** sharing and agreeing on P-256 go one way for 64 secrets at `-O0`
     and `-O2` with Apple Clang, as does every earlier computation, and so does reducing
     the field's edges: two operands, each 0, 1, p - 1, p, p + 1, 2^256 - 1, p's top
     words over zeros or the run's own secret, chosen with masks; and `is_zero` on 256^k,
     which has 31 - k zero bytes before its 1. A branch on a scalar bit and a table entry
     read by the window's value each go 64 ways, the final subtraction of p made into a
     branch 8 ways on the edges, and z compared with 0 by Bytes' `==` 32, at both levels.
   - **Breakages:** of 58, 52 fail a named test, and the four plants above pass every
     vector but go more than one way. The fourth, z compared with 0 by Bytes' `==`, went
     one way until the review had the edges try `is_zero` on numbers with leading zero
     bytes, since z's first byte is almost never 0. Of the other 2: a table entry kept by a
     branch, not a mask, goes 64 ways at `-O0`, but Clang makes it a select at `-O2`; and a
     limb read from 4 bytes, not 5, changes nothing, since every limb starts at bit 0 or 4
     of a byte. The point at infinity told by x, not
     z, passed every vector until the point whose x is 0 was multiplied by 1 and n - 1.
     The refused shares include x = p and y = p + 1 for points of the curve whose x is 0
     and whose y is 1, so a dropped check of either coordinate fails a test.
   - **Wycheproof:** all 346 vectors of `ecdh_secp256r1_ecpoint_test.json` that apply
     pass: the 330 valid ones give the shared secret, and the 16 invalid ones, points off
     the curve, give none. 8 compressed points, the file's one acceptable vector among
     them, and one empty share do not apply.
   - **OpenSSL:** Spike P's comparison, rerun on the final code with its 1,000 key pairs,
     agrees on 1,036 of 1,036 lines at `-O0` and `-O2`; so do the named tests' points
     with small coordinates.
   - **The vectors' compile:** 739,144 allocations, from 469,247 on main. Its ceiling,
     `VECTORS_CEILING`, goes from 539,710 to 850,016, the cost and 15%. Importing
     `_elliptic.brp` for the numbers costs 30,449 of them and changes no C but constants'
     numbers; the client loads `_elliptic.brp` anyway, to check certificates, so a module
     of their own would save it nothing. Working out R^2 and 1 in Montgomery's form by 840
     doublings while compiling costs 82,076, which literal limbs would save: a follow-up.
   - **GCC on amd64:** `scripts/ci --host mac-studio --job linux-amd64-gcc` passed; the
     constant-time check goes one way there at `-O0` and `-O2`.

3. **The protocol,** 2026-12-21. 163 production lines: `_tls_messages.brp` 65, which
   offers both suites and both groups and reads the server's hello into `Suite`, `Share`
   and `RetryAsk`; `_tls_handshake.brp` 64, with `Sent` and `GroupSecret` as unions and
   the retry for P-256; `_tls_records.brp` 32, with `RecordKey`, and `HandshakeKeys` and
   `DataKeys` made `private_create` so that no direction holds another suite's key;
   `_tls.brp` 1, for P-256's own draw of entropy; and the library's README 1.
   `http_client`'s `HandshakeFailed` names both suites and both groups, in as many lines.
   - **What the plan left open:** a cookie-only retry makes X25519's share again, since
     `Offer` lost its copy. A second retry is refused by `read_server_hello` before it
     reads one, so its unexpected_message comes ahead of any fault in the retry, as
     section 4.1.4 orders; `take_hello`'s arm for it, which no input reaches, gives the
     same alert. A seed of zero has no P-256 share, which is internal_error, and a case
     makes one.
   - **RFC 8448:** section 3's server flight, client Finished, ticket, data and alerts,
     and section 5's flight, Finished and alerts, each open to their contents and seal to
     the bytes recorded. Section 5's private keys give its two shares, which are the ones
     in its hellos, and its shared secret both ways, then its handshake secret and the
     client's Finished.
   - **OpenSSL 4.0.3:** `openssl s_server -tls1_3 -groups P-256 -ciphersuites
     TLS_AES_128_GCM_SHA256` answered the fixed hello with a retry, which has no cookie;
     the client's second hello is checked byte for byte, and the server's answer to it
     plays whole and in pieces of 100 and 1. Every cut of the retry, of the server's
     hello and of the rest waits, and one changed bit at each byte of the three is refused,
     but for the six bytes that hold plain records' versions, which section 5.1 leaves
     unread. `OPENSSL_ANSWER`, today's path, was recorded again with ChaCha20 forced, since
     the first hello it answered has changed.
   - **Cases:** a server that picks AES-128-GCM, with data and a key update checked
     against AES keys that the test makes itself; a retry for P-256 with and without a
     cookie, and under each suite, and a second hello that is the first with one P-256
     entry in place of X25519's and the cookie added; after it, a hello that names another
     suite, shares X25519, puts a P-256 share under X25519's name, or sends a P-256 share
     of 32, 64 or 66 bytes, off the curve or starting with 2, or for secp384r1; a P-256
     share with no retry; a second retry; a retry for X25519, with a cookie or without,
     for secp384r1, for two groups or for none, for a suite not offered, or that changes
     nothing. Each ends with its alert.
   - **Breakages:** of 34, 33 fail a named test, the brief's eight among them. The one left
     draws P-256's seed from X25519's draw in `_tls.brp`, which no pure test reaches: the
     handshake's own reuse of X25519's secret fails "a retry for P-256" and OpenSSL's
     retry, by the second hello's bytes.
   - **Constant time:** `scheduling_keys` in `secret_paths.brp` runs the key schedule and
     an update for both suites, and goes one way at `-O0` and `-O2`.
   - **By hand:** 37 of the 38 sites fetch, Microsoft's four by AES-128-GCM and P-256
     after a retry. `cisco.com` asks for P-256 too, and the handshake succeeds, but its
     302 has no length and its server closes without close_notify, so the client calls it
     `Closed`, as the client before this landing does, and OpenSSL an unexpected end of
     file; `www.cisco.com` fetches. Against `openssl s_server` with AES-128-GCM forced, with
     X25519 and with P-256 after a retry, the client reads a response whose head and body
     come after one key update each.
   - **The compile:** three ceilings rise, each to the cost and 15%, in routine
     corrections by the coordinator. The growth is this landing's, since every program
     that fetches now compiles AES-128-GCM and P-256 too.
     - The protocol checks took 1,432,286 allocations (921,771 before), so
       `PROTOCOL_CEILING` goes from 1,060,036 to 1,647,128.
     - `https` takes 2,742,617 (2,405,707 on main), so its `CEILING` goes from 2,852,738
       to 3,154,009.
     - `http_client` takes 2,826,148 (2,489,231 on main), so `HTTP_CLIENT_CEILING` goes
       from 2,939,251 to 3,250,070.

     A program that does not fetch emits the same C as on main.
   - **GCC on amd64:** `scripts/ci --host mac-studio --after --job linux-amd64-gcc` passed,
     running all of `make test`.
   - **TLS-Anvil,** on 2026-12-21 under ASan and UBSan: 112 tests pass strictly and 3 do
     not, of the 115 that apply, in 4,333 cases and 4,413 handshakes, with no client
     broken. The 14 tests of `HelloRetryRequest` that apply pass, in 654 cases, among them
     `sendSecondHelloRetryRequest`, `copiesCookieValue`, `cipherSuiteDisparity`,
     `namedGroupDisparity` and `helloRetryRequestsUnofferedGroup`; so do
     `KeyShare.rejectsPointsNotOnCurve` and `abortsWhenSharedSecretIsZero`, both of
     `ComplianceRequirements`, and `RecordProtocol.invalidCiphertext`. The three that fail
     are stage 1's, read in the suites' README. One case of
     `KeyUpdate.respondsWithValidKeyUpdate` found the client's request after the server's
     update, not before it: the request is sealed as the handshake ends, before the
     client reads again, and under AES in the sanitized build that took 11 ms. `anvil.py`
     accepts both texts, and expects 115 tests.
   - **One change of cipher,** a follow-up landed after this landing. After a retry the
     client sent two dummy change_cipher_spec records, one before its second hello and
     one before its Finished, where appendix D.4 describes one before its second flight.
     Section 5 has a peer drop any more, so servers and TLS-Anvil accepted them. Now
     `Handshake` records whether the server asked for a second hello, and the client
     sends the one before its Finished only if it did not. OpenSSL 3.6.5's client does
     the same: against `openssl s_server -groups P-256` it sends one, before its second
     hello. Checks of the client's last messages after a retry for a cookie, and after
     one for P-256 under each suite, fail without the change.
     - It adds 7 production lines (14 added, 7 removed).
     - Compile allocations, on main and then with the change: the protocol checks
       1,430,835 to 1,434,923, `https` 2,743,469 to 2,744,230 and `http_client`
       2,826,958 to 2,827,719, all under their ceilings. A program that does not fetch
       emits the same C.
     - TLS-Anvil, on 2026-12-22: 112 of the 115 tests that apply pass strictly, as before,
       in 4,334 cases and 4,428 handshakes, with no client broken, and the 14 tests of
       `HelloRetryRequest` that apply pass. Stage 1's explained failure
       `ClientAuthentication.serverSendsCertificateRequestWithNonZeroPostHandshakeAuthInHandshake`
       now finds no change of cipher before the client's flight in its 11 cases on P-256,
       which retry, so `anvil.py` accepts that text too. The run exited 1 on that text
       alone; its saved results, judged again with the new `anvil.py`, pass.

## Release strategy

Each landing is reviewed for soundness, as a security review, and waits for Keith's
word.

| # | Landing | Why here | Production lines |
| --- | --- | --- | --- |
| 1 | AES-128-GCM and the shared nonce, their vectors and the constant-time check | judged alone; nothing uses it | +1,030 (+1,100), from Spike A's 1,025, less what it repeats of ChaCha20's |
| 2 | P-256 key exchange, its vectors and the constant-time check | judged alone | +720 (+800), from Spike P's 757, less the function for the check alone, with the constants shared |
| 3 | The protocol: suites, groups, the retry for P-256, keys by suite; the recordings; TLS-Anvil; the README | Microsoft's sites fetch | +230 (+300) |

Until landing 3, the client offers what it offers today, so each can be backed out
alone. No seed rotation: `blorp/src` does not import these modules.

## Review

**Soundness, 2026-12-18** (Opus, as a security review): no blocker, 7 should-fixes and 8
nits, all taken but two follow-ups. The share is read by its group; `Sent` is a union;
one nonce serves both ciphers; OpenSSL's answer and the second hello's bytes test the new
path; KeyUpdate under AES has a test; chosen operands reach the field's rare paths; and
the scalar is the seed itself, without a loop that no test could reach.

**Landing 1, 2026-12-18** (Opus, as a security review): no blocker, 4 should-fixes and 5
nits. Its own 400 comparisons with OpenSSL agreed, every changed bit was refused, and two
leaks that the campaign did not try, branches in GHASH, each went more than one way.
Taken: `to_aes_key` takes the 32 bytes that TLS expands, as `to_iv` does, so landing 3 has
no None to handle, and no test helper can recurse forever; record numbers with bit 63
set; and these records. Not taken: the nonce's three words as a fixed record, since
ChaCha20 keeps them in a list too.

**Landing 2, 2026-12-18** (Opus, as a security review): no blocker, 2 should-fixes and 5
nits. It modelled the field's limbs line by line, checked the complete formulas against
the paper step by step, and read the compiled masks under Clang and GCC on arm64 and
amd64. Taken: the check now tries the test for 0 on numbers with leading zero bytes,
which caught a comparison with an early end that random secrets did not; the commit's
numbers; two of `_elliptic.brp`'s names private again; and two comments. Left as a
follow-up: R^2 and 1 as literal limbs.

## Handback

As TLS_PLAN's. Stop and ask if a suite's failure has no clear reading in the RFC, if a
computation cannot be written without a branch on a secret, if a session can be made
without `judged`, or if a line ceiling is passed.
