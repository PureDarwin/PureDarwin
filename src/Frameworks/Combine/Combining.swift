// Combining.swift - the operators over several publishers: combineLatest, merge, zip, concatenate, flatMap, switchToLatest, catch and retry
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// the upstream taps of an operator, cancelled together with the outlet
final class _Taps {
	private let lock = _Lock()
	private var taps: [ObjectIdentifier: Cancellable] = [:]
	private var closed = false

	func add<T: Cancellable & AnyObject>(_ t: T) {
		lock.lock()
		if closed {
			lock.unlock()
			t.cancel()
			return
		}
		taps[ObjectIdentifier(t)] = t
		lock.unlock()
	}
	func remove<T: AnyObject>(_ t: T) {
		lock.lock()
		taps[ObjectIdentifier(t)] = nil
		lock.unlock()
	}
	func cancelAll() {
		lock.lock()
		closed = true
		let all = taps.values
		taps.removeAll()
		lock.unlock()
		for t in all { t.cancel() }
	}
}

// the latest value of each upstream, sent as one once every upstream has one
final class _Latest<Downstream: Subscriber> {
	let out: _Outlet<Downstream>
	let taps = _Taps()
	private let lock = _Lock()
	private var values: [Any?]
	private var finished = 0
	private let make: ([Any]) -> Downstream.Input

	init(_ name: String, _ d: Downstream, count: Int, make: @escaping ([Any]) -> Downstream.Input) {
		out = _Outlet(name, d)
		values = Array(repeating: nil, count: count)
		self.make = make
		out.onCancel { [taps] in taps.cancelAll() }
	}

	func attach<P: Publisher>(_ p: P, _ i: Int) where P.Failure == Downstream.Failure {
		let tap = _Tap<P.Output, P.Failure>(value: { [self] v in
			lock.lock()
			values[i] = v
			let all = values.contains { $0 == nil } ? nil : values.map { $0! }
			lock.unlock()
			if let all { out.push(make(all)) }
			return .none
		}, completion: { [self] c in
			if case .failure = c {
				out.finish(c)
				return
			}
			lock.lock()
			finished += 1
			let done = finished == values.count
			lock.unlock()
			if done { out.finish(.finished) }
		})
		taps.add(tap)
		p.subscribe(tap)
	}
}

// every upstream's values as they come
final class _Merger<Downstream: Subscriber> {
	let out: _Outlet<Downstream>
	let taps = _Taps()
	private let lock = _Lock()
	private var remaining: Int

	init(_ name: String, _ d: Downstream, count: Int) {
		out = _Outlet(name, d)
		remaining = count
		out.onCancel { [taps] in taps.cancelAll() }
	}

	func attach<P: Publisher>(_ p: P) where P.Failure == Downstream.Failure, P.Output == Downstream.Input {
		let tap = _Tap<P.Output, P.Failure>(value: { [out] v in out.push(v); return .none }, completion: { [self] c in
			if case .failure = c {
				out.finish(c)
				return
			}
			lock.lock()
			remaining -= 1
			let done = remaining == 0
			lock.unlock()
			if done { out.finish(.finished) }
		})
		taps.add(tap)
		p.subscribe(tap)
	}
	func finishIfEmpty() {
		lock.lock()
		let done = remaining == 0
		lock.unlock()
		if done { out.finish(.finished) }
	}
}

// one value from each upstream, paired in order
final class _Zipper<Downstream: Subscriber> {
	let out: _Outlet<Downstream>
	let taps = _Taps()
	private let lock = _Lock()
	private var queues: [[Any]]
	private var finished: [Bool]
	private let make: ([Any]) -> Downstream.Input

	init(_ name: String, _ d: Downstream, count: Int, make: @escaping ([Any]) -> Downstream.Input) {
		out = _Outlet(name, d)
		queues = Array(repeating: [], count: count)
		finished = Array(repeating: false, count: count)
		self.make = make
		out.onCancel { [taps] in taps.cancelAll() }
	}

