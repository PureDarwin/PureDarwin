// foundation-basic.swift - Swift command-line smoke test: Date, UUID, Data, URL and JSON from FoundationEssentials
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Darwin
import FoundationEssentials
import Observation
import Synchronization

struct Person: Codable, Equatable {
	var name: String
	var age: Int
	var tags: [String]
	var born: Date
}

@Observable
final class Counter {
	var value = 0
}

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

let epoch = Date(timeIntervalSince1970: 0)
check(epoch.timeIntervalSinceReferenceDate == -978307200, "Date epoch")

let id = UUID(uuidString: "E621E1F8-C36C-495A-93FC-0C247A3E6E5F")!
check(id.uuidString == "E621E1F8-C36C-495A-93FC-0C247A3E6E5F", "UUID round trip")

check(Data([1, 2, 3, 250]).base64EncodedString() == "AQID+g==", "Data base64")

let url = URL(string: "https://example.com:8080/a/b?c=d#e")!
check(url.host == "example.com" && url.port == 8080 && url.path == "/a/b", "URL parts")

let p = Person(name: "Ada", age: 36, tags: ["x", "y"], born: Date(timeIntervalSince1970: 86400))
let enc = JSONEncoder()
enc.outputFormatting = [.sortedKeys]
enc.dateEncodingStrategy = .iso8601
let json = try enc.encode(p)
check(String(decoding: json, as: UTF8.self) == "{\"age\":36,\"born\":\"1970-01-02T00:00:00Z\",\"name\":\"Ada\",\"tags\":[\"x\",\"y\"]}", "JSON encode")
let dec = JSONDecoder()
dec.dateDecodingStrategy = .iso8601
check(try dec.decode(Person.self, from: json) == p, "JSON decode")

let counter = Counter()
var fired = 0
withObservationTracking({ _ = counter.value }, onChange: { fired += 1 })
counter.value = 5
check(fired == 1, "Observation fires on change")

let m = Mutex(0)
m.withLock { $0 += 3 }
check(m.withLock { $0 } == 3, "Mutex")

let re = try Regex("[a-z]+([0-9]+)")
check("abc123".firstMatch(of: re)?.output[1].substring == "123", "Regex")

print("DONE")
