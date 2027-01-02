#!/usr/bin/env bash
# Exercise bootstrap transport and make recipes without a real compiler.
set -euo pipefail

repo_root=$(cd "$(dirname "$0")/../../.." && pwd -P)
scratch=$(mktemp -d "${TMPDIR:-/tmp}/blorp bootstrap.XXXXXX")
trap 'chmod -R u+w "$scratch"; rm -rf "$scratch"' EXIT
fixture="$scratch/repo with spaces"
tools="$scratch/fake tools"
mkdir -p "$fixture/scripts" "$fixture/blorp/scripts" "$fixture/blorp/standard_library" \
	"$fixture/packages/postgres" "$fixture/packages/routing" "$fixture/packages/yaml" "$tools"
fixture=$(cd "$fixture" && pwd -P)
cp "$repo_root/blorp/Makefile" "$fixture/blorp/Makefile"
# The embedded library's generator source and one library file: the fake seed
# "compiles" the first and the file target's prerequisites name the second.
printf '%s\n' '# stub generator' >"$fixture/blorp/scripts/embed_library.brp"
printf '%s\n' '-- stub library file' >"$fixture/blorp/standard_library/stub.brp"
if [ -f "$repo_root/scripts/blorp-compiler-bootstrap" ]; then
	cp "$repo_root/scripts/blorp-compiler-bootstrap" "$fixture/scripts/"
fi
cp "$repo_root/scripts/cached-link" "$fixture/scripts/"
# The recipes build without a cache or link-time optimization unless a test
# asks for one.
unset BLORP_LINK_CACHE BLORP_LINK_TOOLCHAIN TEST_COMPILER_LTO_FLAGS
resolver="$fixture/scripts/blorp-compiler-bootstrap"
passed=0
fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }
pass() { passed=$((passed + 1)); printf 'PASS: %s\n' "$*"; }
sha256_file() {
	if command -v shasum >/dev/null 2>&1; then
		shasum -a 256 "$1" | awk '{print $1}'
	else
		sha256sum "$1" | awk '{print $1}'
	fi
}

export TEST_SEED_LOG="$scratch/seed.log" TEST_CC_LOG="$scratch/cc.log"
export TEST_DRIVER_LOG="$scratch/driver.log" TEST_DRIVER_ARGS="$scratch/driver.args"
export TEST_PACKAGES_LOG="$scratch/packages.log"
export TEST_CC_ARGS="$scratch/cc-args" TEST_COMPILER_ARGS="$scratch/compiler.args"
export TEST_DOWNLOAD_LOG="$scratch/download.log" TEST_BAD_EXEC_LOG="$scratch/bad-exec.log"
export TEST_SEED="$scratch/seed payload" TEST_DOWNLOAD_MODE=good
export TEST_OS=Linux TEST_ARCH=x86_64
export BLORP_COMPILER_BOOTSTRAP_CACHE_DIR="$scratch/cache with spaces"
cat >"$TEST_SEED" <<'SH'
#!/usr/bin/env bash
set -euo pipefail
printf 'cwd:%s\0' "$PWD" >>"$TEST_SEED_LOG"
for argument in "$@"; do printf 'arg:%s\0' "$argument" >>"$TEST_SEED_LOG"; done
printf 'seed\n' >>"$TEST_CC_LOG"
if [ "${1:-}" = compile ]; then
	while [ $# -gt 0 ]; do
		if [ "$1" = -o ]; then printf '/* fake generated C */\n' >"$2"; fi
		shift
	done
fi
SH
chmod +x "$TEST_SEED"
cat >"$tools/uname" <<'SH'
#!/usr/bin/env bash
case "$1" in -s) echo "$TEST_OS";; -m) echo "$TEST_ARCH";; *) exit 2;; esac
SH
cat >"$tools/curl" <<'SH'
#!/usr/bin/env bash
set -euo pipefail
printf '%s\n' "$2" >>"$TEST_DOWNLOAD_LOG"
[ "$TEST_DOWNLOAD_MODE" != offline ] || exit 22
[ "$1" = -fsSL ] && [ "$3" = -o ] || exit 23
if [ "$TEST_DOWNLOAD_MODE" = bad ]; then
	printf '#!/usr/bin/env bash\necho BAD_EXEC >>"$TEST_BAD_EXEC_LOG"\n' >"$4"
else
	cp "$TEST_SEED" "$4"
fi
SH
cat >"$tools/fake cc" <<'SH'
#!/usr/bin/env bash
set -euo pipefail
printf '%s\0' "$@" >>"$TEST_CC_ARGS"
mode=example
output=
input=
while [ $# -gt 0 ]; do
	case "$1" in
		-DBLORP_MEMORY_DIAGNOSTICS=*) mode="${1#*=}";;
		-o) output="$2"; shift;;
		*.c) input="$1";;
	esac
	shift
done
[ -n "$input" ] && [ -s "$input" ] || exit 24
printf 'link:%s\n' "$mode" >>"$TEST_CC_LOG"
if [ "${TEST_CC_STATUS:-0}" -ne 0 ]; then exit "$TEST_CC_STATUS"; fi
case "$input" in
	*/self-hosted-tests/driver/driver.c)
		cat >"$output" <<'SEED'
#!/usr/bin/env bash
set -euo pipefail
printf 'driver:%s:%s:%s\n' "$1" "${BLORP_LEAK_CHECK:-unset}" "$PWD" >>"$TEST_DRIVER_LOG"
(IFS='|'; printf '%s\n' "$*") >>"$TEST_DRIVER_ARGS"
if [ -n "${TEST_DRIVER_FAILING_SHARD:-}" ] && [ "${2:-}" = "$TEST_DRIVER_FAILING_SHARD" ]; then
	echo "shard $2 failed"
	exit 44
fi
exit "${TEST_DRIVER_STATUS:-0}"
SEED
		;;
	*)
		cat >"$output" <<'SEED'
