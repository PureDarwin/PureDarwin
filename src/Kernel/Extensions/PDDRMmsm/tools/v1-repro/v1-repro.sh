#!/bin/zsh
# v1-repro.sh - reproduce the concurrent-client GPU stall on PureDarwin on
# the X13s, and keep what the kernel said about it
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#
# Run as root from the text console or ssh, with argon not running:  zsh /v1-repro.sh [options]
#
#   -t SECONDS  how long to run (default 600)
#   -c N        churn clients: pdgltri started, drawn and exited in a loop (default 3)
#   -b N        bench clients: pdgltri bench, 1920x1080 draws and full readbacks, in a loop (default 1)
#   -V N        vulkan clients: pdvktri linear on Turnip in a loop (default 0).
#               Linear, as the default copy readback hits Turnip's UBWC sysmem corruption, which
#               Linux has too. A run is ok when it exits 0 on the Turnip device and prints PASS
#   -w SECONDS  a pdgltri run that takes longer than this counts as hung (default 30)
#   -k          keep going after the first failure (default: stop at once, so the state is fresh)
#   -A          allow argon to be running; it then counts as more GPU clients
#   -D          display soak (implies -A): run this from Terminal on the argon desktop. A ticker
#               redraws one line there 10 times a second, so neuswc renders with the GPU and flips
#               scanout the whole run. argon-session or neuswc exiting, or a display line in the
#               kernel log, counts as a failure. Watch the screen too: the ticker's clock must keep
#               moving. The driver prints its underrun count only at display release (shutdown), so
#               underruns are not seen during the run.
#   -o DIR      where results go (default /var/log/v1-repro/<date>-v1-<pdmsmv1>)
#
# The workload follows sc8280xp-display.md 21.3: the stall needs several GPU clients at once, with
# some opening and closing while another keeps submitting. One client alone runs clean.
#
# A failure is any of: a pdgltri run that exits non-zero or misdraws, one that hangs, or a kernel
# line that reports an SMMU fault, a dump, a fence or tlb wait that never completed, a timeout, or a
# GMU error the driver sees (an HFI reply with an error, or none). The driver has no path for the GMU's
# runtime messages, so an F2H_MSG_ERROR after start would go unseen.
#
# The soak gate, each from a cold boot, on the desktop's Terminal:
#   three times:  sudo zsh /v1-repro.sh -D -t 1800              display soak + 3 churn + 1 bench
#   then once:    sudo zsh /v1-repro.sh -D -c 0 -b 1 -t 300     the single-client soak
#
# V5 step 4, from a cold boot: sudo zsh /v1-repro.sh -D -V 1 -t 1800
#   the vulkan triangle in a loop next to pdgltri in a loop (3 churn, 1 bench) and the display soak
#
# Timings: every ok run's wall time goes to <kind><id>.times, and each bench run's pdgltri lines
# (draw+finish and readback, per readback format) to bench-timings.txt. summary.txt reports them,
# so two runs on the same image (pdmsmv1=2 against pdmsmv1=4, say) can be compared.
#
# Exit status: 0 nothing failed, 1 the stall reproduced, 2 could not run.

emulate -L zsh
setopt no_nomatch
PATH=/usr/sbin:/usr/bin:/bin:/sbin

duration=600 churn=3 bench=1 vk=0 hangsec=30 keep=0 allow_argon=0 display=0 out=
while getopts t:c:b:w:o:V:kAD opt; do
	case $opt in
	t) duration=$OPTARG ;;
	c) churn=$OPTARG ;;
	V) vk=$OPTARG ;;
	b) bench=$OPTARG ;;
	w) hangsec=$OPTARG ;;
	k) keep=1 ;;
	A) allow_argon=1 ;;
	D) display=1 allow_argon=1 ;;
	o) out=$OPTARG ;;
	*) print -u2 "usage: zsh $0 [-t seconds] [-c churn] [-b bench] [-V vulkan] [-w hang-seconds] [-k] [-A] [-D] [-o dir]"
	   exit 2 ;;
	esac
done

gl=/usr/sbin/pdgltri
# V5 step 4: the vulkan triangle, on Turnip only
vk_bin=/usr/bin/pdvktri
vk_icd=/usr/share/vulkan/icd.d/freedreno_icd.arm64.json
# millisecond wall clock for the run timings; without the module they are left out
zmodload zsh/datetime 2>/dev/null && have_clock=1 || have_clock=0
now_ms() { print $(( epochtime[1] * 1000 + epochtime[2] / 1000000 )) }
die() { print -u2 "v1-repro: $*"; exit 2 }
# each step on the screen before it runs, so a hang shows where it stopped
step() { print -r -- "v1-repro: $*" }

