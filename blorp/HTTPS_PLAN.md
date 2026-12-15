# HTTPS for the client, on macOS

Status: dropped on 2026-12-15, and not to land. A check against the TLS
specifications found faults inside Secure Transport that our code cannot repair.
[`TLS_PLAN.md`](TLS_PLAN.md) is TLS 1.3 in Blorp instead, and keeps this plan's
rules for judging a certificate. It is built on the local branch
`claude/https-macos`. It was landing 5 of
[`HTTP_CLIENT_PLAN.md`](HTTP_CLIENT_PLAN.md), whose HC1 (b) Keith approved on
2026-12-14. A security review found one blocker, in the order of the certificate
check; its fixes are in ("Review").

## Problem

`http.get` of an `https` URL gives `HttpsUnavailable`. Of 26 well-known sites
that answered over plain HTTP, 19 only redirected to `https`, so most of the
web is out of reach.

## Background

- **No third-party code,** only the platform's own interfaces
  (`LIBRARY_DOMAINS_PLAN.md`, LD3 as amended). Secure Transport is Apple's. It
  is deprecated since 10.15, and stops at TLS 1.2.
- **On Linux** the same program gives `HttpsUnavailable`, until TLS is written
  in Blorp.
- **The client keeps to one exchange per connection,** so a session serves one
  request and one response.

## Proposed solution

### The engine touches no socket

Secure Transport does its input and output through two callbacks. Ours only
read and write buffers in memory. Blorp moves the bytes, with the `tcp.receive`
and `tcp.send` it has:

```c
static OSStatus blorp_tls_read(SSLConnectionRef connection,void *bytes,size_t *length){
struct blorp_tls_session *const self=(struct blorp_tls_session *)(uintptr_t)connection;
const size_t held=self->in.end-self->in.start;
const size_t taken=held<*length?held:*length;
memcpy(bytes,self->in.bytes+self->in.start,taken);
self->in.start+=taken;
if(self->in.start==self->in.end)self->in.start=self->in.end=0;
const int whole=taken==*length;
*length=taken;
return whole?noErr:self->ended?errSSLClosedNoNotify:errSSLWouldBlock;
}
```

- **Every wait on the network is TCP's own,** with its deadline and cancel. The
  certificate check is the one other wait (below).
- **The input buffer is bounded.** Blorp feeds it only when the engine has read
  it empty, so it holds one receive, at most 64 KiB.
- **The handshake runs on the carrier.** A step took at most 4.8 ms in the
  probes. A server that sent 12.5 MB of certificates held it for 135 ms, so a
  handshake may receive at most 128 KiB, or it is `HandshakeFailed`.
- **The shape survives a change of engine.** TLS in Blorp would take bytes and
  give bytes too.

**Rejected:** callbacks that read the socket. They would wait inside Secure
Transport, where neither our deadline nor our cancel reaches.

### Checking the certificate

The session stops when the server's certificate arrives
(`kSSLSessionOptionBreakOnServerAuth`), and we evaluate it ourselves:

```c
static int blorp_tls_is_trusted(SecTrustRef trust,const char *host,size_t length,CFErrorRef *error){
CFStringRef name=memchr(host,0,length)!=NULL?NULL:CFStringCreateWithBytes(NULL,(const UInt8 *)host,(CFIndex)length,kCFStringEncodingASCII,false);
SecPolicyRef policy=name==NULL?NULL:SecPolicyCreateSSL(true,name);
const int trusted=policy!=NULL&&SecTrustSetPolicies(trust,policy)==errSecSuccess&&SecTrustSetNetworkFetchAllowed(trust,false)==errSecSuccess&&SecTrustEvaluateWithError(trust,error);
if(policy!=NULL)CFRelease(policy);
if(name!=NULL)CFRelease(name);
return trusted;
}
```

- **Null refuses, in the code.** `SecPolicyCreateSSL(true,NULL)` checks no name
  at all: in a probe it trusted `good.test`'s certificate for `evil.test`. Such
  a refusal leaves `error` null, which `CFErrorGetCode` would crash on.
- **It never fetches.** A fetch would be a wait with no deadline, and would
  tell a third party what the program visits. So a server that leaves out an
  intermediate certificate is refused, though macOS's `curl` accepts it. The
  error says that the server's chain may be incomplete.
- **It can be left.** It asks a system service, which could stall, and no call
  takes a timeout. So it runs as a name's lookup does: on a detached thread,
  with a record the two halves share, which the last to leave frees. The record
  has its own copy of the host, and the reference that `SSLCopyPeerTrust` gave.
  The waiter leaves at the deadline or a cancel, and the session has then
  failed. It took 1 to 24 ms, and at most 175 ms for hostile chains.
  The lookup's thread start is the second in the runtime, and this would be the
  third, so this landing makes them one fragment.
