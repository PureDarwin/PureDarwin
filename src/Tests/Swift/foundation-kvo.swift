// foundation-kvo.swift - Swift key-value observing and Set bridging, the same output on macOS and PD
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

// PD's KVO has no isa-swizzling, so changes are announced by hand, which notifies once on both
final class Model: NSObject {
	@objc var count = 0
	@objc var name: String? = "a"

	func setCount(_ v: Int) {
		willChangeValue(for: \.count)
		count = v
		didChangeValue(for: \.count)
	}

	func setName(_ v: String?) {
		willChangeValue(for: \.name)
		name = v
		didChangeValue(for: \.name)
	}
}

func out(_ s: String) { print(s); fflush(stdout) }

let m = Model()
var seen: [String] = []
let o1 = m.observe(\.count, options: [.old, .new]) { _, c in
	seen.append("count \(c.oldValue.map(String.init) ?? "nil") -> \(c.newValue.map(String.init) ?? "nil") prior=\(c.isPrior) kind=\(c.kind.rawValue)")
}
let o2 = m.observe(\.name, options: [.new]) { _, c in
	seen.append("name new=\(String(describing: c.newValue)) old=\(String(describing: c.oldValue))")
}
m.setCount(1)
m.setCount(5)
m.setName(nil)
m.setName("b")
o1.invalidate()
m.setCount(9)
withExtendedLifetime(o2) { seen.forEach(out) }

let s: Set<String> = ["x", "y", "z"]
let ns = s as NSSet
out("nsset \(ns.count) \(ns.contains("y"))")
let back = ns as! Set<String>
out("set \(back.sorted())")
let fromObjC = NSSet(array: [1, 2, 3]) as! Set<Int>
out("ints \(fromObjC.sorted())")