#!/usr/bin/env bash
set -euo pipefail
printf 'built\n' >>"$TEST_CC_LOG"
if [ "$#" = 2 ] && [ -d "$1" ]; then
	# The generator: embed_library LIBRARY_ROOT OUTPUT.
	printf '%s\n' '-- fake embedded library' >"$2"
fi
if [ "${1:-}" = compile ]; then
	printf 'compiler:%s\n' "${BLORP_LEAK_CHECK:-unset}" >>"$TEST_COMPILER_ARGS"
	printf '%s\n' "$*" >>"$TEST_COMPILER_ARGS"
	if [ "${TEST_DRIVER_COMPILE_STATUS:-0}" -ne 0 ]; then exit "$TEST_DRIVER_COMPILE_STATUS"; fi
	while [ $# -gt 0 ]; do
		if [ "$1" = -o ]; then printf '/* fake fixture C */\n' >"$2"; fi
		shift
	done
fi
if [ "${1:-}" = test ]; then
	(IFS='|'; printf 'packages:%s:%s:%s\n' "${BLORP_LEAK_CHECK:-unset}" "$PWD" "$*") >>"$TEST_PACKAGES_LOG"
fi
SEED
		;;
esac
# Names the link's mode in the binary, so a test can tell which build a target ran.
printf '# memory diagnostics: %s\n' "$mode" >>"$output"
chmod +x "$output"
SH
chmod +x "$tools/"*
export PATH="$tools:$PATH"
commit=0123456789abcdef0123456789abcdef01234567
# The release family the resolver accepts, its seed_release_family.
family=blorp
tag=$family-seed-0123456789ab
digest=$(sha256_file "$TEST_SEED")
manifest="$fixture/blorp/bootstrap.env"
write_manifest() {
	cat >"$manifest" <<EOF
BLORP_BOOTSTRAP_FORMAT=1
BLORP_BOOTSTRAP_REPO=kablorp/blorp
BLORP_BOOTSTRAP_TAG=$tag
BLORP_BOOTSTRAP_SOURCE_COMMIT=$commit
BLORP_BOOTSTRAP_SHA256_AARCH64_APPLE_DARWIN=$digest
BLORP_BOOTSTRAP_SHA256_X86_64_UNKNOWN_LINUX_GNU=$digest
BLORP_BOOTSTRAP_SHA256_AARCH64_UNKNOWN_LINUX_GNU=$digest
EOF
}
write_manifest

expect_failure() {
	local message="$1"
	shift
	if "$@" >"$scratch/stdout" 2>"$scratch/stderr"; then
		fail "expected rejection: $message"
	fi
	grep -Fq "$message" "$scratch/stderr" || fail "missing diagnostic: $message"
}
downloads() { wc -l <"$TEST_DOWNLOAD_LOG" | tr -d ' '; }

if ! "$resolver" --print-path >"$scratch/path" 2>"$scratch/stderr"; then
	cat "$scratch/stderr" >&2
	fail 'cold verified seed resolves'
fi
resolved=$(cat "$scratch/path")
[ -x "$resolved" ] && cmp -s "$resolved" "$TEST_SEED" || fail 'resolved seed bytes'
[ "$(downloads)" = 1 ] || fail 'one cold download'
grep -Fxq "https://github.com/kablorp/blorp/releases/download/$tag/$family-x86_64-unknown-linux-gnu" "$TEST_DOWNLOAD_LOG" || fail 'asset URL'
[ ! -e "$TEST_SEED_LOG" ] || fail 'print-path ran seed'
pass 'cold verified seed resolves without execution'

"$resolver" --print-path >"$scratch/path"
[ "$(downloads)" = 1 ] || fail 'warm cache downloaded'
pass 'warm verified cache avoids transport'

printf corrupt >"$resolved"
"$resolver" --print-path >"$scratch/path"
cmp -s "$resolved" "$TEST_SEED" || fail 'corrupt cache survived'
[ "$(downloads)" = 2 ] || fail 'corrupt cache was not rehashed'
pass 'corrupt cached bytes are replaced by verified download'

rm "$resolved"
TEST_DOWNLOAD_MODE=bad expect_failure 'checksum' "$resolver" argument
[ ! -e "$resolved" ] && [ ! -e "$TEST_SEED_LOG" ] && [ ! -e "$TEST_BAD_EXEC_LOG" ] || fail 'unverified execution or install'
pass 'bad downloaded bytes never install or execute'
TEST_DOWNLOAD_MODE=offline expect_failure "could not download seed $tag" "$resolver" argument
grep -Fq 'check out a newer revision' "$scratch/stderr" || fail 'missing way out of a failed download'
[ ! -e "$resolved" ] || fail 'failed download installed a seed'
pass 'a failed download names the seed and the way out'
"$resolver" --print-path >"$scratch/path"

chmod -R a-w "$BLORP_COMPILER_BOOTSTRAP_CACHE_DIR"
TEST_DOWNLOAD_MODE=offline "$resolver" --print-path >"$scratch/path"
chmod -R u+w "$BLORP_COMPILER_BOOTSTRAP_CACHE_DIR"
cmp -s "$scratch/path" <(printf '%s\n' "$resolved") || fail 'readonly cache path changed'
pass 'read-only offline valid cache remains usable'

mkdir -p "$scratch/elsewhere"
elsewhere=$(cd "$scratch/elsewhere" && pwd -P)
(
	cd "$elsewhere"
	"$resolver" -- 'two words' '' '*literal*' $'line\nbreak'
)
printf 'cwd:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0' "$elsewhere" 'two words' '' '*literal*' $'line\nbreak' >"$scratch/expected"
cmp -s "$TEST_SEED_LOG" "$scratch/expected" || fail 'argv or caller cwd changed'
pass 'argv including empty and newline values survives from another cwd'

before=$(downloads)
identity=$(TEST_DOWNLOAD_MODE=offline "$resolver" --print-id)
[ "$identity" = "kablorp/blorp $tag $commit" ] || fail 'manifest identity'
[ "$(downloads)" = "$before" ] || fail 'print-id downloaded'
pass 'print-id reports validated immutable identity without transport'

for target in 'Darwin arm64 aarch64-apple-darwin' 'Linux aarch64 aarch64-unknown-linux-gnu' 'Linux arm64 aarch64-unknown-linux-gnu'; do
	read -r TEST_OS TEST_ARCH triple <<<"$target"
	export TEST_OS TEST_ARCH
	"$resolver" --print-path >"$scratch/path"
	case "$(cat "$scratch/path")" in *"/$triple/"*) ;; *) fail 'target-specific cache';; esac
	grep -Fq "/$family-$triple" "$TEST_DOWNLOAD_LOG" || fail 'platform asset'
