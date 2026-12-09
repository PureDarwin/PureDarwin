// combine-behaviour.swift - Combine operators, subjects, Published, demand and layouts give the results macOS 15 gives
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import Combine

func check(_ ok: Bool, _ what: String) {
	print(ok ? "PASS \(what)" : "FAIL \(what)")
	if !ok { exit(1) }
}

setbuf(stdout, nil)
var bag = Set<AnyCancellable>()

var log: [String] = []
[1, 2, 2, 4, 4, 5, 6].publisher.removeDuplicates().filter { $0 % 2 == 0 }.map { $0 * 10 }
	.sink(receiveCompletion: { log.append("done \($0)") }, receiveValue: { log.append("v\($0)") }).store(in: &bag)
check(log == ["v20", "v40", "v60", "done finished"], "removeDuplicates, filter, map: \(log)")

log = []
let cv = CurrentValueSubject<Int, Never>(1)
cv.combineLatest(Just("a")).sink { log.append("\($0.0)\($0.1)") }.store(in: &bag)
cv.value = 2
check(log == ["1a", "2a"] && cv.value == 2, "combineLatest with CurrentValueSubject: \(log)")

log = []
[1, 2, 3].publisher.scan(0, +).dropFirst().prepend(9).sink { log.append("\($0)") }.store(in: &bag)
check(log == ["9", "3", "6"], "scan, dropFirst, prepend: \(log)")

log = []
Just(1).merge(with: Just(2)).first(where: { $0 > 1 }).sink { log.append("\($0)") }.store(in: &bag)
check(log == ["2"], "merge then first(where:): \(log)")

log = []
let outer = PassthroughSubject<PassthroughSubject<Int, Never>, Never>()
let s1 = PassthroughSubject<Int, Never>(), s2 = PassthroughSubject<Int, Never>()
outer.switchToLatest().sink { log.append("\($0)") }.store(in: &bag)
outer.send(s1)
s1.send(1)
outer.send(s2)
s1.send(2)
s2.send(3)
check(log == ["1", "3"], "switchToLatest: \(log)")

final class Model: ObservableObject {
	@Published var x = 1
}
log = []
let m = Model()
m.$x.sink { log.append("x \($0)") }.store(in: &bag)
m.objectWillChange.sink { [unowned m] in log.append("will \(m.x)") }.store(in: &bag)
m.x = 5
check(log == ["x 1", "will 1", "x 5"] && m.x == 5, "Published and objectWillChange order: \(log)")

typealias D = Subscribers.Demand
check(D.max(2) - 2 == .max(0) && D.unlimited + 1 == .unlimited && D.max(2) * 3 == .max(6) && D.unlimited - 1 == .unlimited,
      "demand arithmetic")
check("\(D.max(3)) \(D.unlimited)" == "max(3) unlimited", "demand description: \(D.max(3)) \(D.unlimited)")

log = []
[1, 2, 3, 4, 5].publisher.collect(2).sink { log.append("\($0)") }.store(in: &bag)
check(log == ["[1, 2]", "[3, 4]", "[5]"], "collect(2): \(log)")

log = []
[1, 2, 3].publisher.zip(["a", "b"].publisher).sink(receiveCompletion: { log.append("\($0)") }, receiveValue: { log.append("\($0.0)\($0.1)") })
	.store(in: &bag)
check(log == ["1a", "2b", "finished"], "zip: \(log)")

log = []
let pt = PassthroughSubject<Int, Never>()
pt.reduce(0, +).sink { log.append("\($0)") }.store(in: &bag)
pt.send(4)
pt.send(5)
pt.send(completion: .finished)
pt.send(6)
check(log == ["9"], "reduce over a subject: \(log)")

log = []
Future<Int, Never> { $0(.success(7)) }.map { $0 + 1 }.sink { log.append("\($0)") }.store(in: &bag)
check(log == ["8"], "Future: \(log)")