	func attach<P: Publisher>(_ p: P, _ i: Int) where P.Failure == Downstream.Failure {
		let tap = _Tap<P.Output, P.Failure>(value: { [self] v in
			lock.lock()
			queues[i].append(v)
			var ready: [Any]?
			if !queues.contains(where: { $0.isEmpty }) {
				ready = queues.indices.map { queues[$0].removeFirst() }
			}
			let done = ready != nil && queues.indices.contains { finished[$0] && queues[$0].isEmpty }
			lock.unlock()
			if let ready { out.push(make(ready)) }
			if done { out.finish(.finished) }
			return .none
		}, completion: { [self] c in
			if case .failure = c {
				out.finish(c)
				return
			}
			lock.lock()
			finished[i] = true
			let done = queues[i].isEmpty
			lock.unlock()
			if done { out.finish(.finished) }
		})
		taps.add(tap)
		p.subscribe(tap)
	}
}

extension Publishers {
	public struct CombineLatest<A: Publisher, B: Publisher>: Publisher where A.Failure == B.Failure {
		public typealias Output = (A.Output, B.Output)
		public typealias Failure = A.Failure
		public let a: A
		public let b: B

		public init(_ a: A, _ b: B) {
			self.a = a
			self.b = b
		}

		public func receive<S>(subscriber: S) where S: Subscriber, B.Failure == S.Failure, S.Input == (A.Output, B.Output) {
			let l = _Latest("CombineLatest", subscriber, count: 2) { ($0[0] as! A.Output, $0[1] as! B.Output) }
			l.out.start()
			l.attach(a, 0)
			l.attach(b, 1)
		}
	}

	public struct CombineLatest3<A: Publisher, B: Publisher, C: Publisher>: Publisher where A.Failure == B.Failure, B.Failure == C.Failure {
		public typealias Output = (A.Output, B.Output, C.Output)
		public typealias Failure = A.Failure
		public let a: A
		public let b: B
		public let c: C

		public init(_ a: A, _ b: B, _ c: C) {
			self.a = a
			self.b = b
			self.c = c
		}

		public func receive<S>(subscriber: S) where S: Subscriber, C.Failure == S.Failure, S.Input == (A.Output, B.Output, C.Output) {
			let l = _Latest("CombineLatest", subscriber, count: 3) { ($0[0] as! A.Output, $0[1] as! B.Output, $0[2] as! C.Output) }
			l.out.start()
			l.attach(a, 0)
			l.attach(b, 1)
			l.attach(c, 2)
		}
	}

	public struct CombineLatest4<A: Publisher, B: Publisher, C: Publisher, D: Publisher>: Publisher
		where A.Failure == B.Failure, B.Failure == C.Failure, C.Failure == D.Failure
	{
		public typealias Output = (A.Output, B.Output, C.Output, D.Output)
		public typealias Failure = A.Failure
		public let a: A
		public let b: B
		public let c: C
		public let d: D

		public init(_ a: A, _ b: B, _ c: C, _ d: D) {
			self.a = a
			self.b = b
			self.c = c
			self.d = d
		}

		public func receive<S>(subscriber: S) where S: Subscriber, D.Failure == S.Failure, S.Input == (A.Output, B.Output, C.Output, D.Output) {
			let l = _Latest("CombineLatest", subscriber, count: 4) {
				($0[0] as! A.Output, $0[1] as! B.Output, $0[2] as! C.Output, $0[3] as! D.Output)
			}
			l.out.start()
			l.attach(a, 0)
			l.attach(b, 1)
			l.attach(c, 2)
			l.attach(d, 3)
		}
	}

	public struct Merge<A: Publisher, B: Publisher>: Publisher where A.Failure == B.Failure, A.Output == B.Output {
		public typealias Output = A.Output
		public typealias Failure = A.Failure
		public let a: A
		public let b: B

		public init(_ a: A, _ b: B) {
			self.a = a
			self.b = b
		}

		public func receive<S>(subscriber: S) where S: Subscriber, B.Failure == S.Failure, B.Output == S.Input {
			let m = _Merger("Merge", subscriber, count: 2)
			m.out.start()
			m.attach(a)
			m.attach(b)
		}

		public func merge<P: Publisher>(with other: P) -> Publishers.Merge3<A, B, P> where B.Failure == P.Failure, B.Output == P.Output {
			.init(a, b, other)
		}
	}

