// geometry-import.swift - the CGPoint, CGSize and CGRect conveniences reach a file that imports Foundation before CoreGraphics
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation
import CoreGraphics

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

setbuf(stdout, nil)
let r = CGRect(x: 1, y: 2, width: 30, height: 40)
check(CGSize.zero == CGSize(width: 0, height: 0), "CGSize.zero")
check(CGPoint.zero == CGPoint(x: 0, y: 0), "CGPoint.zero")
check(r.maxX == 31 && r.midY == 22 && r.width == 30, "CGRect members")
check(Set([r, r]).count == 1, "CGRect is Hashable")
print("DONE")
