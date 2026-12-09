// string-bridge.swift - Swift Strings bridged to NSString and read back through it, ASCII and not, small and large
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

var failures = 0

func check(_ ok: Bool, _ name: String) {
	print(ok ? "PASS" : "FAIL", name)
	if !ok { failures += 1 }
}

let long = String(repeating: "The quick brown fox jumps over the lazy dog. ", count: 12)
let mixed = String(repeating: "naive caf\u{e9} \u{65e5}\u{672c}\u{8a9e} \u{1f600} ", count: 20)
let samples: [(String, String)] = [
	("empty", ""), ("one", "a"), ("small", "hello"), ("15 bytes", "abcdefghijklmno"), ("16 bytes", "abcdefghijklmnop"),
	("ascii large", long), ("latin1", "h\u{e9}llo w\u{f6}rld"), ("cjk", "\u{65e5}\u{672c}\u{8a9e}\u{306e}\u{30c6}\u{30ad}\u{30b9}\u{30c8}"),
	("emoji", "emoji \u{1f600} mix"), ("mixed large", mixed),
]

for (name, s) in samples {
	let ns = s as NSString
	let units = Array(s.utf16)
	var buffer = [unichar](repeating: 0, count: units.count)

	if !units.isEmpty { ns.getCharacters(&buffer, range: NSRange(location: 0, length: units.count)) }
	check(ns.length == units.count, "\(name): length")
	check(buffer == units, "\(name): getCharacters")
	check((0..<units.count).allSatisfy { ns.character(at: $0) == units[$0] }, "\(name): characterAtIndex")
	check((ns as String) == s, "\(name): back to String")
	check(String(describing: ns) == s, "\(name): description")
	check(NSString(string: s).isEqual(to: s), "\(name): isEqual")
	check(String(cString: ns.utf8String!) == s, "\(name): UTF8String")
	let m = NSMutableString()
	m.setString(s)
	check((m as String) == s, "\(name): setString")
	m.insert(s, at: 0)
	check((m as String) == s + s, "\(name): insert")
	m.append(s)
	check((m as String) == s + s + s, "\(name): append")
	if !units.isEmpty {
		check(ns.substring(from: 0) == s, "\(name): substring")
		check(ns.substring(with: NSRange(location: 0, length: min(3, units.count))) == String(decoding: units.prefix(3), as: UTF16.self), "\(name): leading characters")
	}
}

// a bridged string of 16 bytes or more has no CFString layout: every CF function that takes one must read it through its methods
let base = String(repeating: "alpha beta gamma ", count: 4)
let nsBase = base as NSString
let needle = "beta gamma alpha "
let other = "alpha beta gamma delta epsilon"

check(nsBase.range(of: needle).location == 6, "foreign: range(of:) with a large target")
check(nsBase.range(of: needle, options: .caseInsensitiveSearch, range: NSRange(location: 0, length: nsBase.length)).location == 6, "foreign: range(of:options:range:)")
check(nsBase.compare(other) == .orderedAscending, "foreign: compare:")
check(nsBase.caseInsensitiveCompare(other.uppercased()) == .orderedAscending, "foreign: caseInsensitiveCompare:")
check(nsBase.hasPrefix("alpha beta gamma alpha") && nsBase.hasSuffix("beta gamma alpha beta gamma "), "foreign: hasPrefix and hasSuffix with large arguments")
check(nsBase.components(separatedBy: "gamma alpha beta ").count == 4, "foreign: components(separatedBy:) with a large separator")
check(NSString(format: "%@ and %d, padded out past sixteen bytes", base, 3) as String == base + " and 3, padded out past sixteen bytes", "foreign: format string and %@ argument")
let appended = NSMutableString(string: "head ")
appended.append(NSString(format: "[%@] and a long enough format to be large", nsBase) as String)
check((appended as String) == "head [" + base + "] and a long enough format to be large", "foreign: appendFormat")
let replaced = NSMutableString(string: base)
let count = replaced.replaceOccurrences(of: "beta gamma alpha ", with: "REPLACEMENT-STRING-", options: [], range: NSRange(location: 0, length: replaced.length))
check(count == 3 && (replaced as String) == "alpha " + String(repeating: "REPLACEMENT-STRING-", count: 3) + "beta gamma ", "foreign: replaceOccurrences with large target and replacement")
check(nsBase.replacingOccurrences(of: needle, with: "<<<<<<<<<<<<<<<<<<<<") == "alpha " + String(repeating: "<", count: 60) + "beta gamma ", "foreign: replacingOccurrences")
check(nsBase.padding(toLength: 80, with: "0123456789abcdefghij", startingAt: 0) == base + "0123456789ab", "foreign: padding with a large pad")
check((nsBase.copy() as! NSString) as String == base && (nsBase.mutableCopy() as! NSMutableString) as String == base, "foreign: copy and mutableCopy")
check(String(cString: nsBase.utf8String!) == base, "foreign: UTF8String of a large string")
check(nsBase.paragraphRange(for: NSRange(location: 10, length: 0)).length == nsBase.length, "foreign: paragraphRange")
check(nsBase.rangeOfCharacter(from: NSCharacterSet(charactersIn: "g")).location == 11, "foreign: rangeOfCharacter(from:)")
let inserted = NSMutableString(string: "start")
inserted.insert(base, at: 2)
check((inserted as String) == "st" + base + "art", "foreign: insert at an index")
let deleted = NSMutableString(string: base + base)
deleted.replaceCharacters(in: NSRange(location: 0, length: base.utf16.count), with: base)
check((deleted as String) == base + base, "foreign: replaceCharacters(in:with:)")

print(failures == 0 ? "DONE" : "FAILED \(failures)")