	public struct Merge3<A: Publisher, B: Publisher, C: Publisher>: Publisher
		where A.Failure == B.Failure, A.Output == B.Output, B.Failure == C.Failure, B.Output == C.Output
	{
		public typealias Output = A.Output
		public typealias Failure = A.Failure
		public let a: A
		public let b: B
		public let c: C

		public init(_ a: A, _ b: B, _ c: C) {
			self.a = a
			self.b = b
			self.c = c
		}

		public func receive<S>(subscriber: S) where S: Subscriber, C.Failure == S.Failure, C.Output == S.Input {
			let m = _Merger("Merge", subscriber, count: 3)
			m.out.start()
			m.attach(a)
			m.attach(b)
			m.attach(c)
		}
	}

	public struct Merge4<A: Publisher, B: Publisher, C: Publisher, D: Publisher>: Publisher
		where A.Failure == B.Failure, A.Output == B.Output, B.Failure == C.Failure, B.Output == C.Output, C.Failure == D.Failure,
		C.Output == D.Output
	{
		public typealias Output = A.Output
		public typealias Failure = A.Failure
		public let a: A
		public let b: B
		public let c: C
		public let d: D

		public init(_ a: A, _ b: B, _ c: C, _ d: D) {
			self.a = a
			self.b = b
			self.c = c
			self.d = d
		}

		public func receive<S>(subscriber: S) where S: Subscriber, D.Failure == S.Failure, D.Output == S.Input {
			let m = _Merger("Merge", subscriber, count: 4)
			m.out.start()
			m.attach(a)
			m.attach(b)
			m.attach(c)
			m.attach(d)
		}
	}

	public struct MergeMany<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let publishers: [Upstream]