done
export TEST_OS=Darwin TEST_ARCH=x86_64
expect_failure 'Unsupported Blorp bootstrap target' "$resolver" --print-path
export TEST_OS=Linux TEST_ARCH=x86_64
pass 'three supported platform assets and unsupported platform rejection'

# Manifest values are authoritative even when similarly named env vars exist.
BLORP_BOOTSTRAP_TAG=latest BLORP_BOOTSTRAP_REPO=hostile/repo \
	BLORP_COMPILER_BOOTSTRAP_REPO=hostile/repo "$resolver" --print-id >"$scratch/id"
[ "$(cat "$scratch/id")" = "kablorp/blorp $tag $commit" ] || fail 'ambient release override'
pass 'ambient release variables cannot override the manifest'

sed 's/FORMAT=1/FORMAT=2/' "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure 'unsupported format' "$resolver" --print-id
pass 'unsupported manifest format rejects'
write_manifest
sed "s/$tag/latest/" "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure 'immutable' "$resolver" --print-id
pass 'mutable release tag rejects'
write_manifest
# The resolver accepts one release family, never both: the other spelling rejects.
other_family=blorp
[ "$family" != blorp ] || other_family=blorp2
sed "s/$tag/$other_family-seed-0123456789ab/" "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure "tag must be immutable $family-seed-<12hex>" "$resolver" --print-id
pass 'only the resolver release family is accepted'
write_manifest
sed "s/$commit/ffffffffffffffffffffffffffffffffffffffff/" "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure 'does not match' "$resolver" --print-id
pass 'tag and full source commit must agree'
write_manifest
sed "s/$commit/0123456789ab/" "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure 'full source commit' "$resolver" --print-id
pass 'short source commit rejects'
write_manifest
sed 's|REPO=kablorp/blorp|REPO=../bad/repo|' "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure 'repository' "$resolver" --print-id
pass 'invalid release repository rejects'
write_manifest
sed "s/$digest/not-a-digest/g" "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure 'SHA-256' "$resolver" --print-id
pass 'malformed digests reject before any transport'
write_manifest
grep -v 'AARCH64_UNKNOWN_LINUX_GNU' "$manifest" >"$scratch/invalid"
cp "$scratch/invalid" "$manifest"
expect_failure 'missing BLORP_BOOTSTRAP_SHA256_AARCH64_UNKNOWN_LINUX_GNU' "$resolver" --print-id
pass 'every platform digest is required'
write_manifest
printf 'UNKNOWN_FIELD=1\n' >>"$manifest"
expect_failure 'unknown field' "$resolver" --print-id
pass 'unknown manifest field rejects'
write_manifest
printf 'BLORP_BOOTSTRAP_FORMAT=1\n' >>"$manifest"
expect_failure 'duplicate field' "$resolver" --print-id
pass 'duplicate manifest field rejects'
write_manifest
printf 'BLORP_BOOTSTRAP_FORMAT =1\n' >>"$manifest"
expect_failure 'invalid field' "$resolver" --print-id
pass 'malformed assignment rejects'
write_manifest
mv "$manifest" "$scratch/manifest"
"$resolver" --help >"$scratch/help"
grep -Fq -- '--print-path' "$scratch/help" || fail 'help unavailable without pin'
expect_failure 'manifest is missing' "$resolver" --print-path
mv "$scratch/manifest" "$manifest"
pass 'help works before publication and missing manifest has useful error'

# Running the seed names it on stderr: downloaded the first time, cached after.
rm -rf "$BLORP_COMPILER_BOOTSTRAP_CACHE_DIR"
"$resolver" version >"$scratch/stdout" 2>"$scratch/stderr"
[ "$(cat "$scratch/stderr")" = "Blorp bootstrap: seed $tag (downloaded)" ] || fail 'downloaded seed line'
"$resolver" version >"$scratch/stdout" 2>"$scratch/stderr"
[ "$(cat "$scratch/stderr")" = "Blorp bootstrap: seed $tag (cached)" ] || fail 'cached seed line'
[ ! -s "$scratch/stdout" ] || fail 'seed line leaked to stdout'
"$resolver" --print-path 2>&1 >/dev/null | cmp -s - /dev/null || fail 'print-path is not silent on stderr'
pass 'running the seed prints its tag and source to stderr only'
# The fake seed logged these runs' arguments; the Makefile checks below compare
# that log from empty.
: >"$TEST_SEED_LOG"

# Only fake seed/CC execute in these Makefile behavior checks.
: >"$TEST_CC_LOG"
: >"$TEST_CC_ARGS"
: >"$TEST_SEED_LOG"
make -s -C "$fixture/blorp" -j compiler test-compiler BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'parallel requested build targets'; }
# The seed builds the embedded-library generator (and the fake cc links it with
# no diagnostics flag, hence "link:example"), the generator runs once ("built"),
# and only then does the seed generate the compiler. compiler links the blorp
# command and the test compiler; test-compiler links the test compiler again.
printf 'seed\nlink:example\nbuilt\nseed\nlink:0\nlink:1\nlink:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || fail 'generation/link ordering or diagnostic modes'
[ -s "$fixture/blorp/build/generated/embedded_library.brp" ] || fail 'generator did not write the embedded library module'
printf 'cwd:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0' "$fixture/blorp" \
	compile --program embed_library --library-root standard_library -o build/generated/embed_library.c \
	>"$scratch/expected"