// a subscriber with demand one gets one value
final class One: Subscriber {
	typealias Input = Int
	typealias Failure = Never
	var got: [Int] = []
	func receive(subscription: Subscription) { subscription.request(.max(1)) }
	func receive(_ input: Int) -> Subscribers.Demand { got.append(input); return .none }
	func receive(completion: Subscribers.Completion<Never>) { got.append(-1) }
}
let one = One()
[1, 2, 3].publisher.map { $0 * 2 }.subscribe(one)
check(one.got == [2], "demand max(1) through map: \(one.got)")
let one2 = One()
let cvs = CurrentValueSubject<Int, Never>(5)
cvs.subscribe(one2)
cvs.send(6)
check(one2.got == [5], "CurrentValueSubject respects demand: \(one2.got)")

log = []
let q = DispatchQueue(label: "combine-behaviour")
let deb = PassthroughSubject<Int, Never>()
let sem = DispatchSemaphore(value: 0)
deb.debounce(for: .milliseconds(100), scheduler: q).sink { log.append("\($0)"); sem.signal() }.store(in: &bag)
deb.send(1)
deb.send(2)
deb.send(3)
_ = sem.wait(timeout: .now() + 2)
check(log == ["3"], "debounce on a DispatchQueue: \(log)")

log = []
Just(4).receive(on: q).sink { log.append("\($0)"); sem.signal() }.store(in: &bag)
_ = sem.wait(timeout: .now() + 2)
check(log == ["4"], "receive(on:) a DispatchQueue: \(log)")

log = []
let done = DispatchSemaphore(value: 0)
Task {
	for await v in [1, 2, 3].publisher.values { log.append("\(v)") }
	done.signal()
}
_ = done.wait(timeout: .now() + 2)
check(log == ["1", "2", "3"], "values as an async sequence: \(log)")

check(MemoryLayout<Subscribers.Demand>.size == 8, "Demand is 8 bytes")
check(MemoryLayout<Subscribers.Completion<Never>>.size == 1, "Completion<Never> is 1 byte")
check(MemoryLayout<Subscribers.Completion<Error>>.size == 8, "Completion<Error> is 8 bytes")
check(MemoryLayout<CombineIdentifier>.size == 8, "CombineIdentifier is 8 bytes")
check(MemoryLayout<AnyPublisher<Int, Never>>.size == 8, "AnyPublisher is 8 bytes")
check(MemoryLayout<AnySubscriber<Int, Never>>.size == 64, "AnySubscriber is 64 bytes")
check(MemoryLayout<DispatchQueue.SchedulerTimeType>.size == 8, "DispatchQueue.SchedulerTimeType is 8 bytes")
check(MemoryLayout<DispatchQueue.SchedulerOptions>.size == 32, "DispatchQueue.SchedulerOptions is 32 bytes")
check(MemoryLayout<RunLoop.SchedulerTimeType>.size == 8, "RunLoop.SchedulerTimeType is 8 bytes")
check(MemoryLayout<ImmediateScheduler.SchedulerTimeType.Stride>.size == 8, "ImmediateScheduler stride is 8 bytes")
check(MemoryLayout<Publishers.Map<Just<Int>, Int>>.size == 24, "Map<Just<Int>, Int> is 24 bytes")
check(MemoryLayout<Publishers.ReceiveOn<Just<Int>, DispatchQueue>>.size == 48, "ReceiveOn on a DispatchQueue is 48 bytes")
check(MemoryLayout<Publishers.Debounce<Just<Int>, DispatchQueue>>.size == 56, "Debounce on a DispatchQueue is 56 bytes")
check(MemoryLayout<Publishers.Buffer<Just<Int>>>.size == 40, "Buffer is 40 bytes")
check(MemoryLayout<NotificationCenter.Publisher>.size == 24, "NotificationCenter.Publisher is 24 bytes")
print("DONE")
