#!/usr/bin/env bash
# Exercise `scripts/ci status` (which `scripts/land status` runs on the CI host)
# against a fake Docker: it must list every run the daemon is running, a
# before-landing run started from another checkout included, once each.
set -euo pipefail

repo_root=$(cd "$(dirname "$0")/../../.." && pwd -P)
scratch=$(mktemp -d "${TMPDIR:-/tmp}/blorp ci status.XXXXXX")
export FAKE_DOCKER="$scratch/docker"
mkdir -p "$FAKE_DOCKER/containers" "$scratch/bin" "$scratch/seeds"
# Stands in for the daemon. A container is a folder holding its labels; `start`
# marks it started and waits for $FAKE_DOCKER/release, and `ps` lists the
# started ones. It knows only the subcommands scripts/ci uses.
cat >"$scratch/bin/docker" <<'SH'
#!/bin/bash
set -euo pipefail
containers=$FAKE_DOCKER/containers
command=$1
shift
case $command in
	info | image) ;;
	build) cat >/dev/null ;;
	cp) if [ "$1" = - ]; then cat >/dev/null; fi ;;
	create)
		labels=""
		while [ $# -gt 0 ] && [ "${1#--}" != "$1" ]; do
			case $1 in
				--name) name=$2 ;;
				--label) labels="$labels$2"$'\n' ;;
			esac
			shift 2
		done
		mkdir "$containers/$name"
		printf '%s' "$labels" >"$containers/$name/labels" ;;
	start)
		touch "$containers/$2/started"
		while [ ! -e "$FAKE_DOCKER/release" ]; do sleep 0.1; done ;;
	rm) rm -rf "$containers/$2" ;;
	ps)
		[ ! -e "$FAKE_DOCKER/down" ] || { echo "Cannot connect to the Docker daemon" >&2; exit 1; }
		key="" format=""
		while [ $# -gt 0 ]; do
			case $1 in
				--filter) key=${2#label=} ;;
				--format) format=$2 ;;
			esac
			shift 2
		done
		for dir in "$containers"/*/; do
			[ -e "$dir/started" ] && grep -q "^$key=" "$dir/labels" || continue
			line=$format
			while IFS== read -r label value; do
				line=${line//"{{.Label \"$label\"}}"/$value}
			done <"$dir/labels"
			printf '%s\n' "${line//"{{.Status}}"/Up 1 second}"
		done ;;
	*) echo "fake docker: unknown subcommand $command" >&2; exit 2 ;;
esac
SH
chmod +x "$scratch/bin/docker"
export PATH="$scratch/bin:$PATH"
export BLORP_CI_SEED_STORE="$scratch/seeds" BLORP_CI_LINK_CACHE="$scratch/link-cache"

release_containers() { touch "$FAKE_DOCKER/release"; }
trap 'release_containers; wait; rm -rf "$scratch"' EXIT
passed=0
fail() { printf 'FAIL: %s\n' "$*" >&2; exit 1; }
pass() { passed=$((passed + 1)); printf 'PASS: %s\n' "$*"; }

# A checkout holds scripts/ci and the one commit it tests. The two stand for
# the CI host's clone and the worktree a landing starts its before-landing run
# from: each keeps its own records, and they share the one fake daemon.
make_checkout() {
	mkdir -p "$scratch/$1/scripts/ci-image"
	cp "$repo_root/scripts/ci" "$scratch/$1/scripts/ci"
	echo 'FROM scratch' >"$scratch/$1/scripts/ci-image/Dockerfile"
	git -C "$scratch/$1" init --quiet
	git -C "$scratch/$1" add .
	git -C "$scratch/$1" -c user.name=test -c user.email=test@example.invalid \
		-c commit.gpgsign=false commit --quiet -m fixture
}
make_checkout clone
make_checkout worktree

status_of() { (cd "$scratch/$1" && scripts/ci status); }
wait_for_started() {
	local tries=0
	while [ "$(find "$FAKE_DOCKER/containers" -name started | wc -l)" -lt "$1" ]; do
		tries=$((tries + 1))
		[ "$tries" -lt 100 ] || fail "$1 containers did not start"
		sleep 0.1
	done
}
wait_for_removed() {
	local tries=0
	while [ -n "$(ls "$FAKE_DOCKER/containers")" ]; do
		tries=$((tries + 1))
		[ "$tries" -lt 100 ] || fail "the containers did not finish"
		sleep 0.1
	done
}
# The lines of a status listing that name a run and its state.
headers() { grep -E '^[^ ]'; }

# A before-landing run from the worktree, and a recorded one on the clone.
(cd "$scratch/worktree" && scripts/ci --job linux-arm64-clang >"$scratch/worktree.out" 2>&1) &
wait_for_started 1
# Its runner is killed below, and the subshell that waits for it would report that.
(cd "$scratch/clone" && scripts/ci --job tsan >"$scratch/clone.out" 2>&1) 2>/dev/null &
clone_runner=$!
wait_for_started 2

clone_status=$(status_of clone)
worktree_run=$(basename "$scratch"/worktree/build/ci/*/)
clone_run=$(basename "$scratch"/clone/build/ci/*/)
[ "$(headers <<<"$clone_status" | grep -c .)" = 2 ] || fail "the clone lists each run once: $clone_status"
grep -qx "$worktree_run running" <<<"$clone_status" \
	|| fail "the clone does not list the worktree's before-landing run: $clone_status"
grep -qx '  linux-arm64-clang  *running  *Up 1 second' <<<"$clone_status" \
	|| fail "the worktree's job is not listed running: $clone_status"
grep -qx "$clone_run running" <<<"$clone_status" || fail "the clone's own run is not running: $clone_status"
grep -qx '  tsan  *running  *Up 1 second' <<<"$clone_status" \
	|| fail "the clone's own job is not listed under its record: $clone_status"
case $worktree_run in *-before-*) ;; *) fail "the run's name does not say before landing: $worktree_run" ;; esac
pass "a running before-landing run started elsewhere is listed with its commit, kind, state and job"
pass "a recorded run is listed once, its running job under its record"

# A run whose runner was killed still has containers: it is died, and still busy.
clone_pid=$(cat "$scratch/clone/build/ci/$clone_run/pid")
kill -9 "$clone_pid"
wait "$clone_runner" || true
died_status=$(status_of clone)
grep -qx "$clone_run died" <<<"$died_status" || fail "a killed run is not died: $died_status"
grep -qx '  tsan  *running  *Up 1 second' <<<"$died_status" \
	|| fail "a died run's running job is not listed: $died_status"
pass "a died run lists the jobs its containers still run"

# With no daemon to ask, the records still list, and the output says so.
touch "$FAKE_DOCKER/down"
down_status=$(status_of clone)
grep -qx "$clone_run died" <<<"$down_status" || fail "records are not listed without a daemon: $down_status"
grep -q 'Cannot connect to the Docker daemon' <<<"$down_status" \
	|| fail "the output does not say why Docker could not be asked: $down_status"
rm "$FAKE_DOCKER/down"
pass "an unreachable daemon is reported beside the records"

# Once its containers end, a run is the record of whichever checkout started it.
release_containers
wait_for_removed
wait
finished_status=$(status_of worktree)
grep -qx "$worktree_run passed" <<<"$finished_status" || fail "the finished run did not pass: $finished_status"
! grep -q 'running' <<<"$finished_status" || fail "a finished run is still listed running: $finished_status"
[ "$(headers <<<"$(status_of clone)" | grep -c .)" = 1 ] || fail "the clone still lists the worktree's run"
pass "a finished run leaves the daemon's list and keeps its record"

printf '%d passed\n' "$passed"
