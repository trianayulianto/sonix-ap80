#!/usr/bin/env bash
# Shared plumbing for the four Xvfb + SDL simulator smoke scripts.
#
# Sourcing this file only defines functions. It must never start a process,
# change directory, install a trap, or delete a file: every caller keeps its
# own PID ownership, cleanup contract, fixture checks, clicks and assertions.
#
# The caller supplies `fail` (each script has its own message prefix) and sets
# XVFB_PID/WINDOW in its own shell.

# Poll a predicate at 100 ms intervals. `description` is the caller's text;
# failure goes through the invoker's `fail`, so each script keeps its prefix.
wait_for() {
	local description=$1
	local attempts=$2
	shift 2
	for ((i = 0; i < attempts; i++)); do
		if "$@"; then
			return 0
		fi
		sleep 0.1
	done
	fail "timed out waiting for $description"
}

# Copy the freshly built host binary and the R1 resources into the scratch
# run directory. The caller has already created $run/usr/resource and checked
# that the binary exists.
host_smoke_copy_player() {
	local root=$1
	local player=$2
	local run=$3
	cp "$player/sonix_player_host" "$run/"
	cp -a "$root/sonix-packer/assets/R1/usr/resource/." "$run/usr/resource/"
}

# Start the private Xvfb display, wait for its display number, and export
# DISPLAY. Sets XVFB_PID in the caller's shell; the caller's cleanup owns it.
# $3 is the wait description so the audiobook script can keep its wording.
host_smoke_start_xvfb() {
	local work=$1
	local display_file=$2
	local description=${3:-Xvfb}
	Xvfb -nolisten unix -listen tcp -ac -displayfd 3 -screen 0 600x900x24 \
		>"$work/xvfb.stdout" 2>"$work/xvfb.log" 3>"$display_file" &
	XVFB_PID=$!
	wait_for "$description" 50 test -s "$display_file"
	export DISPLAY="localhost:$(cat "$display_file")"
}

# Poll for the player's visible window and print its id (empty on timeout).
# The caller decides whether an empty result is fatal and with which message.
host_smoke_wait_window() {
	local pid=$1
	local i window=""
	for ((i = 0; i < 100; i++)); do
		window=$(xdotool search --onlyvisible --pid "$pid" 2>/dev/null | head -n 1 || true)
		[[ -n "$window" ]] && break
		sleep 0.1
	done
	printf '%s' "$window"
}

# SDL maps the window before LVGL starts handling input. Each launch has its
# own log; start the settling interval from that run's event loop, not X11.
host_smoke_wait_home() {
	local log=$1
	wait_for "the simulator event loop in $log" 200 grep -Fqs 'Entering main event loop...' "$log"
	# The default splash intercepts taps for up to 1200 ms; the Home glide
	# (260 ms) also parks the real tiles off-screen while it runs.
	sleep 1.5
}
