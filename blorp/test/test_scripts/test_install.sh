#!/usr/bin/env bash
# Exercise scripts/install.sh against a fake GitHub: a fake curl serves
# releases from a folder, and a fake uname names the machine. Each case pipes
# the script to sh, as its documented command does, in a session of its own:
# one with no terminal, or one whose terminal types an answer.
set -euo pipefail

repo_root=$(cd "$(dirname "$0")/../../.." && pwd -P)
script=$repo_root/scripts/install.sh
scratch=$(mktemp -d "${TMPDIR:-/tmp}/blorp install.XXXXXX")
trap 'rm -rf "$scratch"' EXIT
tools="$scratch/fake tools"
export TEST_RELEASES="$scratch/releases" TEST_CURL_LOG="$scratch/curl.log"
mkdir -p "$tools" "$TEST_RELEASES"

passed=0
fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }
pass() { passed=$((passed + 1)); printf 'PASS: %s\n' "$*"; }
sha256_file() {
	if command -v sha256sum >/dev/null 2>&1; then
		sha256sum "$1" | awk '{print $1}'
	else
		shasum -a 256 "$1" | awk '{print $1}'
	fi
}

cat >"$tools/uname" <<'SH'
#!/usr/bin/env bash
case "$1" in -s) echo "$TEST_OS";; -m) echo "$TEST_ARCH";; *) exit 2;; esac
SH
# Stands in for GitHub. /releases/latest "redirects" to $TEST_LATEST_URL, and
# /releases/download/TAG/NAME is the file $TEST_RELEASES/TAG/NAME. It knows
# only the options install.sh uses, and logs each address it is asked for.
cat >"$tools/curl" <<'SH'
#!/usr/bin/env bash
set -euo pipefail
output=""
format=""
while [ $# -gt 1 ]; do
	case $1 in
		-o) output=$2; shift ;;
		-w) format=$2; shift ;;
		-fsSL) ;;
		*) echo "fake curl: unknown option $1" >&2; exit 2 ;;
	esac
	shift
done
address=$1
printf '%s\n' "$address" >>"$TEST_CURL_LOG"
case $address in
	https://github.com/kablorp/blorp/releases/latest)
		[ "$format" = '%{url_effective}' ] || exit 2
		[ -n "$TEST_LATEST_URL" ] || exit 6
		printf '%s' "$TEST_LATEST_URL"
		;;
	https://github.com/kablorp/blorp/releases/download/*)
		file=$TEST_RELEASES/${address#https://github.com/kablorp/blorp/releases/download/}
		# A transfer that stops partway leaves what it had written.
		if [ -f "$file.cut-short" ]; then
			[ -z "$output" ] || printf 'partial' >"$output"
			exit 18
		fi
		[ -f "$file" ] || exit 22
		if [ -n "$output" ]; then cp "$file" "$output"; else cat "$file"; fi
		;;
	*) exit 22 ;;
esac
SH
chmod +x "$tools/uname" "$tools/curl"
# Runs `sh < SCRIPT > OUTPUT 2>&1` in a new session and exits with its status.
# With --no-terminal the session has no terminal, as in a container or a CI
# job, whatever terminal this test was started from. Otherwise the session's
# terminal types ANSWER and Return, and what it showed goes to TRANSCRIPT.
cat >"$scratch/session.py" <<'PY'
import os, pty, signal, sys

answer, script, output, transcript = sys.argv[1:5]
with_terminal = answer != "--no-terminal"
signal.alarm(60)
if with_terminal:
    child, terminal = pty.fork()
else:
    child = os.fork()
if child == 0:
    if with_terminal:
        # Held open so that the terminal does not report its end before the
        # script opens it.
        os.dup2(0, 9)
    else:
        os.setsid()
    os.dup2(os.open(script, os.O_RDONLY), 0)
    os.dup2(os.open(output, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o644), 1)
    os.dup2(1, 2)
    os.execvp("sh", ["sh"])
if with_terminal:
    os.write(terminal, (answer + "\n").encode())
    shown = b""
    while True:
        try:
            data = os.read(terminal, 4096)
        except OSError:
            # Linux reports a terminal whose programs have all ended this way.
            break
        if not data:
            break
        shown += data
    with open(transcript, "wb") as file:
        file.write(shown)
sys.exit(os.waitstatus_to_exitcode(os.waitpid(child, 0)[1]))
PY