step "checking the system"
[[ $(id -u) == 0 ]] || die "run as root: reading the kernel log needs it"
[[ -x $gl ]] || die "$gl is missing from this image"
(( display || churn + bench >= 2 )) || die "the stall needs at least two GPU clients (-c plus -b), or -D"
(( churn + bench >= 1 )) || die "at least one pdgltri client is needed (-c or -b)"
(( vk == 0 )) || [[ -x $vk_bin && -e $vk_icd ]] || die "-V needs $vk_bin and $vk_icd (the a690 vulkan bundle)"

argon=no
if pgrep -x argon-session >/dev/null 2>&1 || pgrep -x neuswc >/dev/null 2>&1; then
	argon=yes
	(( allow_argon )) || die "argon is running. Stop it first (see the notes that came with this
script), or pass -A to run alongside it as extra GPU clients."
fi
# the display soak needs the compositor up, and this script's output on its screen
display_pids=
if (( display )); then
	display_pids=$(pgrep -x neuswc 2>/dev/null | tr '\n' ' ')
	[[ -n $display_pids ]] || die "-D needs argon running (neuswc not found): boot to the desktop and
run this from Terminal there"
	display_pids="$display_pids$(pgrep -x argon-session 2>/dev/null | tr '\n' ' ')"
	[[ -t 1 ]] || die "-D needs a terminal on the argon desktop for its ticker (stdout is not a tty)"
	# neuswc says how it composites; a CPU fallback would make the soak flip without the GPU
	display_mode=$(grep -h -E 'neuswc: .*(on the CPU|back to the CPU|compositing with GL|flip pair|scanning out the GL)' \
		/var/log/argon.log /var/log/neuswc.log 2>/dev/null | tail -1)
	if [[ $display_mode == *'the CPU'* ]]; then
		die "neuswc composites on the CPU ($display_mode). Set GFX=gles (or remove GFX=)
in /Library/Preferences/org.puredarwin.argon.conf and reboot"
	fi
	[[ -n $display_mode ]] || display_mode="unknown (no neuswc renderer line in /var/log/argon.log)"
	# the soak is GPU-rendered flips on the DPU: neuswc on the boot framebuffer flips nothing
	if dmesg 2>/dev/null | grep -q 'PDDRMFramebuffer: the drm kext has no display client' &&
	   ! dmesg 2>/dev/null | grep -q 'PDDRMFramebuffer: display 0 '; then
		die "PDDRMmsm has no display client (dmesg: 'the drm kext has no display client'), so neuswc
draws to the boot framebuffer and nothing flips on the DPU. The display soak needs the DPU path"
	fi
	if grep -h 'neuswc: ' /var/log/argon.log /var/log/neuswc.log 2>/dev/null | tail -40 | grep -q 'drawing to IOGOPFramebuffer'; then
		die "neuswc draws to IOGOPFramebuffer (the boot framebuffer), not PDDRMFramebuffer: no DPU flips"
	fi
fi

step "reading boot-args"
bootargs=$(sysctl -n kern.bootargs 2>/dev/null)
v1=$(print -r -- "$bootargs" | sed -n 's/.*pdmsmv1=\([0-9][0-9]*\).*/\1/p')
v1=${v1:-0}
stamp=$(date +%Y%m%d-%H%M%S)
# the clock starts at 1970 on every boot, so two runs can get the same stamp: never reuse a directory
if [[ -z $out ]]; then
	out=/var/log/v1-repro/$stamp-v1-$v1
	local_n=2
	while [[ -e $out ]]; do out=/var/log/v1-repro/$stamp-v1-$v1-$local_n; (( local_n++ )); done
fi
mkdir -p "$out" || die "cannot create $out"
rm -f "$out/STOP" "$out/FAILURES"

log() { print -r -- "$(date +%H:%M:%S) $*" | tee -a "$out/run.log" }