- **An address** is checked against the certificate's addresses, and is not
  sent as a server name (RFC 6066, section 3). The sent name has no trailing
  dot, and an IPv6 address has lost its URL's brackets.

**Secure Transport does not keep the order, so we do.** After it stops for the
check, its next call goes on, checked or not. In a probe, `SSLWrite` with no
check sent the request to the wrong host. Two things hold it, each enough alone:
- **The session's C record has a state:** new, shaking hands, trusted, or
  failed. Only a new session starts a handshake, so a second connection can
  never take over the first one's trust. Only a check that passed makes it
  trusted. Sending and receiving refuse any other state, as does a handshake
  that ends with no check. Failed is final.
  Every setup call's result is tested, since one ignored failure to set the
  break would skip the check.
- **The type in Blorp:** `send` and `receive` take a `SecureSession`, and only a
  finished handshake lends one.

**There is no switch to turn this off.** A developer whose local server has its
own certificate adds it to the keychain, and the README says how.

### What it accepts

TLS 1.2 only, with the six suites that have forward secrecy and authenticated
encryption (ECDHE with AES-GCM or ChaCha20-Poly1305). Secure Transport's own
list still accepted 3DES. The six reached 28 of the 30 sites. Of the other two,
one has an expired certificate, and one did not accept the connection.

### How a reply ends

Only `errSSLClosedGraceful` is an end. A server that closed without TLS's
closing message gave `errSSLClosedAbort`, and one that cut a record short gave
`errSSLClosedNoNotify`, so every other code is `CutOff`. A read can give bytes
together with a code, so the bytes are delivered first and the code at the next
read:
- A body with a length, or in chunks, ends by its own framing. Four of the 28
  sites never sent the closing message, and their replies are whole.
- A body that runs until the close is `Closed` unless the message came.
  Otherwise anyone on the path could shorten it unseen.
- **A renegotiation is `CutOff`.** A server can start one, whatever the options
  say. It shows as a read that wants more bytes while it has some to send, or as
  a second stop for a certificate. Nothing the client does needs one.

### In Blorp

`network/_tls.brp`, internal, lends a session as `tcp` lends a connection:

```blorp
-- A TLS session that has not met a server yet.
resource union Session:
    private Underlying(Int)


-- A session whose server's certificate was checked against its host.
resource union SecureSession:
    private Underlying(Int)


-- Opens a session for `host` and closes it when `body` returns. It reaches no
-- network, so a platform without TLS fails before any lookup.
func with_session(
    host: String,
    body: scoped (Session) -> Result[t, e],
    on_error: pure (TlsError) -> e
) -> Result[t, e]


-- Shakes hands over `connection`, checks the certificate, and lends the session.
func with_secure_session(
    session: Session,
    connection: Connection,
    deadline: Duration,
    body: scoped (SecureSession) -> Result[t, e],
    on_error: pure (TlsError) -> e
) -> Result[t, e]


func send(
    session: SecureSession,
    connection: Connection,
    data: Bytes,
    deadline: Duration
) -> Result[Void, TlsError]


-- As `tcp.receive`, with the bytes decrypted. `timeout` covers the whole call,
-- however many arrivals a record takes.
func receive(
    session: SecureSession,
    connection: Connection,
    timeout: Duration
) -> Result[Received, TlsError]
```

- **The connection goes beside the session,** since a resource cannot be stored
  in another. Bytes encrypted for one server mean nothing to any other.
- **One session is enough,** though a host may have several addresses: after a
  connection opens, no other address is tried.
- **`network/_reading`** takes its receive step as a lent closure, so that one
  loop serves both. A probe ran this shape:

```blorp
func receive_until_read(
    receive: scoped (Duration) -> Result[Received, f],
    received: Bytes,
    start: Int,
    deadline: Duration,
    step: pure (Bytes, Int, Int) -> ReadOutcome[t, g]
) -> Result[Reading[t, g], f]
```

- **A send goes in slices of 64 KiB,** each encrypted and sent before the next,
  so a large body is never held twice.
- **The handle** is the address of the session's C record. A resource cannot
  leave its scope or enter a concurrent task, and only this module makes one.

**`HttpError` gains two:**

```blorp
    -- The server's certificate was refused, so nothing was sent.
    CertificateRefused(CertificateFault)
    -- No version or cipher in common, or the server gave up.
    HandshakeFailed


fixed union CertificateFault:
    Expired
    WrongName
    Revoked
    -- No path to a root this machine trusts.
    Untrusted
    OtherCertificateFault(Int)
```

