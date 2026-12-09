// foundation-combine.swift - a file that imports only Foundation reaches Combine, the notification publisher and RunLoop as a scheduler
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

setbuf(stdout, nil)
let name = Notification.Name("PDCombineTest")
let sender = NSObject()
var seen = 0
let token = NotificationCenter.default.publisher(for: name, object: sender).sink { _ in seen += 1 }
NotificationCenter.default.post(name: name, object: sender)
NotificationCenter.default.post(name: name, object: sender)
check(seen == 2, "NotificationCenter.publisher delivers (\(seen))")
token.cancel()
NotificationCenter.default.post(name: name, object: sender)
check(seen == 2, "cancel stops delivery")

var nilSeen = 0
let nilToken = NotificationCenter.default.addObserver(forName: name, object: nil, queue: nil) { _ in nilSeen += 1 }
NotificationCenter.default.post(name: name, object: nil)
NotificationCenter.default.post(name: name, object: sender)
withExtendedLifetime(nilToken) {}
check(nilSeen == 2, "nil-object observer gets posts (\(nilSeen))")
var nilPub = 0
let nilPubToken = NotificationCenter.default.publisher(for: name).sink { _ in nilPub += 1 }
NotificationCenter.default.post(name: name, object: nil)
check(nilPub == 1, "nil-object publisher gets a post (\(nilPub))")
nilPubToken.cancel()

let subject = PassthroughSubject<Int, Never>()
var got: [Int] = []
let c = subject.map { $0 * 2 }.sink { got.append($0) }
subject.send(1)
subject.send(2)
check(got == [2, 4], "PassthroughSubject through Foundation")
c.cancel()

var ran = false
RunLoop.main.schedule { ran = true }
let end = Date(timeIntervalSinceNow: 5)
while !ran && Date() < end { RunLoop.main.run(until: Date(timeIntervalSinceNow: 0.1)) }
check(ran, "RunLoop schedules")
print("DONE")
