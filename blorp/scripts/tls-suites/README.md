# Public test suites for TLS

Our own tests would repeat our own misreadings of the specifications, so other
people's judge the client too ([`TLS_PLAN.md`](../../../docs/TLS_PLAN.md), "Test suites", and
[`CERTIFICATES_PLAN.md`](../../../docs/CERTIFICATES_PLAN.md), "Public test suites"). Run them
before a release, and after a change to the client's TLS:

```bash
blorp/scripts/tls-suites/run wycheproof VECTORS
```

```bash
blorp/scripts/tls-suites/run limbo LIMBO_JSON
```

```bash
blorp/scripts/tls-suites/run nist "$(go env GOROOT)/src/crypto/x509/testdata/nist-pkits"
```

```bash
blorp/scripts/tls-suites/run anvil
```

`run` exits 0 when every failure is one that is explained here, or in the two files of
differences, and fails as they say, and no test that applies was left out. Its output goes
to the ignored `build/tls-suites/`. `make test` does not run it.

## The suites

None is in this repository, and `run` downloads none.

| Suite | Version | Where |
| --- | --- | --- |
| Wycheproof | commit `cb2308fa39a7451e03405ef4796d62dc9924d82d` | `testvectors_v1` in github.com/C2SP/wycheproof, in one folder, `VECTORS`: `chacha20_poly1305_test.json`, `aes_gcm_test.json`, `x25519_test.json`, `ecdh_secp256r1_ecpoint_test.json`, `hkdf_sha256_test.json`, `hmac_sha256_test.json`, and the 26 that `FILES` in `signatures.py` names |
| x509-limbo, with BetterTLS | commit `068418658109075319b041766881190bc9e0c813` | `limbo.json` in github.com/C2SP/x509-limbo: 42 MB, with SHA-256 `4ef5dbe53e2289afa6b8705be0bcc3fa81850290218ab7d5fabfc1a391e58ad8` |
| NIST's path validation suite | the copy in Go 1.27.1 | `src/crypto/x509/testdata/nist-pkits` in Go's source, and so in an installed Go |
| TLS-Anvil | `sha256:7137ab5b38cde07c697b9950a55bb1361e367b67cb328a11f7581d6f9272042a` | `docker pull` of `ghcr.io/tls-attacker/tlsanvil@` and that digest: 352 MB, for amd64 |

## How they run

- **Wycheproof:** `wycheproof.brp` works out each answer inside a copy of the library,
  and `wycheproof.py` judges it. HKDF is written there over the library's HMAC, since
  the library has only the form that TLS uses. TLS's AES-GCM has a key of 16 bytes, a
  nonce of 12 and a tag of 16, so a vector of AES-GCM with another key, nonce or tag size
  does not apply, and is counted under the first of them that it misses. A P-256 share
  that TLS 1.3 cannot send, compressed or empty, does not apply either (RFC 8446, section
  4.2.8.2). Wycheproof writes a private key as DER writes a number, with a 0 before a top
  bit of 1 and without leading zeros; TLS's is 32 bytes, so it is padded or loses that 0.
- **Signatures and certificates:** `signatures.py` and `chains.py` write the vectors and
  the chains as lines for the program of our own `certificates` suite, which asks the
  library. This is the code that judges a server on Linux, and it is tried on macOS too.
- **Differences:** [`limbo_differences.txt`](limbo_differences.txt) and
  [`nist_differences.txt`](nist_differences.txt) name each chain that Blorp answers
  otherwise than its suite, under the reason. A new one fails the run, and so does one
  that is there and no longer differs.
- **TLS-Anvil** is a server in a container. It starts `anvil_client.brp`, which is one
  `send` of `network/http_client`, before each handshake.
- **The certificate:** Security cannot read the suite's, which breaks RFC 5280, and no
  root comes with it. `trusting_anvil.h` makes it readable and passes it by its name, so
  nothing here tests a certificate's dates, issuer or host: the `https` suite does.
  Security still checks every signature with the server's own key.
- **Split records:** the suite finds out with a TLS 1.2 handshake whether a client takes
  a message split across records. A client of TLS 1.3 alone always fails that, and every
  test then uses whole records. `SplitRecords.java` corrects the answer.
- **The client waits 20 seconds.** At 4, a client that ignored an alert and then ran out
  of time passed for one that had closed.

## Results

All under ASan and UBSan, on an M4 with macOS 26: TLS-Anvil on 2026-12-22, and the others
on 2026-12-16, then also on Ubuntu 26.04 for arm64 with GCC, with the same answers.