A chain with a missing issuer (`errSecCreateChainFailed`) is `Untrusted`. Each
has a message that says what to check. `Expired` also covers a certificate
not yet valid, and names the machine's clock as a possible cause.

### Linking

A program that reaches `network/_tls` needs `-framework Security` and
`-framework CoreFoundation` on macOS. `LinkRequirements` gains `tls`, and the C
says so in its first lines, as audio's does. `network/http_client` reaches it,
so every program that fetches needs them on macOS, and `blorp run` passes them.

## Evidence

Probes in C, 2026-12-14, macOS arm64, with this design's engine:

| Server | Result |
| --- | --- |
| 30 well-known sites | 28 fetched, 1 expired, 1 did not connect |
| `1.1.1.1`, by address | fetched |
| expired, wrong host, self-signed, untrusted root, missing intermediate | refused, each with its own code |
| revoked | refused (curl fetched it) |
| TLS 1.0, TLS 1.1, RC4, 3DES, NULL, CBC, 1024-bit DH, static RSA | no handshake |

It also compiled with GCC 16, and fetched `example.com`.

## Scope and non-goals

**Not here:** servers, client certificates, TLS 1.3, HTTP/2, session
resumption, certificate pinning, a custom set of roots.

## Risks and unknowns

- **Apple may remove Secure Transport.** Then Network.framework, or TLS in
  Blorp, replaces one module.
- **Some sites may come to need TLS 1.3.** They will give `HandshakeFailed`,
  whose message says that this client stops at 1.2.
- **Revocation** is known only from what the system holds already, since
  nothing is fetched.

## Testing

- **A C suite** for the engine, on macOS, against a local server with
  certificates made for the test. The suite renames `SecTrustEvaluateWithError`
  to add the test's root with `SecTrustSetAnchorCertificates` and then make the
  real call, so names and dates are truly judged and the keychain is untouched.
  It covers:
  - the right name, a wrong one, an expired certificate, an address, a NUL in
    the name, and each setup call failing;
  - sending and receiving before the check, and after one that failed, and a
    second handshake on one session;
  - the endings, bytes that come with a code, and a renegotiation;
  - a handshake and a body record that arrive one byte at a time, against the
    deadline; too large a handshake; a check that never returns;
  - 1,000 sessions, whose memory must not grow. ASan finds no leaks on macOS,
    and `BLORP_LEAK_CHECK` counts only Blorp's own allocations.
- **An e2e case** with no renaming: against the same server, `http.get` is
  `CertificateRefused(Untrusted)`, and the server has seen no request byte.
- **On Linux,** the same program gives `HttpsUnavailable`, with no lookup made.
- **Bites,** each of which must fail a named test: skip the check; give the
  policy no name; ignore the break's result; treat `errSSLClosedAbort` as an
  end; start the timeout again at each arrival.

No suite asks a public site.

## Acceptance criteria

- [ ] The suites above pass, under ASan and with
  `BLORP_LEAK_CHECK=strict`, and each bite fails.
- [ ] By hand: `links.brp` fetches at least 27 of the 30 sites, and follows a
  redirect from `http` to `https`.
- [ ] By hand: each bad certificate in the table gives its own
  `CertificateFault`, and each old protocol or cipher gives `HandshakeFailed`.
- [ ] A program that does not fetch emits the same C as before.
- [ ] Production lines: at most +800, estimated, so a trigger for an audit.
- [ ] The README says that HTTPS is macOS only, and why.

## Review

Security (2026-12-14, with probes against a local server): 1 blocker, 6
should-fixes, 7 nits, all taken.
- **The blocker:** this plan had said that Secure Transport sends nothing before
  the certificate is checked. It does.
- **The rest that changed the design:** a null name that trusted any host, a
  check with no deadline, a timeout that each arrival could restart,
  renegotiation, and tests that would have missed a dropped name check.
- **Held up:** names and addresses of every form, altered certificate messages,
  the endings, no fetching, and the handle.
- **A second look at the fixes** found the blocker closed, and added the `new`
  state, the null error and the rule for a renegotiation. Leaving the check
  early was clean in 900 sessions under each of ThreadSanitizer and ASan.
- **Not checked:** a trust service that stalls, the engine on Blorp's own
  fibers, and other versions of macOS.

## Handback

As `HTTP_CLIENT_PLAN.md`'s. Stop and ask if a session needs its own thread, if
the check can pass by a second path, or if a site fails that `curl` fetches with
TLS 1.2, for any reason but an incomplete chain.
