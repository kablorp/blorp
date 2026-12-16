# Public test suites for TLS

Our own tests would repeat our own misreadings of the specifications, so other
people's judge the client too ([`TLS_PLAN.md`](../../TLS_PLAN.md), "Test suites"). Run
both before a release, and after a change to the client's TLS:

```bash
blorp/scripts/tls-suites/run wycheproof VECTORS
```

```bash
blorp/scripts/tls-suites/run anvil
```

`run` exits 0 when every failure is one that this file explains and fails as it says
here, and no test that applies was left out. Its output goes to the ignored
`build/tls-suites/`. `make test` does not run it.

## The suites

Neither is in this repository, and `run` downloads neither.

| Suite | Version | Where |
| --- | --- | --- |
| Wycheproof | commit `cb2308fa39a7451e03405ef4796d62dc9924d82d` | `chacha20_poly1305_test.json`, `x25519_test.json`, `hkdf_sha256_test.json` and `hmac_sha256_test.json` from `testvectors_v1` in github.com/C2SP/wycheproof, in one folder, `VECTORS` |
| TLS-Anvil | `sha256:7137ab5b38cde07c697b9950a55bb1361e367b67cb328a11f7581d6f9272042a` | `docker pull` of `ghcr.io/tls-attacker/tlsanvil@` and that digest: 352 MB, for amd64 |

## How they run

- **Wycheproof:** `wycheproof.brp` works out each answer inside a copy of the library,
  and `wycheproof.py` judges it. HKDF is written there over the library's HMAC, since
  the library has only the form that TLS uses.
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

## Results of 2026-12-15

Both under ASan and UBSan, on an M4 with macOS 26.

**Wycheproof:** all 1,094 vectors that apply pass: 316 of ChaCha20-Poly1305, 518 of
X25519, 86 of HKDF and 174 of HMAC. Nine more have a nonce that is not 12 bytes, which
the library's type cannot hold.

**TLS-Anvil,** with each pair of parameters: 97 tests pass strictly and 6 do not, in
3,791 cases, of which four in five split the server's messages. No client crashed or
hung.

| Test that fails | Why it may |
| --- | --- |
| `ComplianceRequirements.supportsAes128GcmSha256` | left out until stage 3 (T3) |
| `ComplianceRequirements.supportsSecp256r1` | left out until stage 3 (T3) |
| `KeyUpdate.respondsWithValidKeyUpdate` | The client owes its own update only before its next data (RFC 8446, section 4.6.3), and sends none after its request. |
| `KeyUpdate.appDataUnderNewKeysSucceeds` | It waits for that update first. OpenSSL's server shows the rest, below. |
| `ClientAuthentication.serverSendsCertificateRequestWithNonZeroPostHandshakeAuthInHandshake` | The suite's fault: the request that it sends has an empty context, as it should. Our own suite has one with a context. |
| `RecordProtocol.invalidCiphertext` | The suite's fault: it throws before it connects. `invalidAuthTag` passes, and our own suite changes every byte. |

**Not run,** of the tests for a TLS 1.3 client:

- `HelloRetryRequest`, 11 tests, and `KeyShare.ffdheShareOutOfBounds` and
  `rejectsPointsNotOnCurve`: they need a second cipher or group (stage 3).
- `RecordLayer.interleaveRecords` and `zeroLengthRecord_ServerHello`: the suite has them
  off for every client. Our own suite has both.
- `ServerHello.testRandomDowngradeValue`,
  `SupportedVersions.legacyNegotiateUndefinedProtocolVersion` and
  `negotiateUnproposedOldProtocolVersion`, and the five of `ServerKeyExchange`: they need
  a cipher of TLS 1.2.
- `CertificateVerify.selectLegacyECDSASignatureAlgorithm`,
  `EncryptedExtensions.invalidMaximumFragmentLength` and
  `unrequestedMaximumFragmentLength`, `PreSharedKeyExchangeModes.sendPSKModeExtension`,
  `PreSharedKey.isLastExtension`, the two of `ECPointFormatExtension`, and the two of
  `configuration_options`: they are about what the client does not offer.

**OpenSSL 3.6.5,** by hand, for what the suite left out: a retry with a cookie of 1, 32
and 255 bytes, three key updates inside a response, a request for a certificate, and
records of 512 bytes. All fetch.

**The suite can fail.** A client with six faults planted fails for each: an extension
that was not asked for, a compression method, the server's Finished, a wrong signature, a
wrong tag (the wrong alert) and an alert after the handshake.
