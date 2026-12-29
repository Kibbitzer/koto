#!/usr/bin/env bash
# Host check (needs `make host`): what koto.sh learns from a run (alive.c). The heartbeat's count
# moves while the main loop runs; three beats after the first frame the start counts as healthy and
# <state>/starts is deleted; before that it stays. The count goes on from the file's (a re-execute),
# rewritten in place at a fixed width. Run from the repo root.
set -u
export SDL_VIDEODRIVER=dummy
bin=build/host/koto
tmp=$(mktemp -d /tmp/r1aliveXXXXXX)
trap 'rm -rf "$tmp"' EXIT
fail=0
ok() { echo "ok: $1"; }
bad() { echo "FAIL: $1"; fail=1; }

run() { # name beat_ms condition...: ends the app once the condition holds (after 60 s all the same)
	local name=$1 beat=$2 i
	shift 2
	mkdir -p "$tmp/$name"
	echo 2 >"$tmp/$name/starts"
	R1_STATE_DIR=$tmp/$name R1_ALIVE=$tmp/$name.alive R1_ALIVE_MS=$beat "$bin" >"$tmp/$name.log" 2>&1 &
	for ((i = 0; i < 600; i++)); do
		"$@" "$name" && break
		sleep 0.1
	done
	kill "$!"
	wait "$!"
}

beats() { local n; n=$(cat "$tmp/$1.alive" 2>/dev/null); echo "$((10#${n:-0}))"; } # name
healthy() { [ "$(beats "$1")" -ge 5 ] && [ ! -e "$tmp/$1/starts" ]; }
went_on() { [ "$(beats "$1")" -gt 105 ]; }
# Well past its first frame, by the shortest beat: three more would have made it healthy.
started() { [ "$(beats "$1")" -ge 1 ] && sleep 2; }

run fast 200 healthy
beats=$(cat "$tmp/fast.alive" 2>/dev/null)
[ "${beats:-0}" -ge 5 ] && ok "the heartbeat moves ($beats beats)" || bad "the heartbeat: '${beats:-}'"
[ ! -e "$tmp/fast/starts" ] && ok "a healthy run clears the count of failed starts" || bad "starts kept: $(cat "$tmp/fast/starts")"

printf '0000000100\n' >"$tmp/cont.alive"
run cont 200 went_on
beats=$(cat "$tmp/cont.alive")
size=$(wc -c <"$tmp/cont.alive")
[ "$((10#$beats))" -gt 105 ] && [ "$size" = 11 ] && ok "the count goes on from the file's ($beats)" || bad "the count after 100: '$beats' ($size bytes)"

run slow 60000 started
[ "$(cat "$tmp/slow/starts" 2>/dev/null)" = 2 ] && ok "a run too short to be healthy keeps the count" || bad "starts: $(cat "$tmp/slow/starts" 2>/dev/null)"

exit $fail