		public init(_ upstream: Upstream...) { publishers = upstream }
		public init<S: Swift.Sequence>(_ upstream: S) where Upstream == S.Element { publishers = Array(upstream) }

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let m = _Merger("Merge", subscriber, count: publishers.count)
			m.out.start()
			for p in publishers { m.attach(p) }
			m.finishIfEmpty()
		}

		public func merge(with other: Upstream) -> Publishers.MergeMany<Upstream> { .init(publishers + [other]) }
	}

	public struct Zip<A: Publisher, B: Publisher>: Publisher where A.Failure == B.Failure {
		public typealias Output = (A.Output, B.Output)
		public typealias Failure = A.Failure
		public let a: A
		public let b: B

		public init(_ a: A, _ b: B) {
			self.a = a
			self.b = b
		}

		public func receive<S>(subscriber: S) where S: Subscriber, B.Failure == S.Failure, S.Input == (A.Output, B.Output) {
			let z = _Zipper("Zip", subscriber, count: 2) { ($0[0] as! A.Output, $0[1] as! B.Output) }
			z.out.start()
			z.attach(a, 0)
			z.attach(b, 1)
		}
	}

	public struct Zip3<A: Publisher, B: Publisher, C: Publisher>: Publisher where A.Failure == B.Failure, B.Failure == C.Failure {
		public typealias Output = (A.Output, B.Output, C.Output)
		public typealias Failure = A.Failure
		public let a: A
		public let b: B
		public let c: C

		public init(_ a: A, _ b: B, _ c: C) {
			self.a = a
			self.b = b
			self.c = c
		}

		public func receive<S>(subscriber: S) where S: Subscriber, C.Failure == S.Failure, S.Input == (A.Output, B.Output, C.Output) {
			let z = _Zipper("Zip", subscriber, count: 3) { ($0[0] as! A.Output, $0[1] as! B.Output, $0[2] as! C.Output) }
			z.out.start()
			z.attach(a, 0)
			z.attach(b, 1)
			z.attach(c, 2)
		}
	}

	public struct Zip4<A: Publisher, B: Publisher, C: Publisher, D: Publisher>: Publisher
		where A.Failure == B.Failure, B.Failure == C.Failure, C.Failure == D.Failure
	{
		public typealias Output = (A.Output, B.Output, C.Output, D.Output)
		public typealias Failure = A.Failure
		public let a: A
		public let b: B
		public let c: C
		public let d: D

		public init(_ a: A, _ b: B, _ c: C, _ d: D) {
			self.a = a
			self.b = b
			self.c = c
			self.d = d
		}

		public func receive<S>(subscriber: S) where S: Subscriber, D.Failure == S.Failure, S.Input == (A.Output, B.Output, C.Output, D.Output) {
			let z = _Zipper("Zip", subscriber, count: 4) { ($0[0] as! A.Output, $0[1] as! B.Output, $0[2] as! C.Output, $0[3] as! D.Output) }
			z.out.start()
			z.attach(a, 0)
			z.attach(b, 1)
			z.attach(c, 2)
			z.attach(d, 3)
		}
	}

	public struct Concatenate<Prefix: Publisher, Suffix: Publisher>: Publisher
		where Prefix.Failure == Suffix.Failure, Prefix.Output == Suffix.Output
	{
		public typealias Output = Suffix.Output
		public typealias Failure = Suffix.Failure
		public let prefix: Prefix
		public let suffix: Suffix

		public init(prefix: Prefix, suffix: Suffix) {
			self.prefix = prefix
			self.suffix = suffix
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Suffix.Failure == S.Failure, Suffix.Output == S.Input {
			let out = _Outlet("Concatenate", subscriber)
			let taps = _Taps()
			out.onCancel { taps.cancelAll() }
			let second = suffix
			let first = _Tap<Prefix.Output, Prefix.Failure>(value: { out.push($0); return .none }, completion: { c in
				if case .failure = c {
					out.finish(c)
					return
				}
				let t = _Tap<Suffix.Output, Suffix.Failure>(value: { out.push($0); return .none }, completion: { out.finish($0) })
				taps.add(t)
				second.subscribe(t)
			})
			taps.add(first)
			out.start()
			prefix.subscribe(first)
		}
	}

	public struct FlatMap<NewPublisher: Publisher, Upstream: Publisher>: Publisher where NewPublisher.Failure == Upstream.Failure {
		public typealias Output = NewPublisher.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let maxPublishers: Subscribers.Demand
		public let transform: (Upstream.Output) -> NewPublisher

		public init(upstream: Upstream, maxPublishers: Subscribers.Demand, transform: @escaping (Upstream.Output) -> NewPublisher) {
			self.upstream = upstream
			self.maxPublishers = maxPublishers
			self.transform = transform
		}

		public func receive<S>(subscriber: S) where S: Subscriber, NewPublisher.Output == S.Input, Upstream.Failure == S.Failure {
			let out = _Outlet("FlatMap", subscriber)
			let taps = _Taps()
			let lock = _Lock()
			var active = 0
			var upstreamDone = false
			let limited = maxPublishers != .unlimited
			let t = transform
			let outer = _Box<_Tap<Upstream.Output, Upstream.Failure>?>(nil)
			out.onCancel { taps.cancelAll() }
			let tap = _Tap<Upstream.Output, Upstream.Failure>(demand: maxPublishers, value: { v in
				lock.lock()
				active += 1
				lock.unlock()
				let inner = _Tap<NewPublisher.Output, NewPublisher.Failure>(value: { out.push($0); return .none }, completion: { c in
					if case .failure = c {
						out.finish(c)
						return
					}
					lock.lock()
					active -= 1
					let done = upstreamDone && active == 0
					lock.unlock()
					if done { out.finish(.finished) } else if limited { outer.value?.request(.max(1)) }
				})
				taps.add(inner)
				t(v).subscribe(inner)
				return .none
			}, completion: { c in
				if case .failure = c {
					out.finish(c)
					return
				}
				lock.lock()
				upstreamDone = true
				let done = active == 0
				lock.unlock()
				if done { out.finish(.finished) }
			})
			outer.value = tap
			taps.add(tap)
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct SwitchToLatest<P: Publisher, Upstream: Publisher>: Publisher where Upstream.Output == P, P.Failure == Upstream.Failure {
		public typealias Output = P.Output
		public typealias Failure = P.Failure
		public let upstream: Upstream

		public init(upstream: Upstream) { self.upstream = upstream }

		public func receive<S>(subscriber: S) where S: Subscriber, P.Output == S.Input, Upstream.Failure == S.Failure {
			let out = _Outlet("SwitchToLatest", subscriber)
			let lock = _Lock()
			var current: _Tap<P.Output, P.Failure>?
			var generation = 0
			var innerDone = true
			var upstreamDone = false
			var outerTap: _Tap<Upstream.Output, Upstream.Failure>?
			out.onCancel {
				lock.lock()
				let c = current, o = outerTap
				current = nil
				outerTap = nil
				lock.unlock()
				c?.cancel()
				o?.cancel()
			}
			let tap = _Tap<Upstream.Output, Upstream.Failure>(value: { p in
				lock.lock()
				generation += 1
				let g = generation
				let old = current
				innerDone = false
				let inner = _Tap<P.Output, P.Failure>(value: { v in
					lock.lock()
					let live = g == generation
					lock.unlock()
					if live { out.push(v) }
					return .none
				}, completion: { c in
					lock.lock()
					let live = g == generation
					if live { innerDone = true }
					let done = live && upstreamDone
					lock.unlock()
					guard live else { return }
					if case .failure = c { out.finish(c) } else if done { out.finish(.finished) }
				})
				current = inner
				lock.unlock()
				old?.cancel()
				p.subscribe(inner)
				return .none
			}, completion: { c in
				if case .failure = c {
					out.finish(c)
					return
				}
				lock.lock()
				upstreamDone = true
				let done = innerDone
				lock.unlock()
				if done { out.finish(.finished) }
			})
			lock.lock()
			outerTap = tap
			lock.unlock()
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct Catch<Upstream: Publisher, NewPublisher: Publisher>: Publisher where Upstream.Output == NewPublisher.Output {
		public typealias Output = Upstream.Output
		public typealias Failure = NewPublisher.Failure
		public let upstream: Upstream
		public let handler: (Upstream.Failure) -> NewPublisher

		public init(upstream: Upstream, handler: @escaping (Upstream.Failure) -> NewPublisher) {
			self.upstream = upstream
			self.handler = handler
		}

		public func receive<S>(subscriber: S) where S: Subscriber, NewPublisher.Failure == S.Failure, NewPublisher.Output == S.Input {
			let h = handler
			_catch("Catch", upstream, subscriber) { .success(h($0)) }
		}
	}

	public struct TryCatch<Upstream: Publisher, NewPublisher: Publisher>: Publisher where Upstream.Output == NewPublisher.Output {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let handler: (Upstream.Failure) throws -> NewPublisher

		public init(upstream: Upstream, handler: @escaping (Upstream.Failure) throws -> NewPublisher) {
			self.upstream = upstream
			self.handler = handler
		}

		public func receive<S>(subscriber: S) where S: Subscriber, NewPublisher.Output == S.Input, S.Failure == Error {
			let h = handler
			_catch("TryCatch", upstream, subscriber) { e in Result { try h(e) } }
		}
	}

	public struct Retry<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let retries: Int?

		public init(upstream: Upstream, retries: Int?) {
			self.upstream = upstream
			self.retries = retries
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let out = _Outlet("Retry", subscriber)
			let taps = _Taps()
			out.onCancel { taps.cancelAll() }
			let up = upstream
			var left = retries
			func attempt() {
				let t = _Tap<Output, Failure>(value: { out.push($0); return .none }, completion: { c in
					if case .failure = c {
						if let n = left {
							if n <= 0 {
								out.finish(c)
								return
							}
							left = n - 1
						}
						if !out.isClosed { attempt() }
						return
					}
					out.finish(c)
				})
				taps.add(t)
				up.subscribe(t)
			}
			out.start()
			attempt()
		}
	}
}

func _catch<Upstream: Publisher, NewPublisher: Publisher, Downstream: Subscriber>(
	_ name: String, _ upstream: Upstream, _ subscriber: Downstream,
	_ handler: @escaping (Upstream.Failure) -> Result<NewPublisher, Error>
) where Upstream.Output == NewPublisher.Output, Downstream.Input == Upstream.Output {
	let out = _Outlet(name, subscriber)
	let taps = _Taps()
	out.onCancel { taps.cancelAll() }
	let first = _Tap<Upstream.Output, Upstream.Failure>(value: { out.push($0); return .none }, completion: { c in
		switch c {
		case .finished:
			out.finish(.finished)
		case .failure(let e):
			switch handler(e) {
			case .success(let p):
				let t = _Tap<NewPublisher.Output, NewPublisher.Failure>(value: { out.push($0); return .none }, completion: { c2 in
					switch c2 {
					case .finished: out.finish(.finished)
					case .failure(let e2): out.finish(.failure(e2 as! Downstream.Failure))
					}
				})
				taps.add(t)
				p.subscribe(t)
			case .failure(let thrown):
				out.finish(.failure(thrown as! Downstream.Failure))
			}
		}
	})
	taps.add(first)
	out.start()
	upstream.subscribe(first)
}

extension Publisher {
	public func combineLatest<P: Publisher>(_ other: P) -> Publishers.CombineLatest<Self, P> where Failure == P.Failure { .init(self, other) }
	public func combineLatest<P: Publisher, T>(_ other: P, _ transform: @escaping (Output, P.Output) -> T)
		-> Publishers.Map<Publishers.CombineLatest<Self, P>, T> where Failure == P.Failure
	{
		Publishers.CombineLatest(self, other).map(transform)
	}
	public func combineLatest<P: Publisher, Q: Publisher>(_ publisher1: P, _ publisher2: Q) -> Publishers.CombineLatest3<Self, P, Q>
		where Failure == P.Failure, P.Failure == Q.Failure
	{
		.init(self, publisher1, publisher2)
	}
	public func combineLatest<P: Publisher, Q: Publisher, T>(_ publisher1: P, _ publisher2: Q,
	                                                         _ transform: @escaping (Output, P.Output, Q.Output) -> T)
		-> Publishers.Map<Publishers.CombineLatest3<Self, P, Q>, T> where Failure == P.Failure, P.Failure == Q.Failure
	{
		Publishers.CombineLatest3(self, publisher1, publisher2).map(transform)
	}
	public func combineLatest<P: Publisher, Q: Publisher, R: Publisher>(_ publisher1: P, _ publisher2: Q, _ publisher3: R)
		-> Publishers.CombineLatest4<Self, P, Q, R> where Failure == P.Failure, P.Failure == Q.Failure, Q.Failure == R.Failure
	{
		.init(self, publisher1, publisher2, publisher3)
	}
	public func combineLatest<P: Publisher, Q: Publisher, R: Publisher, T>(_ publisher1: P, _ publisher2: Q, _ publisher3: R,
	                                                                       _ transform: @escaping (Output, P.Output, Q.Output, R.Output) -> T)
		-> Publishers.Map<Publishers.CombineLatest4<Self, P, Q, R>, T> where Failure == P.Failure, P.Failure == Q.Failure, Q.Failure == R.Failure
	{
		Publishers.CombineLatest4(self, publisher1, publisher2, publisher3).map(transform)
	}

	public func merge<P: Publisher>(with other: P) -> Publishers.Merge<Self, P> where Failure == P.Failure, Output == P.Output { .init(self, other) }
	public func merge<B: Publisher, C: Publisher>(with b: B, _ c: C) -> Publishers.Merge3<Self, B, C>
		where Failure == B.Failure, Output == B.Output, B.Failure == C.Failure, B.Output == C.Output
	{
		.init(self, b, c)
	}
	public func merge<B: Publisher, C: Publisher, D: Publisher>(with b: B, _ c: C, _ d: D) -> Publishers.Merge4<Self, B, C, D>
		where Failure == B.Failure, Output == B.Output, B.Failure == C.Failure, B.Output == C.Output, C.Failure == D.Failure, C.Output == D.Output
	{
		.init(self, b, c, d)
	}

	public func zip<P: Publisher>(_ other: P) -> Publishers.Zip<Self, P> where Failure == P.Failure { .init(self, other) }
	public func zip<P: Publisher, T>(_ other: P, _ transform: @escaping (Output, P.Output) -> T) -> Publishers.Map<Publishers.Zip<Self, P>, T>
		where Failure == P.Failure
	{
		Publishers.Zip(self, other).map(transform)
	}
	public func zip<P: Publisher, Q: Publisher>(_ publisher1: P, _ publisher2: Q) -> Publishers.Zip3<Self, P, Q>
		where Failure == P.Failure, P.Failure == Q.Failure
	{
		.init(self, publisher1, publisher2)
	}
	public func zip<P: Publisher, Q: Publisher, R: Publisher>(_ publisher1: P, _ publisher2: Q, _ publisher3: R) -> Publishers.Zip4<Self, P, Q, R>
		where Failure == P.Failure, P.Failure == Q.Failure, Q.Failure == R.Failure
	{
		.init(self, publisher1, publisher2, publisher3)
	}

	public func prepend(_ elements: Output...) -> Publishers.Concatenate<Publishers.Sequence<[Output], Failure>, Self> { prepend(elements) }
	public func prepend<S: Sequence>(_ elements: S) -> Publishers.Concatenate<Publishers.Sequence<S, Failure>, Self> where Output == S.Element {
		.init(prefix: .init(sequence: elements), suffix: self)
	}
	public func prepend<P: Publisher>(_ publisher: P) -> Publishers.Concatenate<P, Self> where Failure == P.Failure, Output == P.Output {
		.init(prefix: publisher, suffix: self)
	}
	public func append(_ elements: Output...) -> Publishers.Concatenate<Self, Publishers.Sequence<[Output], Failure>> { append(elements) }
	public func append<S: Sequence>(_ elements: S) -> Publishers.Concatenate<Self, Publishers.Sequence<S, Failure>> where Output == S.Element {
		.init(prefix: self, suffix: .init(sequence: elements))
	}
	public func append<P: Publisher>(_ publisher: P) -> Publishers.Concatenate<Self, P> where Failure == P.Failure, Output == P.Output {
		.init(prefix: self, suffix: publisher)
	}

	public func flatMap<T, P: Publisher>(maxPublishers: Subscribers.Demand = .unlimited, _ transform: @escaping (Output) -> P)
		-> Publishers.FlatMap<P, Self> where T == P.Output, Failure == P.Failure
	{
		.init(upstream: self, maxPublishers: maxPublishers, transform: transform)
	}

	public func `catch`<P: Publisher>(_ handler: @escaping (Failure) -> P) -> Publishers.Catch<Self, P> where Output == P.Output {
		.init(upstream: self, handler: handler)
	}
	public func tryCatch<P: Publisher>(_ handler: @escaping (Failure) throws -> P) -> Publishers.TryCatch<Self, P> where Output == P.Output {
		.init(upstream: self, handler: handler)
	}
	public func retry(_ retries: Int) -> Publishers.Retry<Self> { .init(upstream: self, retries: retries) }
}

extension Publisher where Failure == Never {
	public func flatMap<P: Publisher>(maxPublishers: Subscribers.Demand = .unlimited, _ transform: @escaping (Output) -> P)
		-> Publishers.FlatMap<Publishers.SetFailureType<P, Never>, Self> where P.Failure == Never
	{
		.init(upstream: self, maxPublishers: maxPublishers) { transform($0).setFailureType(to: Never.self) }
	}
	public func flatMap<P: Publisher>(maxPublishers: Subscribers.Demand = .unlimited, _ transform: @escaping (Output) -> P)
		-> Publishers.FlatMap<P, Publishers.SetFailureType<Self, P.Failure>>
	{
		.init(upstream: setFailureType(to: P.Failure.self), maxPublishers: maxPublishers, transform: transform)
	}
}

extension Publisher where Output: Publisher, Output.Failure == Failure {
	public func switchToLatest() -> Publishers.SwitchToLatest<Output, Self> { .init(upstream: self) }
}

extension Publisher where Failure == Never, Output: Publisher, Output.Failure == Never {
	public func switchToLatest() -> Publishers.SwitchToLatest<Output, Self> { .init(upstream: self) }
}

extension Publisher where Failure == Never, Output: Publisher {
	public func switchToLatest() -> Publishers.SwitchToLatest<Output, Publishers.SetFailureType<Self, Output.Failure>> {
		.init(upstream: setFailureType(to: Output.Failure.self))
	}
}

extension Publisher where Output: Publisher, Output.Failure == Never {
	public func switchToLatest() -> Publishers.SwitchToLatest<Publishers.SetFailureType<Output, Failure>,
		Publishers.Map<Self, Publishers.SetFailureType<Output, Failure>>>
	{
		.init(upstream: map { $0.setFailureType(to: Failure.self) })
	}
}