printf 'cwd:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0arg:%s\0' "$fixture/blorp" \
	compile --program blorp --library-root standard_library -o build/blorp.c >>"$scratch/expected"
cmp -s "$TEST_SEED_LOG" "$scratch/expected" || fail 'make seed CLI or generation count'
printf '%s\0' -O1 build/generated/embed_library.c -o build/generated/embed_library -lm -lpthread \
	-O2 -DBLORP_MEMORY_DIAGNOSTICS=0 build/blorp.c -o build/blorp -lm -lpthread \
	-O2 -DBLORP_MEMORY_DIAGNOSTICS=1 build/blorp.c -o build/blorp-test -lm -lpthread \
	-O2 -DBLORP_MEMORY_DIAGNOSTICS=1 build/blorp.c -o build/blorp-test -lm -lpthread >"$scratch/expected"
cmp -s "$TEST_CC_ARGS" "$scratch/expected" || fail 'link flags or operand argv'
pass 'parallel requested normal/diagnostic builds generate once and link serially'

# src/main.brp imports the stamp module, which `blorp version` prints from.
stamp_module=$fixture/blorp/build/generated/build_stamp.brp
stamp_line() { grep -qx "BUILD_STAMP: Option\[String\] = $1" "$stamp_module"; }
stamp_line None || fail 'a plain build must write a stamp module with no stamp'
BUILD_STAMP=20261229-2d426fb0 make -s -C "$fixture/blorp" build/generated/build_stamp.brp >/dev/null || fail 'a build with BUILD_STAMP in its environment'
stamp_line None || fail 'BUILD_STAMP in the environment must not stamp a build'
make -s -C "$fixture/blorp" build/generated/build_stamp.brp BUILD_STAMP=20261229-2d426fb0 >/dev/null || fail 'stamping the build'
stamp_line 'Some("20261229-2d426fb0")' || fail 'BUILD_STAMP must reach the stamp module'
touch -t 200101010000 "$stamp_module" "$scratch/long-ago"
make -s -C "$fixture/blorp" build/generated/build_stamp.brp BUILD_STAMP=20261229-2d426fb0 >/dev/null || fail 'stamping the build again'
[ ! "$stamp_module" -nt "$scratch/long-ago" ] || fail 'an unchanged stamp must not rewrite its module'
make -s -C "$fixture/blorp" build/generated/build_stamp.brp >/dev/null || fail 'removing the stamp'
stamp_line None || fail 'a plain build after a stamped one must remove the stamp'
pass 'the stamp module holds the BUILD_STAMP make is given, has none otherwise, and is rewritten only when it changes'

: >"$TEST_CC_ARGS"
rm -f "$fixture/blorp/build/generated/embed_library" "$fixture/blorp/build/generated/embedded_library.brp"
TEST_OS=Darwin TEST_ARCH=arm64 make -s -C "$fixture/blorp" build/generated/embedded_library.brp link-compiler link-test-compiler BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'Darwin compiler link flags'; }
printf '%s\0' -O1 build/generated/embed_library.c -o build/generated/embed_library -lm -lpthread \
	-O2 -DBLORP_MEMORY_DIAGNOSTICS=0 build/blorp.c -o build/blorp -lm -lpthread -framework Security -framework CoreFoundation \
	-O2 -DBLORP_MEMORY_DIAGNOSTICS=1 build/blorp.c -o build/blorp-test -lm -lpthread -framework Security -framework CoreFoundation >"$scratch/expected"
cmp -s "$TEST_CC_ARGS" "$scratch/expected" || fail 'Darwin Security/CoreFoundation flags must apply only to compiler links'
pass 'Darwin compiler links add Security and CoreFoundation while helper links stay minimal'

: >"$TEST_CC_LOG"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" \
	BLORP_COMPILER='blorp/build/output compiler' \
	BLORP_TEST_COMPILER='blorp/build/output test compiler' \
	BLORP_COMPILER_C='blorp/build/output compiler.c' >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'default compiler with quoted outputs'; }
printf 'seed\nlink:0\nlink:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || fail 'default target normal and diagnostic modes'
[ -x "$fixture/blorp/build/output compiler" ] && grep -Fxq '# memory diagnostics: 0' "$fixture/blorp/build/output compiler" || fail 'explicit binary override'
[ -x "$fixture/blorp/build/output test compiler" ] && grep -Fxq '# memory diagnostics: 1' "$fixture/blorp/build/output test compiler" || fail 'explicit test binary override'
pass 'default target and explicit output paths with spaces work'