# --- the kernel log, read as it grows ---------------------------------------------------------
# a failure line: a fault status that is not zero, the fault walk, a dump, a wait that never ended.
# fsr is printed as 8 hex digits; bits 10:9 (0x600) are FORMAT, not a fault, so 0x00000400 is
# clean. The fsr clause matches any set bit outside 0x600: digits 1-5, bit 8 or 11 in digit 6, digits 7-8
events='smmu500: bank [01] \([a-z]*\) fsr 0x([0-9a-f]{0,4}[1-9a-f][0-9a-f]{3}|[0-9a-f]{5}[135789a-f][0-9a-f]{2}|[0-9a-f]{6}[1-9a-f][0-9a-f]|[0-9a-f]{7}[1-9a-f])|sgfsr 0x0*[1-9a-f]|smmu500: bank [01] walk|a6xx: dump|never completed|timed out|ahb fence status|fence [0-9]* never|pd msm: watch:|wait for fence [0-9]* past|pd msm: va:|pd msm: display underruns|display teardown incomplete|hfi [0-9]* acknowledged, error [1-9]|hfi [0-9]*: no acknowledgement|doorbell but queue 1 empty'
seen=0
step "reading the kernel log into $out"
dmesg >"$out/dmesg-start.txt" 2>/dev/null || die "dmesg failed"
seen=$(wc -l <"$out/dmesg-start.txt")
seen=$((seen + 0))
kernel_scan() {
	local total
	dmesg >"$out/.dmesg" 2>/dev/null || return
	total=$(wc -l <"$out/.dmesg")
	total=$((total + 0))
	# msgbuf wrapped: take all of it once rather than miss lines
	(( total < seen )) && seen=0
	tail -n +$((seen + 1)) "$out/.dmesg" >"$out/.new"
	seen=$total
	grep 'pd msm' "$out/.new" >>"$out/kernel-pdmsm.txt"
	if grep -E "$events" "$out/.new" >>"$out/kernel-events.txt"; then
		print "kernel event" >>"$out/FAILURES"
		(( keep )) || : >"$out/STOP"
	fi
}

# --- record what is being tested --------------------------------------------------------------
{
	print "date: $(date)"
	print "uname: $(uname -a)"
	print "boot-args: $bootargs"
	print "pdmsmv1: $v1"
	print "argon running: $argon"
	print "display soak: $( (( display )) && print "on, watching pids $display_pids; renderer: $display_mode" || print off)"
	print "uptime: $(uptime 2>/dev/null) (the gate wants a cold boot per run)"
	print "options: -t $duration -c $churn -b $bench -V $vk -w $hangsec keep=$keep"
	print "pdgltri md5: $(md5 -q $gl 2>/dev/null)"
	print "kernel:"
	grep -E 'pd msm: pdmsmv1|smmu500: bank [01] ttbr0|pd msm: smmu500: scr0' "$out/dmesg-start.txt" | sed 's/^/    /'
	if grep -q 'pd msm: pdmsmv1' "$out/dmesg-start.txt"; then
		print "    (experiment kernel: pdmsmv1 picks the table walk mode)"
	elif grep -q 'tcr 0x00800010' "$out/dmesg-start.txt"; then
		print "    (non-cacheable table walks: the V1 fix)"
	else
		print "    (coherent table walks: a kernel from before the V1 fix)"
	fi
} >"$out/env.txt"
log "results in $out"
sed 's/^/    /' "$out/env.txt" | tee -a "$out/run.log"

# --- one client first: the GPU has to work at all ---------------------------------------------
log "single pdgltri, to start the GPU (if the machine freezes here, the first GPU open froze it)"
# on disk before the GPU is touched: a hard freeze in the next step loses nothing written so far
sync
$gl >"$out/first.txt" 2>&1
if ! grep -q 'triangle drawn and read back' "$out/first.txt" || ! grep -q 'GL_RENDERER FD690' "$out/first.txt"; then
	sed 's/^/    /' "$out/first.txt"
	kernel_scan
	die "a single pdgltri did not draw: the GPU is not working, which is not the V1 stall"
fi
kernel_scan
if (( vk )); then
	log "single pdvktri on Turnip"
	env VK_DRIVER_FILES=$vk_icd $vk_bin linear /var/tmp/v1-repro-vk0.ppm >"$out/first-vk.txt" 2>&1
	if ! grep -q '^pdvktri: PASS' "$out/first-vk.txt" || ! grep -q '^pdvktri: device Turnip' "$out/first-vk.txt"; then
		sed 's/^/    /' "$out/first-vk.txt"
		kernel_scan
		die "a single pdvktri did not pass on Turnip: vulkan is not working"
	fi
	kernel_scan
fi

