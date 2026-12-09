// foundation-objc.swift - Swift command-line smoke test: the Foundation module's bridging to the Objective-C classes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Darwin
import Foundation

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

setbuf(stdout, nil)

let nd = NSDate(timeIntervalSinceReferenceDate: 100)
check((nd as Date).timeIntervalSinceReferenceDate == 100, "NSDate as Date")

let nsd = Data([1, 2, 3]) as NSData
check(nsd.length == 3 && (nsd as Data) == Data([1, 2, 3]), "Data and NSData")

let url = NSURL(string: "https://x.org/p")!
check((url as URL).host == "x.org", "NSURL as URL")
let sub: Data = nsd.subdata(with: NSRange(location: 1, length: 2))
check(sub == Data([2, 3]), "imported NSData result is Data")
let base: URL? = url.base
check(base == nil, "imported NSURL result is URL")

let id = NSUUID()
check((id as UUID).uuidString == id.uuidString, "NSUUID as UUID")

let n = 42 as NSNumber
check((n as? Int) == 42 && (3.5 as NSNumber) as? Double == 3.5, "numbers and NSNumber")

let dict: NSDictionary = ["a": 1, "b": "two"]
check(dict.count == 2 && dict["a"] as? Int == 1, "NSDictionary literal and subscript")

let arr = ["x", "y"] as NSArray
check(arr.count == 2 && (arr as? [String]) == ["x", "y"], "NSArray and [String]")

let ns = "Hello World" as NSString
check(ns.length == 11 && ns.substring(to: 5) == "Hello", "NSString")
check(String(format: "%d-%d", 5, 6) == "5-6", "String(format:)")

check(Bundle.main.bundlePath.isEmpty == false, "Bundle.main")

var ran = false
DispatchQueue(label: "t").sync { ran = true }
check(ran, "Dispatch")

// the encoding type imports differently from the SDKs, so it is built from its raw value
func enc(_ v: UInt) -> NSStringEncoding { unsafeBitCast(v, to: NSStringEncoding.self) }
let wide = "h\u{e9}llo" as NSString
check(wide.maximumLengthOfBytes(using: enc(4)) == 15 && wide.maximumLengthOfBytes(using: enc(10)) == 10 && wide.maximumLengthOfBytes(using: enc(1)) == 5, "maximumLengthOfBytes as on macOS")
print("DONE")

check(FileManager.default.fileExists(atPath: "/") && ProcessInfo.processInfo.processName.count > 0, "FileManager and ProcessInfo are the Swift types")