targets="aarch64-apple-darwin aarch64-unknown-linux-gnu x86_64-unknown-linux-gnu"
# Publishes release $1, whose binaries exit with status $2, saying why when
# it is a failure, and whose SHA256SUMS names their real digests. Asked for
# their version they print $3, which may be empty; without it they have no
# version command.
publish() {
	local tag=$1 exit_status=$2 version=${3-} has_version=${3+yes} target
	mkdir -p "$TEST_RELEASES/$tag"
	for target in $targets; do
		printf '#!/bin/sh\n# %s %s\n[ %s -eq 0 ] || echo "needs a newer libc" >&2\n' \
			"$tag" "$target" "$exit_status" >"$TEST_RELEASES/$tag/blorp-$target"
		if [ -n "$has_version" ]; then
			printf '[ "$1" != version ] || echo %s\n' "$version"
		else
			printf '[ "$1" != version ] || { echo "unknown command" >&2; exit 2; }\n'
		fi >>"$TEST_RELEASES/$tag/blorp-$target"
		printf 'exit %s\n' "$exit_status" >>"$TEST_RELEASES/$tag/blorp-$target"
		printf '%s  blorp-%s\n' "$(sha256_file "$TEST_RELEASES/$tag/blorp-$target")" "$target"
	done >"$TEST_RELEASES/$tag/SHA256SUMS"
}
good=blorp-seed-0123456789ab
newer=blorp-seed-ba9876543210
good_version=0.0.1.dev-20261229-01234567
newer_version=0.0.1.dev-20261231-ba987654
publish "$good" 0 "$good_version"
publish "$newer" 0 "$newer_version"
publish blorp-seed-without-version 0
publish blorp-seed-silent-version 0 ""
publish blorp-seed-does-not-start 1
publish blorp-seed-wrong-checksum 0
sed 's/^[0-9a-f]\{8\}/00000000/' "$TEST_RELEASES/blorp-seed-wrong-checksum/SHA256SUMS" \
	>"$scratch/sums" && mv "$scratch/sums" "$TEST_RELEASES/blorp-seed-wrong-checksum/SHA256SUMS"
publish blorp-seed-no-sums 0
rm "$TEST_RELEASES/blorp-seed-no-sums/SHA256SUMS"
publish blorp-seed-cut-short 0
: >"$TEST_RELEASES/blorp-seed-cut-short/blorp-aarch64-apple-darwin.cut-short"
publish blorp-seed-missing-target 0
grep -v apple-darwin "$TEST_RELEASES/blorp-seed-missing-target/SHA256SUMS" \
	>"$scratch/sums" && mv "$scratch/sums" "$TEST_RELEASES/blorp-seed-missing-target/SHA256SUMS"

release_page=https://github.com/kablorp/blorp/releases/tag
export TEST_OS=Darwin TEST_ARCH=arm64 TEST_LATEST_URL="$release_page/$good"
export BLORP_INSTALL_DIR="$scratch/bin with spaces"
export HOME="$scratch/home"
mkdir -p "$HOME"

# Pipes the script (or the file $1) to sh in a session with no terminal; its
# output goes to $scratch/output and its exit status to $status. The script
# finds only the tools in $install_path, which has the fakes and the system's
# own tools but, unless a case adds one, no cc.
system_tools="$scratch/system tools"
mkdir -p "$system_tools"
for tool in awk bash cat chmod cp mkdir mktemp mv rm sh sha256sum shasum; do
	if command -v "$tool" >/dev/null 2>&1; then
		ln -s "$(command -v "$tool")" "$system_tools/$tool"
	fi
done
install_path="$tools:$system_tools"
# The interpreter itself: a version manager's python3 is a script that would
# need more tools than $install_path has.
python=$(python3 -c 'import sys; print(sys.executable)') ||
	fail "this test needs python3 to give the script a session"