# A changed library file regenerates the module without rebuilding the generator;
# a changed generator source rebuilds and reruns it. The outputs are dated well
# in the past first: make 3.81 compares whole seconds, so a source touched in the
# same second as the previous build would not look newer.
long_ago=200001010000
generated="$fixture/blorp/build/generated"
: >"$TEST_CC_LOG"
touch -t "$long_ago" "$generated/embedded_library.brp"
touch "$fixture/blorp/standard_library/stub.brp"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'build after a library change'; }
printf 'built\nseed\nlink:0\nlink:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || { cat "$TEST_CC_LOG" >&2; fail 'a library change must rerun only the generator'; }
: >"$TEST_CC_LOG"
touch -t "$long_ago" "$generated/embed_library" "$generated/embedded_library.brp"
touch "$fixture/blorp/scripts/embed_library.brp"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'build after a generator change'; }
printf 'seed\nlink:example\nbuilt\nseed\nlink:0\nlink:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || { cat "$TEST_CC_LOG" >&2; fail 'a generator change must rebuild and rerun it'; }
# A deleted library file leaves nothing for a wildcard to name; the directory's
# own modification time regenerates the module.
: >"$TEST_CC_LOG"
printf '%s\n' '-- second stub' >"$fixture/blorp/standard_library/second.brp"
touch -t "$long_ago" "$generated/embedded_library.brp"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'build after a library file was added'; }
: >"$TEST_CC_LOG"
# Every input is older than the generator, which is older than the module, so only
# the directory's modification time, made by the removal, can rebuild it.
touch -t "$long_ago" "$fixture/blorp/standard_library/stub.brp" "$fixture/blorp/scripts/embed_library.brp" "$fixture/blorp/bootstrap.env"
touch -t 200006010000 "$generated/embed_library"
touch -t 200101010000 "$generated/embedded_library.brp"
rm "$fixture/blorp/standard_library/second.brp"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'build after a library file was deleted'; }
printf 'built\nseed\nlink:0\nlink:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || { cat "$TEST_CC_LOG" >&2; fail 'a deleted library file must regenerate the module'; }
# A file in a subfolder is an input too: only it changes, so only the module
# regenerates.
mkdir "$fixture/blorp/standard_library/nested"
printf '%s\n' '-- nested stub' >"$fixture/blorp/standard_library/nested/deep.brp"
touch -t "$long_ago" "$fixture/blorp/standard_library" "$fixture/blorp/standard_library/nested" "$fixture/blorp/standard_library/nested/deep.brp" "$fixture/blorp/standard_library/stub.brp"
touch -t 200101010000 "$generated/embedded_library.brp"
: >"$TEST_CC_LOG"
touch "$fixture/blorp/standard_library/nested/deep.brp"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'build after a nested library file changed'; }
printf 'built\nseed\nlink:0\nlink:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || { cat "$TEST_CC_LOG" >&2; fail 'a nested library file change must regenerate the module'; }
# Deleting that file leaves nothing for a match to name; the subfolder's own
# modification time regenerates the module.
touch -t "$long_ago" "$fixture/blorp/standard_library" "$fixture/blorp/standard_library/nested" "$fixture/blorp/standard_library/stub.brp"
touch -t 200101010000 "$generated/embedded_library.brp"
: >"$TEST_CC_LOG"
rm "$fixture/blorp/standard_library/nested/deep.brp"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'build after a nested library file was deleted'; }
cmp -s "$TEST_CC_LOG" "$scratch/expected" || { cat "$TEST_CC_LOG" >&2; fail 'a deleted nested library file must regenerate the module'; }
pass 'the embedded library module is regenerated only when its inputs change'

# Sibling *.test.brp files under standard_library/ must not regenerate embedded_library.brp.
printf '%s\n' 'pure test "lib":' >"$fixture/blorp/standard_library/stub.test.brp"
touch -t "$long_ago" "$fixture/blorp/standard_library" "$fixture/blorp/standard_library/nested" "$fixture/blorp/standard_library/stub.brp" "$fixture/blorp/standard_library/stub.test.brp"
touch -t 200101010000 "$generated/embedded_library.brp"
: >"$TEST_CC_LOG"
touch "$fixture/blorp/standard_library/stub.test.brp"
make -s -C "$fixture/blorp" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'build after sibling test file changes'; }
printf 'seed\nlink:0\nlink:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || { cat "$TEST_CC_LOG" >&2; fail 'sibling *.test.brp changes must not regenerate embedded_library.brp'; }
rm "$fixture/blorp/standard_library/stub.test.brp"
touch -t "$long_ago" "$fixture/blorp/standard_library"
pass 'sibling *.test.brp changes do not regenerate embedded_library.brp'

: >"$TEST_CC_LOG"
make -s -C "$fixture/blorp" link-test-compiler BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'standalone diagnostic link'; }
printf 'link:1\n' >"$scratch/expected"
cmp -s "$TEST_CC_LOG" "$scratch/expected" || fail 'fixpoint link regenerated or wrong mode'
pass 'standalone link-test-compiler preserves fixpoint boundary'

# Link-time optimization reaches the test compiler's link only when asked for.
tr '\0' '\n' <"$TEST_CC_ARGS" >"$scratch/cc-words"
if grep -q '^-flto' "$scratch/cc-words"; then fail 'the test compiler linked with -flto by default'; fi
: >"$TEST_CC_ARGS"
TEST_COMPILER_LTO_FLAGS=-flto=auto make -s -C "$fixture/blorp" link-test-compiler BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'link-test-compiler with -flto=auto'; }
tr '\0' '\n' <"$TEST_CC_ARGS" >"$scratch/cc-words"
grep -qx -- '-flto=auto' "$scratch/cc-words" || fail 'TEST_COMPILER_LTO_FLAGS did not reach the test compiler link'
pass 'the test compiler link takes TEST_COMPILER_LTO_FLAGS from the environment'

: >"$TEST_CC_LOG"
make -s -C "$fixture/blorp" example BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'seed-built example'; }
[ "$(grep -c '^built$' "$TEST_CC_LOG")" = 2 ] || fail 'example did not use new compiler and real main'
pass 'example uses newly built executable'
# The test targets build one Blorp driver with the compiler under test and run
# it once per mode, or once per shard. Only the fake driver executes here: what
# each mode does is proven by the driver's unit suite and by running `make test`
# itself. Shards run at once, so the checks of exact call order use one shard.
real_parent="$scratch/real parent"
link_parent="$scratch/link parent"
mkdir "$real_parent"
ln -s "$real_parent" "$link_parent"
real_parent=$(cd "$real_parent" && pwd -P)
expected_compiler="$fixture/blorp/build/output test compiler"
expected_cc="$tools/fake cc"
# STACK_PROBE_FLAG: Apple's clang spells stack probing -fstack-check.
case "$(uname -s)" in
	Darwin) expected_probe=-fstack-check ;;
	*) expected_probe=-fstack-clash-protection ;;