# --- the clients --------------------------------------------------------------------------------
# one line per run in <kind><id>.log: ok, FAIL <status>, or HANG
worker() {
	local kind=$1 id=$2 n=0 pid ticks rc cur wlog stuck=0 start_ms=0 end_ms=0
	local -a args
	[[ $kind == bench ]] && args=(bench)
	# a vulkan client: pdvktri on Turnip, a ppm of its own
	local -a cmd=($gl $args)
	[[ $kind == vk ]] && cmd=(env VK_DRIVER_FILES=$vk_icd $vk_bin linear /var/tmp/v1-repro-vk$id.ppm)
	wlog="$out/$kind$id.log"
	cur="$out/.$kind$id.cur"
	while [[ ! -e $out/STOP ]]; do
		n=$((n + 1))
		(( have_clock )) && start_ms=$(now_ms)
		$cmd >"$cur" 2>&1 &
		pid=$!
		ticks=0
		while kill -0 $pid 2>/dev/null; do
			sleep 0.2
			ticks=$((ticks + 1))
			if (( ticks == hangsec * 5 )); then
				print "HANG run $n pid $pid $(date +%H:%M:%S)" >>"$wlog"
				cp "$cur" "$out/fail-$kind$id-run$n.txt"
				print "hang $kind$id run $n" >>"$out/FAILURES"
				(( keep )) || : >"$out/STOP"
				kill -9 $pid 2>/dev/null
			fi
			# still there a minute after kill -9: it sits in a kernel wait that does not end
			if (( ticks >= (hangsec + 60) * 5 )); then
				print "STUCK run $n pid $pid: alive 60s after kill -9 $(date +%H:%M:%S)" >>"$wlog"
				print "stuck $kind$id run $n" >>"$out/FAILURES"
				stuck=1
				break
			fi
		done
		(( stuck )) && break
		wait $pid 2>/dev/null
		rc=$?
		(( have_clock )) && end_ms=$(now_ms)
		(( ticks >= hangsec * 5 )) && continue
		if [[ $kind == vk ]]; then
			if (( rc == 0 )) && grep -q '^pdvktri: PASS' "$cur" && grep -q '^pdvktri: device Turnip' "$cur"; then
				print ok >>"$wlog"
				(( have_clock && end_ms >= start_ms )) && print "$n $(( end_ms - start_ms ))" >>"$out/$kind$id.times"
			else
				print "FAIL status $rc run $n $(date +%H:%M:%S): $(grep -E '^pdvktri: (device|FAIL|.*failed)' "$cur" | tr '\n' ' ')" >>"$wlog"
				cp "$cur" "$out/fail-$kind$id-run$n.txt"
				print "fail $kind$id run $n status $rc" >>"$out/FAILURES"
				(( keep )) || : >"$out/STOP"
			fi
		elif (( rc == 0 )) && grep -q 'triangle drawn and read back' "$cur" && grep -q 'GL_RENDERER FD690' "$cur"; then
			print ok >>"$wlog"
			# the wall clock can step back mid-run (seen: about -750 ms), and zsh has no monotonic one
			(( have_clock && end_ms >= start_ms )) && print "$n $(( end_ms - start_ms ))" >>"$out/$kind$id.times"
			[[ $kind == bench ]] && grep '^pdgltri: bench ' "$cur" | sed "s/^/$kind$id $n /" >>"$out/bench-timings.txt"
		elif (( rc == 0 )) && grep -q 'triangle drawn and read back' "$cur"; then
			# drawn, but not by the A690: Mesa fell back to software
			print "FAIL not on the gpu run $n $(date +%H:%M:%S): $(grep GL_RENDERER "$cur")" >>"$wlog"
			cp "$cur" "$out/fail-$kind$id-run$n.txt"
			print "fail $kind$id run $n not on the gpu ($(grep -o 'GL_RENDERER.*' "$cur"))" >>"$out/FAILURES"
			(( keep )) || : >"$out/STOP"
		else
			print "FAIL status $rc run $n $(date +%H:%M:%S)" >>"$wlog"
			cp "$cur" "$out/fail-$kind$id-run$n.txt"
			print "fail $kind$id run $n status $rc" >>"$out/FAILURES"
			(( keep )) || : >"$out/STOP"
		fi
	done
}

count() { cat "$out"/churn*.log(N) "$out"/bench*.log(N) "$out"/vk*.log(N) </dev/null | grep -c "$1" }

# free memory, in pages: a leak that runs the machine out shows here before allocations block
mem() { sysctl -n vm.page_free_count 2>/dev/null || print '?' }