run_install() {
	: >"$TEST_CURL_LOG"
	status=0
	PATH="$install_path" "$python" -I "$scratch/session.py" --no-terminal "${1:-$script}" \
		"$scratch/output" "$scratch/terminal" || status=$?
}
# The same, in a session whose terminal types $1 and Return. What the
# terminal showed goes to $scratch/terminal.
run_install_answering() {
	: >"$TEST_CURL_LOG"
	status=0
	PATH="$install_path" "$python" -I "$scratch/session.py" "$1" "$script" \
		"$scratch/output" "$scratch/terminal" || status=$?
}
downloaded_no_binary() {
	if grep -q '/blorp-[^/]*$' "$TEST_CURL_LOG"; then
		fail "$1 downloaded a binary: $(cat "$TEST_CURL_LOG")"
	fi
}
expect_output() {
	grep -F -q -- "$1" "$scratch/output" ||
		fail "$2: expected \"$1\" in: $(cat "$scratch/output")"
}
no_download_left() {
	[ -z "$(find "$BLORP_INSTALL_DIR" -name 'blorp.download*')" ] || fail "$1 left its download"
}
refuse_output() {
	if grep -F -q -- "$1" "$scratch/output"; then
		fail "$2: unexpected \"$1\" in: $(cat "$scratch/output")"
	fi
}
expect_refused() {
	[ "$status" -ne 0 ] || fail "$1: expected a failure, got: $(cat "$scratch/output")"
	expect_output "$2" "$1"
	expect_output "help: " "$1"
	no_download_left "$1"
}

for machine in "Darwin arm64 aarch64-apple-darwin" "Linux aarch64 aarch64-unknown-linux-gnu" \
	"Linux arm64 aarch64-unknown-linux-gnu" "Linux x86_64 x86_64-unknown-linux-gnu"; do
	read -r TEST_OS TEST_ARCH target <<<"$machine"
	rm -rf "$BLORP_INSTALL_DIR"
	run_install
	[ "$status" -eq 0 ] || fail "$TEST_OS $TEST_ARCH: $(cat "$scratch/output")"
	cmp -s "$BLORP_INSTALL_DIR/blorp" "$TEST_RELEASES/$good/blorp-$target" ||
		fail "$TEST_OS $TEST_ARCH did not install blorp-$target"
	[ -x "$BLORP_INSTALL_DIR/blorp" ] || fail "$TEST_OS $TEST_ARCH: blorp is not executable"
	no_download_left "$TEST_OS $TEST_ARCH"
	expect_output "Installed blorp $good_version (release $good) as $BLORP_INSTALL_DIR/blorp." "$TEST_OS $TEST_ARCH"
	pass "$TEST_OS $TEST_ARCH installs blorp-$target from the latest release"
done
TEST_OS=Darwin TEST_ARCH=arm64

# The binary and its checksum come from the release the redirect named.
[ "$(grep -c "/releases/download/$good/" "$TEST_CURL_LOG")" -eq 2 ] ||
	fail "both downloads should name $good: $(cat "$TEST_CURL_LOG")"
pass "both downloads name the tag the latest release resolved to"

(unset BLORP_INSTALL_DIR; run_install; [ "$status" -eq 0 ]) ||
	fail "default directory: $(cat "$scratch/output")"
[ -x "$HOME/.local/bin/blorp" ] || fail "the default directory is ~/.local/bin"
pass "the default directory is ~/.local/bin"

# The loop left another machine's blorp there.
rm -rf "$BLORP_INSTALL_DIR"
run_install
expect_output "is not on PATH" "a directory off PATH"
expect_output "export PATH=\"$BLORP_INSTALL_DIR:\$PATH\"" "a directory off PATH"
pass "a directory off PATH prints the line that adds it"

rm -rf "$BLORP_INSTALL_DIR"
install_path="$install_path:$BLORP_INSTALL_DIR" run_install
refuse_output "is not on PATH" "a directory on PATH"
pass "a directory on PATH prints no PATH advice"

[ "$status" -eq 0 ] || fail "a missing C compiler is advice, not a failure"
expect_output "link with cc, which is not installed" "a missing C compiler"
pass "a missing C compiler is named, and the install succeeds"

mkdir -p "$scratch/compiler" && printf '#!/bin/sh\n' >"$scratch/compiler/cc"
chmod +x "$scratch/compiler/cc"
install_path="$install_path:$scratch/compiler" run_install
[ "$status" -eq 0 ] || fail "an installed C compiler: $(cat "$scratch/output")"
refuse_output "link with cc" "a C compiler that is installed"
pass "an installed C compiler gets no advice"

# A release whose binary cannot say its version is still installed, and named
# by its release alone, both then and when it is found already there.
for release in blorp-seed-without-version blorp-seed-silent-version; do
	folder=$scratch/$release
	BLORP_INSTALL_DIR="$folder" TEST_LATEST_URL="$release_page/$release" run_install
	[ "$status" -eq 0 ] || fail "$release: $(cat "$scratch/output")"
	expect_output "Installed $release as $folder/blorp." "$release"
	refuse_output "unknown command" "$release"
	BLORP_INSTALL_DIR="$folder" TEST_LATEST_URL="$release_page/$release" run_install
	[ "$status" -eq 0 ] || fail "$release again: $(cat "$scratch/output")"
	expect_output "$folder/blorp is already $release, the latest release." "$release again"
	refuse_output "unknown command" "$release again"