esac
reset_driver_logs() {
	: >"$TEST_DRIVER_LOG"
	: >"$TEST_DRIVER_ARGS"
	: >"$TEST_PACKAGES_LOG"
	: >"$TEST_COMPILER_ARGS"
	: >"$TEST_CC_ARGS"
}
run_test_target() {
	local target
	target="$1"
	shift
	TMPDIR="$link_parent" make -s -C "$fixture/blorp" "$target" BLORP_CC="$tools/fake cc" \
		BLORP_TEST_COMPILER='blorp/build/output test compiler' \
		BLORP_COMPILER_C='blorp/build/output compiler.c' TEST_SHARDS=1 "$@" \
		>"$scratch/make.stdout" 2>"$scratch/make.stderr"
}
# The compiler every components, prepare-e2e or e2e call was given: their third
# argument, after the mode and the shard or group name.
compilers_given() {
	cut -d '|' -f 3 "$TEST_DRIVER_ARGS" | sort -u
}

# Only a diagnostic link prints the strict allocation report that e2e checks on
# every compile, so a test target run after `make compiler`, which links the
# blorp command without diagnostics, must still run a diagnostic build.
make -s -C "$fixture/blorp" compiler BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail 'compiler before the test targets'; }
grep -Fxq '# memory diagnostics: 0' "$fixture/blorp/build/blorp" || fail 'compiler did not link the blorp command without diagnostics'
for target in test-target-components test-e2e; do
	reset_driver_logs
	TMPDIR="$link_parent" make -s -C "$fixture/blorp" "$target" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" || { cat "$scratch/make.stderr" >&2; fail "$target after compiler"; }
	given_compiler=$(compilers_given)
	[ "$given_compiler" = "$fixture/blorp/build/blorp-test" ] || fail "$target after compiler ran $given_compiler, not the test compiler"
	grep -Fxq '# memory diagnostics: 1' "$given_compiler" || fail "$target after compiler ran a build without memory diagnostics"
done
pass 'after compiler, every test target runs the diagnostic test compiler'

reset_driver_logs
if ! run_test_target test-e2e; then cat "$scratch/make.stderr" >&2; fail 'test-e2e must run the driver'; fi
for group in platform language; do
	printf 'driver:prepare-e2e:strict:%s\ndriver:e2e-%s:strict:%s\n' "$fixture/blorp" "$group" "$fixture/blorp"
done >"$scratch/expected"
cmp -s "$TEST_DRIVER_LOG" "$scratch/expected" || fail 'test-e2e did not prepare the cache and run exactly the platform and language groups, in order, strictly from blorp/'
for group in platform language; do
	printf 'prepare-e2e|e2e-%s|%s|%s|%s|-lm|-lpthread|--\n' "$group" "$expected_compiler" "$expected_cc" "$expected_probe"
	printf 'e2e-%s|0/1|%s|%s|%s|%s\n' "$group" "$expected_compiler" "$expected_cc" "$expected_probe" "$real_parent"
done >"$scratch/expected"
cmp -s "$TEST_DRIVER_ARGS" "$scratch/expected" || fail 'e2e arguments are not prepare-e2e followed by the shard, the absolute tools, the stack probe and the physical temporary parent'
pass 'test-e2e prepares each e2e group, then runs it with absolute tools, the stack probe and the symlink-resolved temporary parent'

for group in platform language; do
	reset_driver_logs
	if ! run_test_target "test-e2e-$group"; then cat "$scratch/make.stderr" >&2; fail "test-e2e-$group must run the driver"; fi
	printf 'driver:prepare-e2e:strict:%s\ndriver:e2e-%s:strict:%s\n' "$fixture/blorp" "$group" "$fixture/blorp" >"$scratch/expected"
	cmp -s "$TEST_DRIVER_LOG" "$scratch/expected" || fail "test-e2e-$group did not run exactly its own group"
done
pass 'each e2e group target runs only its own group'

reset_driver_logs
if ! run_test_target test-target-e2e TARGET_E2E_SUITES='wav toml'; then cat "$scratch/make.stderr" >&2; fail 'test-target-e2e must run the driver'; fi
printf 'prepare-e2e|e2e-selected|%s|%s|%s|-lm|-lpthread|--|wav|toml\n' "$expected_compiler" "$expected_cc" "$expected_probe" >"$scratch/expected"
printf 'e2e-selected|0/1|%s|%s|%s|%s|wav|toml\n' "$expected_compiler" "$expected_cc" "$expected_probe" "$real_parent" >>"$scratch/expected"
cmp -s "$TEST_DRIVER_ARGS" "$scratch/expected" || fail 'test-target-e2e did not pass the selected suites to both prepare-e2e and e2e-selected'
pass 'test-target-e2e passes TARGET_E2E_SUITES to prepare-e2e and e2e-selected'

reset_driver_logs
if ! run_test_target test-runtime-tsan; then cat "$scratch/make.stderr" >&2; fail 'test-runtime-tsan must run the driver'; fi
printf 'driver:runtime-tsan:strict:%s\n' "$fixture/blorp" >"$scratch/expected"
cmp -s "$TEST_DRIVER_LOG" "$scratch/expected" || fail 'test-runtime-tsan did not run exactly the runtime-tsan mode strictly from blorp/'
printf 'runtime-tsan|%s|%s|%s|%s|-lm|-lpthread|--\n' "$expected_compiler" "$expected_cc" "$expected_probe" "$real_parent" >"$scratch/expected"
cmp -s "$TEST_DRIVER_ARGS" "$scratch/expected" || fail 'runtime-tsan arguments are not the absolute compilers, the stack probe, the physical temporary parent, libraries and an empty source list'
pass 'test-runtime-tsan runs the runtime-tsan mode with the absolute compilers, the stack probe, the symlink-resolved temporary parent, libraries and an empty source list'

