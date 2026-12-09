#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# security(1) generic passwords, as a command line program keeps its login: sh security.sh, as a user and with sudo.
# Uses a throwaway service name and value.
S=pd-security-test-$$
fail=0
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: got '$2' want '$3'"; fail=1; fi; }
security add-generic-password -a test -s $S -w x -U; check add $? 0
check find "$(security find-generic-password -s $S -w)" x
security add-generic-password -a test -s $S -w y 2>/dev/null; check duplicate $? 45
security add-generic-password -a test -s $S -X 7a7a -U; check update-hex "$(security find-generic-password -a test -s $S -w)" zz
printf 'add-generic-password -U -a "test" -s "%s" -X "6869"\n' $S | security -i; check stdin-add $? 0
check stdin-find "$(security find-generic-password -a test -s $S -w)" hi
security delete-generic-password -s $S >/dev/null; check delete $? 0
security find-generic-password -s $S -w 2>/dev/null; check gone $? 44
exit $fail