done
pass "a binary that cannot say its version is named by its release"

# An install that is refused leaves the one before it in place.
installed=$(sha256_file "$BLORP_INSTALL_DIR/blorp")
expect_untouched() {
	[ "$(sha256_file "$BLORP_INSTALL_DIR/blorp")" = "$installed" ] ||
		fail "$1 replaced the installed blorp"
}

# These releases differ from the installed one, so each case answers the
# question ahead of time to reach its download.
export BLORP_INSTALL_REPLACE=yes
TEST_LATEST_URL="$release_page/blorp-seed-wrong-checksum" run_install
expect_refused "a wrong checksum" "SHA-256"
expect_untouched "a wrong checksum"
pass "a download whose SHA-256 differs is refused and removed"

TEST_LATEST_URL="$release_page/blorp-seed-does-not-start" run_install
expect_refused "a binary that does not start" "does not start on this machine"
expect_output "needs a newer libc" "a binary that does not start"
expect_untouched "a binary that does not start"
pass "a binary that does not start is refused and removed"

TEST_LATEST_URL="$release_page/blorp-seed-cut-short" run_install
expect_refused "a download cut short" "could not download blorp-aarch64-apple-darwin"
expect_untouched "a download cut short"
pass "a download that stops partway is refused and removed"
unset BLORP_INSTALL_REPLACE

# The installed blorp is $good. Installing it again changes nothing.
run_install
[ "$status" -eq 0 ] || fail "the latest release already installed: $(cat "$scratch/output")"
expect_output "$BLORP_INSTALL_DIR/blorp is already blorp $good_version (release $good), the latest release." \
	"the latest release already installed"
downloaded_no_binary "the latest release already installed"
expect_untouched "the latest release already installed"
pass "the latest release, already installed, is left alone and not downloaded again"

# A newer release asks on the terminal before it replaces the installed one.
question="Replace it with $newer? [y/N]"
# The last answer is Ctrl-D: the terminal ends the answer before any is typed.
for answer in n "" maybe $'\004'; do
	TEST_LATEST_URL="$release_page/$newer" run_install_answering "$answer"
	[ "$status" -eq 0 ] || fail "answering \"$answer\": $(cat "$scratch/output")"
	grep -F -q -- "$question" "$scratch/terminal" ||
		fail "answering \"$answer\": the terminal showed: $(cat "$scratch/terminal")"
	expect_output "Kept $BLORP_INSTALL_DIR/blorp." "answering \"$answer\""
	downloaded_no_binary "answering \"$answer\""
	expect_untouched "answering \"$answer\""
done
pass "any answer but yes keeps the installed blorp and downloads nothing"

TEST_LATEST_URL="$release_page/$newer" run_install
expect_refused "no terminal to ask on" "there is no terminal to ask"
expect_output "BLORP_INSTALL_REPLACE=yes" "no terminal to ask on"
downloaded_no_binary "no terminal to ask on"
expect_untouched "no terminal to ask on"
pass "with no terminal to ask on, an installed blorp is kept and the way to say yes is named"

expect_output "| BLORP_INSTALL_REPLACE=yes sh" "no terminal to ask on"

BLORP_INSTALL_REPLACE=always TEST_LATEST_URL="$release_page/$newer" run_install
expect_refused "an answer that is not yes" "BLORP_INSTALL_REPLACE is always"
expect_untouched "an answer that is not yes"
BLORP_INSTALL_DIR="$scratch/fresh" BLORP_INSTALL_REPLACE=always run_install
expect_output "BLORP_INSTALL_REPLACE is always" "an answer that is not yes, with nothing installed"
[ "$status" -ne 0 ] && [ ! -e "$scratch/fresh/blorp" ] ||
	fail "an answer that is not yes installed into an empty folder"
pass "BLORP_INSTALL_REPLACE takes only yes, whether or not a blorp is installed"

# A copy of the latest release that cannot run is not the release installed.
chmod 644 "$BLORP_INSTALL_DIR/blorp"
run_install
expect_refused "the latest release without its permission" "there is no terminal to ask"
BLORP_INSTALL_REPLACE=yes run_install
[ "$status" -eq 0 ] && [ -x "$BLORP_INSTALL_DIR/blorp" ] ||
	fail "the latest release without its permission was not reinstalled: $(cat "$scratch/output")"
