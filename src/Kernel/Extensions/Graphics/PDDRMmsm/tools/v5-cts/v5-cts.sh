#!/bin/zsh
# v5-cts.sh - a dEQP-VK subset on one driver, a log per group
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   sudo zsh /usr/local/deqp-vk/v5-cts.sh [turnip|lavapipe] [group ...]
#
# with no groups, the six below. Results go to /var/log/v5-cts/<driver>-<time>/: a .qpa log and the
# runner's output per group, and summary.txt with the runner's tally and every case that did not pass
# or was not supported. Plain zsh, no awk or sort: toybox's printed nothing in V1. The same script runs
# under Linux, with DEQP the deqp-vk directory and ICD its manifest
emulate -L zsh
setopt extended_glob

driver=${1:-turnip}
(( $# )) && shift
# quoted: the patterns are dEQP's, not file globs
if (( $# )); then
	groups=( "$@" )
else
	groups=( 'dEQP-VK.api.smoke.*' 'dEQP-VK.api.info.*' 'dEQP-VK.memory.allocation.basic.*'
		'dEQP-VK.synchronization.basic.*' 'dEQP-VK.compute.pipeline.basic.*'
		'dEQP-VK.pipeline.monolithic.render_to_image.core.*' )
fi
DEQP=${DEQP:-/usr/local/deqp-vk}
case $driver in
turnip) ICD=${ICD:-/usr/share/vulkan/icd.d/freedreno_icd.arm64.json} ;;
lavapipe) ICD=${ICD:-/usr/share/vulkan/icd.d/lvp_icd.arm64.json} ;;
*) print -u2 "usage: $0 [turnip|lavapipe] [group ...]"; exit 2 ;;
esac
out=/var/log/v5-cts/$driver-$(date +%Y%m%d-%H%M%S)
mkdir -p $out || exit 1
cd $DEQP || exit 1

# the runner prints "Test case 'name'.." and then, indented, "Pass (detail)", "Fail (detail)", ...
not_passed() {
	local line case_name
	while IFS= read -r line; do
		if [[ $line == "Test case '"* ]]; then
			case_name=${line#Test case \'}
			case_name=${case_name%%\'*}
		elif [[ $line == '  '(Fail|Crash|ResourceError|InternalError|Timeout|QualityWarning|CompatibilityWarning)(| \(*) ]]; then
			print -r -- "  $case_name:$line"
		fi
	done < $1
}

{
	print "v5-cts: $driver ($ICD), deqp-vk $DEQP, $(uname -srm)"
	for g in $groups; do
		name=${g%.\*}
		name=${${name#dEQP-VK.}//./-}
		start=$(date +%s)
		VK_DRIVER_FILES=$ICD ./deqp-vk --deqp-archive-dir=$DEQP --deqp-case=$g \
			--deqp-log-filename=$out/$name.qpa --deqp-log-images=disable --deqp-log-shader-sources=disable \
			> $out/$name.out 2>&1
		rc=$?
		# the closing tally: "  Passed:        12/14 (85.7%)" and the like
		tally=()
		while IFS= read -r line; do
			[[ $line == ' '#(Passed|Failed|Not supported|Warnings|Waived):* ]] || continue
			line=${line## #}
			tally+=( "${line%% \(*}" )
		done < $out/$name.out
		print "v5-cts: $g: exit $rc, $(( $(date +%s) - start )) s, ${(j:, :)tally}"
		not_passed $out/$name.out | head -60
	done
} 2>&1 | tee $out/summary.txt
print "v5-cts: results in $out"
