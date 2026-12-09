// foundation-overlay.swift - the Swift Foundation overlay calls apps bind, the same output on macOS and PD
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

func out(_ s: String) { print(s); fflush(stdout) }

// numbers
let n: NSNumber = 3.75
out("truncating \(Int(truncating: n)) \(Int32(truncating: n)) \(UInt32(truncating: n)) \(Float(truncating: n)) \(CGFloat(truncating: n))")
let cg: CGFloat = 2.5
let cgn = cg as NSNumber
out("cgfloat \(cgn.doubleValue) \(cgn as! CGFloat)")

// strings
out(String(format: "%d-%@", arguments: [7, "x"]))
out(String.localizedStringWithFormat("%d items", 3))
out("cmp \("abc".caseInsensitiveCompare("ABD").rawValue) \("file10".localizedStandardCompare("file9").rawValue) \("a".localizedCompare("b").rawValue) \("B".localizedCaseInsensitiveCompare("b").rawValue)")
out("pct \("a b/ü".addingPercentEncoding(withAllowedCharacters: .alphanumerics) ?? "nil") \("a%20b%C3%BC".removingPercentEncoding ?? "nil") \("%zz".removingPercentEncoding ?? "nil")")
out("pad [\("ab".padding(toLength: 5, withPad: "xy", startingAt: 0))] [\("abcdef".padding(toLength: 3, withPad: "-", startingAt: 0))]")
out("upper \("straße".localizedUppercase) conv \("abc".canBeConverted(to: .ascii)) \("é".canBeConverted(to: .ascii))")
var words: [String] = []
let text = "Hello brave, new world"
text.enumerateSubstrings(in: text.startIndex..<text.endIndex, options: .byWords) { w, _, _, _ in words.append(w ?? "-") }
out("words \(words)")
var lines: [String] = []
let ml = "one\ntwo\nthree"
ml.enumerateSubstrings(in: ml.startIndex..<ml.endIndex, options: []) { l, _, _, _ in lines.append(l ?? "-") }
out("lines \(lines)")

// character sets
var cs = CharacterSet(charactersIn: "abc")
out("update \(String(describing: cs.update(with: "d"))) \(String(describing: cs.update(with: "a"))) \(cs.contains("d"))")
let ncs = cs as NSCharacterSet
out("nscs \(ncs.characterIsMember(UInt16(UInt8(ascii: "b")))) \(ncs.characterIsMember(UInt16(UInt8(ascii: "z"))))")
let back = NSCharacterSet(charactersIn: "xyz") as CharacterSet
out("back \(back.contains("y")) \(back.contains("a"))")

// index sets
var iset = IndexSet([1, 2, 3, 7, 9, 10])
iset.insert(4)
out("indexset \(Array(iset)) \(iset.count) \(Array(iset.rangeView)) \(iset.contains(8))")
let nis = iset as NSIndexSet
out("nsindexset \(nis.count) \(nis.firstIndex) \(nis.lastIndex)")
out("index \(iset[iset.index(after: iset.startIndex)]) \(iset.last ?? -1)")

// locale, calendar, time zone
let lang = Locale.Language(identifier: "fr-CA")
out("language \(lang.languageCode?.identifier ?? "nil") \(lang.characterDirection.rawValue) \(Locale.Language(identifier: "ar").characterDirection.rawValue)")
out("maximal \(Locale.Language(identifier: "en").maximalIdentifier) \(Locale.Language(identifier: "ja").maximalIdentifier)")
out("lcid \(Locale.windowsLocaleCode(fromIdentifier: "en_US") ?? -1) \(Locale.windowsLocaleCode(fromIdentifier: "de") ?? -1)")
let loc = Locale(identifier: "en_US")
out("locale \((loc as NSLocale).localeIdentifier) \(((NSLocale(localeIdentifier: "fr_FR")) as Locale).identifier)")
var cal = Calendar(identifier: .gregorian)
cal.locale = loc
out("weekdays \(cal.shortWeekdaySymbols) \(cal.standaloneWeekdaySymbols.first ?? "")")
out("ncal \((cal as NSCalendar).firstWeekday)")
out("tz \(TimeZone(identifier: "GMT")!.localizedName(for: NSTimeZone.NameStyle.standard, locale: loc) ?? "nil")")