**Wycheproof's ciphers:** all 1,507 vectors that apply pass: 316 of ChaCha20-Poly1305, 67
of AES-128-GCM and 346 of P-256 key exchange (both on 2026-12-18, on macOS alone), 518 of
X25519, 86 of HKDF and 174 of HMAC. Nine more of ChaCha20-Poly1305 have a nonce that is
not 12 bytes, which the library's type cannot hold. Of AES-GCM's, 208 have a key of 24 or
32 bytes and 41 a nonce of another size; every tag in the file is 16 bytes. Of P-256's,
the 330 valid ones give the shared secret and the 16 invalid ones, points off the curve,
give none; 8 shares are compressed, the file's one acceptable vector among them, and one
is empty.

**Wycheproof's signatures:** all 6,804 that apply pass.

- The 1,607 valid ones are accepted, and the 4,831 invalid ones refused.
- 354 use parameters that no web certificate may have, such as a salt of another length or
  a key for PSS alone. All are refused, right or wrong.
- The suite lets 12 go either way: their padding lacks a `NULL`. Blorp refuses them, as
  RFC 8017's own check does (section 8.2.2), which makes the padding again with one.
- 120 more have a hash that no scheme here has, such as SHA-1.

**x509-limbo:** 9,725 of the 9,797 chains that apply get the suite's answer, its 14 real
sites among them.

- **Bad ones accepted: 58,** of which 15 need a revocation list and 2 a setting that Blorp
  lacks. The other 41 break a rule for who issues a certificate; Go accepts 39 of them,
  and OpenSSL 34. Blorp accepts none that both refuse.
- **Good ones refused: 14.** 9 of them are past the limits on a search, 3 are signed with
  ML-DSA, and 2 are authorities' certificates that may not serve.
- Left out: 10 of a client's certificate.

**NIST's suite:** 76 of 95 get the suite's answer. 5 of the 6 bad ones that Blorp accepts
need a revocation list, and the other has a mail address that is not allowed. The 13 good
ones that it refuses are signed with DSA, spell an issuer's name in two ways, or limit mail
and web addresses. The 154 about revocation and policies are left out.

**These three can fail.** Of 65 mistakes planted one at a time in what checks signatures
and certificates, 40 fail at least one of their cases. The others, such as a constraint
that cannot be read, are for our own `certificates` suite to catch.

**TLS-Anvil,** with each pair of parameters: 112 tests pass strictly and 3 do not, of the
115 that apply, in 4,334 cases and 4,428 handshakes, of which more than four in five split
the server's messages. 3,211 cases use AES-128-GCM and 856 ChaCha20-Poly1305; 3,363 use
P-256 and 749 X25519. The 14 tests of `HelloRetryRequest` that apply pass, in 654 cases,
and so do `KeyShare.rejectsPointsNotOnCurve` and `abortsWhenSharedSecretIsZero`, both of
`ComplianceRequirements`, and `RecordProtocol.invalidCiphertext`. No client crashed or
hung. The run took 56 minutes, with the Mac kept awake: one that slept froze.

| Test that fails | Why it may |
| --- | --- |
| `KeyUpdate.respondsWithValidKeyUpdate` | The client owes its own update only before its next data (RFC 8446, section 4.6.3), and sends none after its request. That request is sealed as the handshake ends, before the client reads again, so it may come after the server's update, under the old key. |
| `KeyUpdate.appDataUnderNewKeysSucceeds` | It waits for that update first. OpenSSL's server shows the rest, below. |
| `ClientAuthentication.serverSendsCertificateRequestWithNonZeroPostHandshakeAuthInHandshake` | The suite's fault: the request that it sends has an empty context, as it should. Our own suite has one with a context. |

**Not run,** of the tests for a TLS 1.3 client:

- `RecordLayer.interleaveRecords` and `zeroLengthRecord_ServerHello`: the suite has them
  off for every client. Our own suite has both.
- `ServerHello.testRandomDowngradeValue`,
  `SupportedVersions.legacyNegotiateUndefinedProtocolVersion` and
  `negotiateUnproposedOldProtocolVersion`,
  `HelloRetryRequest.helloRetryRequestsTls12CipherSuite`, and the five of
  `ServerKeyExchange`: they need a cipher of TLS 1.2.
- `CertificateVerify.selectLegacyECDSASignatureAlgorithm`,
  `EncryptedExtensions.invalidMaximumFragmentLength` and
  `unrequestedMaximumFragmentLength`, `PreSharedKeyExchangeModes.sendPSKModeExtension`,
  `PreSharedKey.isLastExtension`, `KeyShare.ffdheShareOutOfBounds`, the two of
  `ECPointFormatExtension`, and the two of `configuration_options`: they are about what
  the client does not offer.

**OpenSSL 3.6.5,** by hand, for what the suite left out: a retry with a cookie of 1, 32
and 255 bytes, three key updates inside a response, a request for a certificate, and
records of 512 bytes. All fetch.

**TLS-Anvil can fail.** A client with six faults planted fails for each: an extension
that was not asked for, a compression method, the server's Finished, a wrong signature, a
wrong tag (the wrong alert) and an alert after the handshake.