reset_driver_logs
if ! run_test_target test-runtime-tsan TARGET_TSAN_SOURCES='pool_tsan.test.brp mock_tsan.test.brp'; then cat "$scratch/make.stderr" >&2; fail 'test-runtime-tsan with TARGET_TSAN_SOURCES must run the driver'; fi
printf 'runtime-tsan|%s|%s|%s|%s|-lm|-lpthread|--|pool_tsan.test.brp|mock_tsan.test.brp\n' "$expected_compiler" "$expected_cc" "$expected_probe" "$real_parent" >"$scratch/expected"
cmp -s "$TEST_DRIVER_ARGS" "$scratch/expected" || fail 'test-runtime-tsan did not pass TARGET_TSAN_SOURCES after the separator'
pass 'test-runtime-tsan passes TARGET_TSAN_SOURCES after the separator'

printf 'compiler:strict\ncompile --program driver --library-root standard_library -o build/self-hosted-tests/driver/driver.c\n' >"$scratch/expected"
cmp -s "$TEST_COMPILER_ARGS" "$scratch/expected" || fail 'the driver was not compiled strictly from the driver entry'
printf '%s\0' -std=c11 -Wall -Wextra -Werror -pedantic -O0 "$expected_probe" -fsanitize=undefined -fno-sanitize-recover=all \
	-DBLORP_MEMORY_DIAGNOSTICS=1 build/self-hosted-tests/driver/driver.c -o build/self-hosted-tests/driver/driver \
	-lm -lpthread >"$scratch/expected"
cmp -s "$TEST_CC_ARGS" "$scratch/expected" || fail 'driver link flags or operand argv'
pass 'the driver is built by the compiler under test, strictly, with stack probing and sanitizers'

reset_driver_logs
if ! run_test_target test-target-components TARGET_COMPONENT_SOURCES='a b/test_one.brp c.brp'; then cat "$scratch/make.stderr" >&2; fail 'test-target-components must run the driver'; fi
printf 'components|0/1|%s|%s|%s|-lm|-lpthread|--|a|b/test_one.brp|c.brp\n' "$expected_compiler" "$expected_cc" "$expected_probe" >"$scratch/expected"
cmp -s "$TEST_DRIVER_ARGS" "$scratch/expected" || fail 'the narrow selection is not passed to the components mode'
pass 'test-target-components passes TARGET_COMPONENT_SOURCES to the driver, and only that'

reset_driver_logs
if ! run_test_target test-target-components; then cat "$scratch/make.stderr" >&2; fail 'test-target-components must run the driver'; fi
printf 'components|0/1|%s|%s|%s|-lm|-lpthread|--\n' "$expected_compiler" "$expected_cc" "$expected_probe" >"$scratch/expected"
cmp -s "$TEST_DRIVER_ARGS" "$scratch/expected" || fail 'test-target-components did not leave the selection to the driver'
if grep -Fq 'driver:e2e' "$TEST_DRIVER_LOG"; then fail 'test-target-components ran e2e'; fi
grep -Fxq "driver:components:strict:$fixture/blorp" "$TEST_DRIVER_LOG" || fail 'test-target-components did not run the components mode strictly from blorp/'
pass "test-target-components leaves an empty selection to the driver"

# At three shards the cache is prepared once, before any shard starts, and each
# shard is one driver with its own index; their order among themselves is open.
reset_driver_logs
if ! run_test_target test-e2e-platform TEST_SHARDS=3; then cat "$scratch/make.stderr" >&2; fail 'a sharded test-e2e-platform must run the driver'; fi
printf 'prepare-e2e|e2e-platform|%s|%s|%s|-lm|-lpthread|--\n' "$expected_compiler" "$expected_cc" "$expected_probe" >"$scratch/expected"
head -n 1 "$TEST_DRIVER_ARGS" | cmp -s - "$scratch/expected" || fail 'prepare-e2e did not run before the shards started'
for index in 0 1 2; do
	printf 'e2e-platform|%s/3|%s|%s|%s|%s\n' "$index" "$expected_compiler" "$expected_cc" "$expected_probe" "$real_parent"
done >"$scratch/expected"
tail -n +2 "$TEST_DRIVER_ARGS" | sort | cmp -s - "$scratch/expected" || fail 'test-e2e-platform did not run one driver for each of three shards'
reset_driver_logs
if run_test_target test-target-components TEST_SHARDS=3 TEST_DRIVER_FAILING_SHARD=2/3; then fail 'a failing background shard did not fail test-target-components'; fi
grep -Fxq 'shard 2/3 failed' "$scratch/make.stdout" || fail "a failing background shard's log was not printed"
[ "$(grep -c '^components|' "$TEST_DRIVER_ARGS")" = 3 ] || fail 'a failing background shard stopped the other shards'
pass 'shards prepare the cache once, run one driver each, and fail the target when any one fails'

# `test` builds the driver once, then runs components and e2e.
reset_driver_logs
if ! TMPDIR="$link_parent" make -s -C "$fixture/blorp" test BLORP_CC="$tools/fake cc" \
	BLORP_TEST_COMPILER='blorp/build/output test compiler' \
	BLORP_COMPILER_C='blorp/build/output compiler.c' TEST_SHARDS=1 >"$scratch/make.stdout" 2>"$scratch/make.stderr"; then
	cat "$scratch/make.stderr" >&2
	fail 'test must run the self-hosted driver'
fi
[ "$(grep -c '^compiler:strict$' "$TEST_COMPILER_ARGS")" = 1 ] || fail 'test did not build the driver exactly once'
printf 'driver:%s:strict:%s\n' components "$fixture/blorp" prepare-e2e "$fixture/blorp" e2e-platform "$fixture/blorp" \
	prepare-e2e "$fixture/blorp" e2e-language "$fixture/blorp" >"$scratch/expected"