// dates and decimals
let d1 = Date(timeIntervalSince1970: 0), d2 = Date(timeIntervalSince1970: 10)
let c1: ComparisonResult = d1.compare(d2), c2: ComparisonResult = d2.compare(d1), c3: ComparisonResult = d1.compare(d1)
out("date \(c1.rawValue) \(c2.rawValue) \(c3.rawValue)")
out("decimal \(Decimal(string: "12.5").map { NSDecimalNumber(decimal: $0).stringValue } ?? "nil") \(Decimal(string: "abc") == nil)")

// urls
let dir = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("pd-overlay-test-\(getpid())")
try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
let file = dir.appendingPathComponent("f.txt")
try! Data("hello".utf8).write(to: file)
let rv = try! file.resourceValues(forKeys: [.isDirectoryKey, .isRegularFileKey, .fileSizeKey, .isReadableKey])
out("resource \(rv.isDirectory ?? false) \(rv.isRegularFile ?? false) \(rv.fileSize ?? -1) \(rv.isReadable ?? false)")
let drv = try! dir.resourceValues(forKeys: [.isDirectoryKey])
out("dir \(drv.isDirectory ?? false) reachable \((try? file.checkResourceIsReachable()) ?? false) scoped \(file.startAccessingSecurityScopedResource())")
file.stopAccessingSecurityScopedResource()
var empty = URLResourceValues()
empty.contentModificationDate = Date(timeIntervalSince1970: 1000)
out("values \(empty.allValues.count)")
out("docs \(URL.documentsDirectory.lastPathComponent) support \(URL.applicationSupportDirectory.lastPathComponent)")
let fh = try! FileHandle(forReadingFrom: file)
out("read \(String(decoding: try! fh.read(upToCount: 3) ?? Data(), as: UTF8.self)) end \(try! fh.seekToEnd())")
var en: [String] = []
let enumerator = NSArray(array: ["p", "q"]).perform(NSSelectorFromString("objectEnumerator"))!.takeUnretainedValue() as! NSEnumerator
for x in enumerator { en.append(x as! String) }
out("enumerator \(en)")
try? FileManager.default.removeItem(at: dir)

// objects
final class Item: NSObject { @objc var name: String; init(_ n: String) { name = n } }
let sd = NSSortDescriptor(keyPath: \Item.name, ascending: true)
out("sort \(sd.key ?? "nil") \(sd.ascending)")
final class Box: NSObject, NSSecureCoding {
	static var supportsSecureCoding: Bool { true }
	let v: Int
	init(_ v: Int) { self.v = v }
	func encode(with c: NSCoder) { c.encode(v, forKey: "v") }
	init?(coder c: NSCoder) { v = c.decodeInteger(forKey: "v") }
}
let arc = try! NSKeyedArchiver.archivedData(withRootObject: Box(42), requiringSecureCoding: true)
out("unarchive \((try! NSKeyedUnarchiver.unarchivedObject(ofClass: Box.self, from: arc))?.v ?? -1)")


// errors
let ce = CocoaError(.coderInvalidValue)
out("cocoa \(ce.code.rawValue) \(ce == CocoaError(.coderInvalidValue)) \(ce.errorCode)")
let thrown: Error = ce
switch thrown {
case CocoaError.Code.coderInvalidValue: out("matched")
default: out("unmatched")
}
let nse = NSError(domain: NSCocoaErrorDomain, code: 4866, userInfo: [:])
out("bridged \(CocoaError(_nsError: nse).code == .coderInvalidValue)")
let anyErr: Error = URLError(.badURL)
out("cast \((anyErr as? URLError)?.code.rawValue ?? 0) \(anyErr._domain) \((thrown as NSError).code)")

// attributed string ranges
let astr = AttributedString("héllo wörld")
let lo = astr.characters.firstIndex(of: "w")!
let ar = lo..<astr.endIndex
let nsr = NSRange(ar, in: astr)
out("nsrange \(nsr.location) \(nsr.length)")
let back2 = Range(NSRange(location: 0, length: 5), in: astr)!
out("range \(String(astr[back2].characters))")

// notifications as an async sequence
let name = Notification.Name("PDOverlayTest")
let seq = NotificationCenter.default.notifications(named: name)
let sem = DispatchSemaphore(value: 0)
Task {
	var it = seq.makeAsyncIterator()
	let first = await it.next()
	out("note \(first?.name.rawValue ?? "nil")")
	sem.signal()
}
DispatchQueue.global().asyncAfter(deadline: .now() + 0.2) { NotificationCenter.default.post(name: name, object: nil) }
while sem.wait(timeout: .now() + 0.01) == .timedOut { RunLoop.current.run(until: Date().addingTimeInterval(0.01)) }
out("done")