status() {
	log "t+$((SECONDS - t0))s: runs ok $(count '^ok$'), failed $(count '^FAIL'), hung $(count '^HANG'), kernel events $(grep -c . "$out/kernel-events.txt"), free pages $(mem)$( (( display )) && print ", display ticks $(cat "$out/.ticks" 2>/dev/null || print 0)")"
}

: >"$out/kernel-events.txt"
after=
log "starting $churn churn, $bench bench and $vk vulkan clients for ${duration}s, free pages $(mem)"
t0=$SECONDS
# the display soak's load: one terminal line redrawn 10 times a second, each a GPU composite and flip
ticker() {
	local n=0
	while [[ ! -e $out/STOP ]]; do
		n=$((n + 1))
		printf '\r  display ticker %6d  %s  t+%ds ' $n "$(date +%H:%M:%S)" $((SECONDS - t0))
		print $n >"$out/.ticks"
		sleep 0.1
	done
	print
}
display_check() {
	local p
	for p in ${=display_pids}; do
		if ! kill -0 $p 2>/dev/null; then
			print "display: pid $p ($(ps -o comm= -p $p 2>/dev/null || print gone)) exited at t+$((SECONDS - t0))s" >>"$out/FAILURES"
			log "display: compositor process $p exited"
			(( keep )) || : >"$out/STOP"
			display_pids=${display_pids//$p/}
		fi
	done
}
(( display )) && { ticker & }
# not seq: toybox seq 1 0 counts down and prints 1 0, so -c 0 started two churn clients
for (( i = 1; i <= churn; i++ )); do worker churn $i & done
for (( i = 1; i <= bench; i++ )); do worker bench $i & done
for (( i = 1; i <= vk; i++ )); do worker vk $i & done

last=$SECONDS
while [[ ! -e $out/STOP ]] && (( SECONDS - t0 < duration )); do
	sleep 2
	kernel_scan
	(( display )) && display_check
	if (( SECONDS - last >= 30 )); then
		status
		last=$SECONDS
	fi
done
: >"$out/STOP"
log "stopping: $( [[ -s $out/FAILURES ]] && print "first failure: $(head -1 "$out/FAILURES")" || print "time is up" )"
# where the clients are: state, wait channel and cpu time, three times 5 s apart. cpu time that
# keeps rising means a thread spinning in the kernel, a fixed wait channel one asleep on it
if [[ -s $out/FAILURES ]]; then
	for i in 1 2 3; do
		{ date +%H:%M:%S; print "free pages $(mem)"; sysctl vm 2>/dev/null | grep -E 'page_(free|speculative|purgeable|wire)_count|vm_page_free_wanted'
		  ps -axo pid,ppid,stat,wchan,time,command 2>&1 || ps -ax 2>&1; } \
			>"$out/ps-$i.txt"
		grep -E 'pdgltri|neuswc|argon-session|^ *PID ' "$out/ps-$i.txt" | sed "s/^/    ps $i: /" | tee -a "$out/run.log"
		kernel_scan
		sleep 5
	done
fi
# a hung client may sit in the kernel until its own waits time out
wait
kernel_scan
status

# --- after: is the GPU still usable? ----------------------------------------------------------
if grep -q '^stuck' "$out/FAILURES" 2>/dev/null; then
	after="not tried: a client is stuck in the kernel (reboot before the next run)"
else
	log "single pdgltri after the run"
	$gl >"$out/after.txt" 2>&1 &
	pid=$!
	ticks=0
	while kill -0 $pid 2>/dev/null && (( ticks < hangsec * 5 )); do sleep 0.2; ticks=$((ticks + 1)); done
fi
if [[ -n $after ]]; then
	:
elif kill -0 $pid 2>/dev/null; then
	after="hung (the GPU is wedged: reboot before the next run)"
	kill -9 $pid 2>/dev/null
elif grep -q 'triangle drawn and read back' "$out/after.txt"; then
	after="ok"
else
	after="failed (reboot before the next run)"
fi
sleep 1
kernel_scan
dmesg >"$out/dmesg-end.txt" 2>/dev/null
dticks=$(cat "$out/.ticks" 2>/dev/null || print 0)
rm -f "$out/.dmesg" "$out/.new" "$out"/.*.cur "$out/.ticks"

# --- summary ------------------------------------------------------------------------------------
# count, mean, median, p90, min and max of the numbers on stdin, one per line. Plain zsh: the
# image's toybox awk/sort printed nothing here on the X13s (the 1-3 soaks' summaries came out empty)
stats() {
	local -a v; local x; local -F t=0; local -i n p
	# numbers only, and no negatives (a wall clock step back); the image's zsh let -755 through <->
	while read -r x; do [[ $x == [0-9]* && $x != *[^0-9.]* ]] && v+=$x; done
	n=${#v}
	(( n )) || { print "no samples"; return }
	v=(${(on)v})
	for x in $v; do (( t += x )); done
	p=$(( (n * 9 + 5) / 10 )); (( p < 1 )) && p=1; (( p > n )) && p=n
	local -F med
	local -i m=$(( (n + 1) / 2 ))
	if (( n % 2 )); then med=$v[m]; else med=$(( (v[m] + v[m + 1]) / 2.0 )); fi
	printf "n %d, mean %.1f, median %.1f, p90 %.1f, min %.1f, max %.1f\n" $n $(( t / n )) $med $v[p] $v[1] $v[n]
}

timings() {
	local f kind line
	local -a w
	print "Timings, in ms (wall: from starting pdgltri to its exit, ok runs only):"
	if (( ! have_clock )); then
		print "    wall times: not taken (no zsh/datetime)"
	else
		for kind in churn bench vk; do
			print -n "    $kind wall: "
			for f in "$out"/$kind*.times(N); do
				while read -r line; do w=(${=line}); print -- $w[2]; done <"$f"
			done | stats
		done
	fi
	if [[ -s $out/bench-timings.txt ]]; then
		# lines are "bench1 N pdgltri: bench FORMAT ITER draw+finish D ms, readback R ms, ..."; pdgltri
		# draws and reads back 4 times per format and the first of each is a warm-up
		local -A draw read
		while read -r line; do
			w=(${=line})
			[[ $w[6] == 0 ]] && continue
			draw[$w[5]]+="$w[8] "; read[$w[5]]+="$w[11] "
		done <"$out/bench-timings.txt"
		for f in rgba bgra bgra-rowlen; do
			print -n "    bench $f draw+finish: "; print -l -- ${=draw[$f]} | stats
			print -n "    bench $f readback: "; print -l -- ${=read[$f]} | stats
		done
	fi
	print
}

{
	print "V1 repro, pdmsmv1=$v1, $churn churn + $bench bench + $vk vulkan clients$( (( display )) && print " + display soak"), $((SECONDS - t0))s"
	if [[ -s $out/FAILURES ]]; then
		print "RESULT: REPRODUCED"
	else
		print "RESULT: not reproduced"
	fi
	print
	for f in "$out"/churn*.log(N) "$out"/bench*.log(N) "$out"/vk*.log(N); do
		print "    ${f:t:r}: ok $(grep -c '^ok$' $f), failed $(grep -c '^FAIL' $f), hung $(grep -c '^HANG' $f), stuck $(grep -c '^STUCK' $f)"
	done
	print "    GPU after the run: $after"
	if (( display )); then
		print "    display: $dticks ticker redraws in $((SECONDS - t0))s (about $(( dticks / (SECONDS - t0 > 0 ? SECONDS - t0 : 1) ))/s), compositor $( grep -q '^display:' "$out/FAILURES" 2>/dev/null && print "EXITED" || print "still running")"
		print "    display underruns: the driver prints its count only when the display is released (driver"
		print "    stop or shutdown), so this run cannot see it. Check the ticker's clock kept moving on screen"
	fi
	print
	if [[ -s $out/FAILURES ]]; then
		print "Failures, in order:"
		sed 's/^/    /' "$out/FAILURES" | uniq -c | head -20
		print
	fi
	if [[ -s $out/kernel-events.txt ]]; then
		print "Kernel events (first 40 of $(grep -c . $out/kernel-events.txt)):"
		head -40 "$out/kernel-events.txt" | sed 's/^/    /'
		print
		if grep -q 'walk 0x' "$out/kernel-events.txt"; then
			print "Fault walk: uc is the table in memory, wb what the SMMU's coherent walk can see."
			print "    uc valid, wb 0 (DIFFER)  stale cache line: try pdmsmv1=2 or 4"
			print "    uc and wb both valid     the table maps it: the walk missed the write, try pdmsmv1=1"
			print "    both 0                   really unmapped: a buffer lifetime bug, not ordering"
			print
		fi
	fi
	timings
	print "Files: $out"
} >"$out/summary.txt"
print
cat "$out/summary.txt"
sync
[[ -s $out/FAILURES ]] && exit 1
exit 0