pass "the latest release that lost its permission to run is asked about and reinstalled"

# A link that points nowhere is still something installed there.
mkdir -p "$scratch/linked"
ln -s "$scratch/linked/gone" "$scratch/linked/blorp"
BLORP_INSTALL_DIR="$scratch/linked" run_install
BLORP_INSTALL_DIR="$scratch/linked" expect_refused "a link that points nowhere" "there is no terminal to ask"
[ -L "$scratch/linked/blorp" ] || fail "a link that points nowhere was replaced without asking"
pass "a link named blorp that points nowhere is asked about, not replaced"

for answer in y Yes; do
	cp "$TEST_RELEASES/$good/blorp-aarch64-apple-darwin" "$BLORP_INSTALL_DIR/blorp"
	TEST_LATEST_URL="$release_page/$newer" run_install_answering "$answer"
	[ "$status" -eq 0 ] || fail "answering \"$answer\": $(cat "$scratch/output")"
	cmp -s "$BLORP_INSTALL_DIR/blorp" "$TEST_RELEASES/$newer/blorp-aarch64-apple-darwin" ||
		fail "answering \"$answer\" did not install $newer"
	expect_output "Installed blorp $newer_version (release $newer) as $BLORP_INSTALL_DIR/blorp." "answering \"$answer\""
done
pass "answering yes on the terminal replaces the installed blorp"

cp "$TEST_RELEASES/$good/blorp-aarch64-apple-darwin" "$BLORP_INSTALL_DIR/blorp"
BLORP_INSTALL_REPLACE=yes TEST_LATEST_URL="$release_page/$newer" run_install
[ "$status" -eq 0 ] || fail "BLORP_INSTALL_REPLACE=yes: $(cat "$scratch/output")"
cmp -s "$BLORP_INSTALL_DIR/blorp" "$TEST_RELEASES/$newer/blorp-aarch64-apple-darwin" ||
	fail "BLORP_INSTALL_REPLACE=yes did not install $newer"
pass "BLORP_INSTALL_REPLACE=yes replaces the installed blorp without a terminal"
cp "$TEST_RELEASES/$good/blorp-aarch64-apple-darwin" "$BLORP_INSTALL_DIR/blorp"

TEST_LATEST_URL="$release_page/blorp-seed-no-sums" run_install
expect_refused "a release without SHA256SUMS" "could not download SHA256SUMS"
pass "a release whose SHA256SUMS cannot be downloaded is reported as that"

mkdir -p "$scratch/holds a folder/blorp"
BLORP_INSTALL_DIR="$scratch/holds a folder" run_install
BLORP_INSTALL_DIR="$scratch/holds a folder" expect_refused "a folder named blorp" "blorp is a directory"
[ -z "$(ls -A "$scratch/holds a folder/blorp")" ] || fail "installed into a folder named blorp"
pass "a folder named blorp where the command would go is refused"

TEST_LATEST_URL="$release_page/blorp-seed-missing-target" run_install
expect_refused "a release without this target" "lists no checksum for blorp-aarch64-apple-darwin"
pass "a release with no checksum for this machine is refused"

# With no latest release GitHub redirects to the list of releases.
TEST_LATEST_URL=https://github.com/kablorp/blorp/releases run_install
expect_refused "no latest release" "GitHub named no blorp release"
pass "no latest release is reported"

TEST_LATEST_URL="" run_install
expect_refused "no network" "could not reach"
pass "an unreachable GitHub is reported"

TEST_OS=Darwin TEST_ARCH=x86_64 run_install
expect_refused "an unsupported machine" "there is no released blorp for Darwin x86_64"
[ ! -s "$TEST_CURL_LOG" ] || fail "an unsupported machine downloaded: $(cat "$TEST_CURL_LOG")"
pass "an unsupported machine is told to build from source, and downloads nothing"

# A download of the script itself that is cut short must run nothing.
lines=$(wc -l <"$script")
for kept in $((lines / 4)) $((lines / 2)) $((lines - 1)); do
	head -n "$kept" "$script" >"$scratch/cut-short.sh"
	run_install "$scratch/cut-short.sh"
	[ ! -s "$TEST_CURL_LOG" ] || fail "the first $kept lines downloaded: $(cat "$TEST_CURL_LOG")"
done
expect_untouched "a script cut short"
pass "a script cut short downloads nothing"

printf 'install script tests passed: %s\n' "$passed"
