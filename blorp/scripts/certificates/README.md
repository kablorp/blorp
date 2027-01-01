# What judges Blorp's certificate checks

These scripts make the data of the `certificates` suite in
`blorp/test/test_compile/fixtures/certificates/`, and time chains that a server could
send to make a client work hard. They need Python 3, Go and openssl 3.5 or later;
macOS's own `openssl` is another program. Run them after a change to what a certificate
must be, and read the changes that they make to the data.

| Script | Makes | Who judged it |
| --- | --- | --- |
| `signatures.py FOLDER` | `p256.txt`, `p384.txt`, `rsa.txt` | openssl |
| `claims.py FILE` | `claims.txt`: what servers may send, each line for one rule | the line itself; it fails if openssl and Go both refuse what Blorp is to accept, but for two claims that it names |
| `changes.py FILE` | `changes.txt`: one good claim with each field changed and signed again | Go, but for the 92 that it names |
| `numbers.py` | `NUMBERS_DIGEST` in `signature_cases.brp` | Python's integers |

`making.py` makes certificates, `claims_file.py` writes claims, and `verify.go` asks Go.
Every run makes new keys and throws them away.

## Timing hostile chains

Pure code cannot be interrupted, so the search for a root is bounded by what it costs.
After a change to those bounds, or to the arithmetic, build the suite's program as a
user's would be and time it:

```bash
make -C blorp test-target-e2e TARGET_E2E_SUITES=certificates
```

```bash
cc -std=c11 -w -O2 blorp/build/e2e-binaries/certificates.normal.c -o blorp/build/certificates-O2 -lm -lpthread
```

```bash
cc -std=c11 -w -O0 blorp/build/e2e-binaries/certificates.normal.c -o blorp/build/certificates-O0 -lm -lpthread
```

```bash
python3 blorp/scripts/certificates/hostile.py blorp/build/certificates-O2 blorp/build/certificates-O0
```

None may take over 0.1 s at `-O2` or 2 s at `-O0` on an idle M4. On 2026-12-15, with
other work running, the slowest took 52 ms and 1.2 s.