cmp -s "$TEST_DRIVER_LOG" "$scratch/expected" || fail 'test did not run components and e2e in that order'
[ "$(compilers_given)" = "$expected_compiler" ] || fail 'test did not run the test compiler it linked'
for pkg in postgres routing yaml; do
	printf 'packages:strict:%s/packages/%s:test|--no-cache|--cc|%s|--library-root|%s/blorp/standard_library\n' \
		"$fixture" "$pkg" "$expected_cc" "$fixture"
done >"$scratch/expected"
cmp -s "$TEST_PACKAGES_LOG" "$scratch/expected" || fail 'test did not run test-packages in each package directory with strict leak checks and spaces in paths'
pass 'test builds the driver once and runs components, packages, and e2e in order'

for failure_kind in driver-compile driver-link driver-run; do
	reset_driver_logs
	export TEST_DRIVER_COMPILE_STATUS=0 TEST_CC_STATUS=0 TEST_DRIVER_STATUS=0
	case "$failure_kind" in
		driver-compile) TEST_DRIVER_COMPILE_STATUS=41 ;;
		driver-link) TEST_CC_STATUS=42 ;;
		driver-run) TEST_DRIVER_STATUS=43 ;;
	esac
	for target in test-target-components test-e2e; do
		: >"$TEST_DRIVER_LOG"
		if run_test_target "$target"; then fail "$target ignored a $failure_kind failure"; fi
		if [ "$failure_kind" != driver-run ] && [ -s "$TEST_DRIVER_LOG" ]; then fail "$target ran a driver after a $failure_kind failure"; fi
	done
	pass "a $failure_kind failure stops every test target and fails it"
done
unset TEST_DRIVER_COMPILE_STATUS TEST_CC_STATUS TEST_DRIVER_STATUS

# With a cache (TEST_SPEED_PLAN.md, T7), a build that repeats an earlier one's
# toolchain, command and C copies its binary in place of compiling.
link_cache="$scratch/link cache"
links_with_cache() {
	: >"$TEST_CC_LOG"
	BLORP_LINK_CACHE="$link_cache" BLORP_LINK_TOOLCHAIN="${toolchain:-image one}" \
		make -s -C "$fixture/blorp" "$@" BLORP_CC="$tools/fake cc" >"$scratch/make.stdout" 2>"$scratch/make.stderr" \
		|| { cat "$scratch/make.stderr" >&2; fail "$* with a cache"; }
	grep -c '^link:' "$TEST_CC_LOG" || true
}
test_compiler="$fixture/blorp/build/blorp-test"
[ "$(links_with_cache link-test-compiler)" = 1 ] || fail 'the first link with a cache did not compile'
rm "$test_compiler"
[ "$(links_with_cache link-test-compiler)" = 0 ] || fail 'a repeated link compiled again'
grep -Fxq '# memory diagnostics: 1' "$test_compiler" || fail 'a reused link left no diagnostic test compiler'
[ "$(links_with_cache link-test-compiler TEST_COMPILER_FLAGS=-O1)" = 1 ] || fail 'changed flags reused a link'
[ "$(toolchain='image two' links_with_cache link-test-compiler)" = 1 ] || fail 'another toolchain reused a link'
printf '/* changed */\n' >>"$fixture/blorp/build/blorp.c"
[ "$(links_with_cache link-test-compiler)" = 1 ] || fail 'changed C reused a link'
reset_driver_logs
[ "$(links_with_cache build-test-driver)" = 1 ] && [ "$(links_with_cache test-e2e-platform TEST_SHARDS=1)" = 0 ] \
	|| fail 'a repeated driver build compiled again'
grep -q '^driver:e2e-platform:' "$TEST_DRIVER_LOG" || fail 'a reused driver did not run'
# An entry unused for a day goes at the next store; other files stay.
touch -t 200101010000 "$link_cache/cached-link-v1-old" "$link_cache/not an entry"
printf '/* changed again */\n' >>"$fixture/blorp/build/blorp.c"
links_with_cache link-test-compiler >/dev/null
[ ! -e "$link_cache/cached-link-v1-old" ] && [ -e "$link_cache/not an entry" ] || fail 'pruning missed an old entry or took another file'
# An empty or non-executable entry is a miss, a cache that cannot be written
# still builds, and a failed build fails and stores nothing.
for entry in "$link_cache"/cached-link-v1-*; do : >"$entry"; done
chmod a-w "$link_cache"
[ "$(links_with_cache link-test-compiler)" = 1 ] || fail 'an empty entry was reused'
grep -Fq 'could not store' "$scratch/make.stderr" || fail 'an unwritable cache was not reported'
chmod u+w "$link_cache"
links_with_cache link-test-compiler >/dev/null && chmod a-x "$link_cache"/cached-link-v1-*
[ "$(links_with_cache link-test-compiler)" = 1 ] || fail 'a non-executable entry was reused'
if TEST_CC_STATUS=42 BLORP_LINK_CACHE="$scratch/unused cache" BLORP_LINK_TOOLCHAIN=image make -s -C "$fixture/blorp" \
	link-test-compiler BLORP_CC="$tools/fake cc" >/dev/null 2>&1 || [ -e "$scratch/unused cache" ]; then fail 'a failed build passed or stored an entry'; fi
expect_failure "toolchain's identity" env BLORP_LINK_CACHE="$link_cache" make -s -C "$fixture/blorp" link-test-compiler BLORP_CC="$tools/fake cc"
pass 'with a cache, the test compiler and driver builds reuse only the same toolchain, command and C'

for target in test-target-components test-e2e; do
	expect_failure 'missing Blorp test compiler' make -s -C "$fixture/blorp" "$target" BLORP_TEST_COMPILER=missing-compiler
done
pass 'every test target fails with actionable build help when the compiler is missing'
printf '%s tests passed\n' "$passed"
