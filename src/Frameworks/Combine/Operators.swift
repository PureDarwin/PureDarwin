// Operators.swift - the operators that work on one value at a time: map, filter, scan, drop, first, prefix and their throwing forms
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

func _try<T, E>(_ body: () throws -> T, _ f: (T) -> _Step<E, Error>) -> _Step<E, Error> {
	do { return f(try body()) } catch { return .fail(error) }
}

extension Publishers {
	public struct Map<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let transform: (Upstream.Output) -> Output

		public init(upstream: Upstream, transform: @escaping (Upstream.Output) -> Output) {
			self.upstream = upstream
			self.transform = transform
		}

		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, Upstream.Failure == S.Failure {
			let t = transform
			upstream.subscribe(_Relay("Map", subscriber, value: { .emit(t($0)) }, completion: _forward))
		}
	}

	public struct TryMap<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Error
		public let upstream: Upstream
		public let transform: (Upstream.Output) throws -> Output

		public init(upstream: Upstream, transform: @escaping (Upstream.Output) throws -> Output) {
			self.upstream = upstream
			self.transform = transform
		}

		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, S.Failure == Error {
			let t = transform
			upstream.subscribe(_Relay("TryMap", subscriber, value: { v in _try({ try t(v) }) { .emit($0) } }, completion: _eraseFailure))
		}

		public func map<T>(_ transform: @escaping (Output) -> T) -> Publishers.TryMap<Upstream, T> {
			let prev = self.transform
			return Publishers.TryMap(upstream: upstream) { try transform(prev($0)) }
		}
	}

	public struct MapError<Upstream: Publisher, Failure: Error>: Publisher {
		public typealias Output = Upstream.Output
		public let upstream: Upstream
		public let transform: (Upstream.Failure) -> Failure

		public init(upstream: Upstream, transform: @escaping (Upstream.Failure) -> Failure) {
			self.upstream = upstream
			self.transform = transform
		}
		public init(upstream: Upstream, _ map: @escaping (Upstream.Failure) -> Failure) {
			self.init(upstream: upstream, transform: map)
		}

		public func receive<S>(subscriber: S) where Failure == S.Failure, S: Subscriber, Upstream.Output == S.Input {
			let t = transform
			upstream.subscribe(_Relay("MapError", subscriber, value: { .emit($0) }, completion: { $0.mapFailure(t) }))
		}
	}

	public struct MapKeyPath<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let keyPath: KeyPath<Upstream.Output, Output>

		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, Upstream.Failure == S.Failure {
			let k = keyPath
			upstream.subscribe(_Relay("ValueForKey", subscriber, value: { .emit($0[keyPath: k]) }, completion: _forward))
		}
	}

	public struct MapKeyPath2<Upstream: Publisher, Output0, Output1>: Publisher {
		public typealias Output = (Output0, Output1)
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let keyPath0: KeyPath<Upstream.Output, Output0>
		public let keyPath1: KeyPath<Upstream.Output, Output1>

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == (Output0, Output1) {
			let k0 = keyPath0, k1 = keyPath1
			upstream.subscribe(_Relay("ValueForKeys", subscriber, value: { .emit(($0[keyPath: k0], $0[keyPath: k1])) }, completion: _forward))
		}
	}

	public struct MapKeyPath3<Upstream: Publisher, Output0, Output1, Output2>: Publisher {
		public typealias Output = (Output0, Output1, Output2)
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let keyPath0: KeyPath<Upstream.Output, Output0>
		public let keyPath1: KeyPath<Upstream.Output, Output1>
		public let keyPath2: KeyPath<Upstream.Output, Output2>

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == (Output0, Output1, Output2) {
			let k0 = keyPath0, k1 = keyPath1, k2 = keyPath2
			upstream.subscribe(_Relay("ValueForKeys", subscriber, value: { .emit(($0[keyPath: k0], $0[keyPath: k1], $0[keyPath: k2])) },
			                          completion: _forward))
		}
	}

	public struct Filter<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let isIncluded: (Upstream.Output) -> Bool

		public init(upstream: Upstream, isIncluded: @escaping (Upstream.Output) -> Bool) {
			self.upstream = upstream
			self.isIncluded = isIncluded
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let f = isIncluded
			upstream.subscribe(_Relay("Filter", subscriber, value: { f($0) ? .emit($0) : .skip }, completion: _forward))
		}
	}

	public struct TryFilter<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let isIncluded: (Upstream.Output) throws -> Bool

		public init(upstream: Upstream, isIncluded: @escaping (Upstream.Output) throws -> Bool) {
			self.upstream = upstream
			self.isIncluded = isIncluded
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Error {
			let f = isIncluded
			upstream.subscribe(_Relay("TryFilter", subscriber, value: { v in _try({ try f(v) }) { $0 ? .emit(v) : .skip } },
			                          completion: _eraseFailure))
		}
	}

	public struct CompactMap<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let transform: (Upstream.Output) -> Output?

		public init(upstream: Upstream, transform: @escaping (Upstream.Output) -> Output?) {
			self.upstream = upstream
			self.transform = transform
		}

		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, Upstream.Failure == S.Failure {
			let t = transform
			upstream.subscribe(_Relay("CompactMap", subscriber, value: { t($0).map { .emit($0) } ?? .skip }, completion: _forward))
		}

		public func map<T>(_ transform: @escaping (Output) -> T) -> Publishers.CompactMap<Upstream, T> {
			let prev = self.transform
			return Publishers.CompactMap(upstream: upstream) { prev($0).map(transform) }
		}
	}

	public struct TryCompactMap<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Error
		public let upstream: Upstream
		public let transform: (Upstream.Output) throws -> Output?

		public init(upstream: Upstream, transform: @escaping (Upstream.Output) throws -> Output?) {
			self.upstream = upstream
			self.transform = transform
		}

		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, S.Failure == Error {
			let t = transform
			upstream.subscribe(_Relay("TryCompactMap", subscriber, value: { v in _try({ try t(v) }) { $0.map { .emit($0) } ?? .skip } },
			                          completion: _eraseFailure))
		}
	}

	public struct RemoveDuplicates<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let predicate: (Output, Output) -> Bool

		public init(upstream: Upstream, predicate: @escaping (Output, Output) -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let p = predicate
			var last: Output?
			upstream.subscribe(_Relay("RemoveDuplicates", subscriber, value: { v in
				if let l = last, p(l, v) { return .skip }
				last = v
				return .emit(v)
			}, completion: _forward))
		}
	}

	public struct TryRemoveDuplicates<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let predicate: (Output, Output) throws -> Bool

		public init(upstream: Upstream, predicate: @escaping (Output, Output) throws -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Error {
			let p = predicate
			var last: Output?
			upstream.subscribe(_Relay("TryRemoveDuplicates", subscriber, value: { v in
				guard let l = last else {
					last = v
					return .emit(v)
				}
				return _try({ try p(l, v) }) { same in
					if same { return .skip }
					last = v
					return .emit(v)
				}
			}, completion: _eraseFailure))
		}
	}

	public struct Scan<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let initialResult: Output
		public let nextPartialResult: (Output, Upstream.Output) -> Output

		public init(upstream: Upstream, initialResult: Output, nextPartialResult: @escaping (Output, Upstream.Output) -> Output) {
			self.upstream = upstream
			self.initialResult = initialResult
			self.nextPartialResult = nextPartialResult
		}

		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, Upstream.Failure == S.Failure {
			let f = nextPartialResult
			var acc = initialResult
			upstream.subscribe(_Relay("Scan", subscriber, value: { acc = f(acc, $0); return .emit(acc) }, completion: _forward))
		}
	}

	public struct TryScan<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Error
		public let upstream: Upstream
		public let initialResult: Output
		public let nextPartialResult: (Output, Upstream.Output) throws -> Output

		public init(upstream: Upstream, initialResult: Output, nextPartialResult: @escaping (Output, Upstream.Output) throws -> Output) {
			self.upstream = upstream
			self.initialResult = initialResult
			self.nextPartialResult = nextPartialResult
		}

		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, S.Failure == Error {
			let f = nextPartialResult
			var acc = initialResult
			upstream.subscribe(_Relay("TryScan", subscriber, value: { v in _try({ try f(acc, v) }) { acc = $0; return .emit($0) } },
			                          completion: _eraseFailure))
		}
	}

	public struct Drop<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let count: Int

		public init(upstream: Upstream, count: Int) {
			self.upstream = upstream
			self.count = count
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			var left = count
			upstream.subscribe(_Relay("Drop", subscriber, value: { v in
				if left > 0 {
					left -= 1
					return .skip
				}
				return .emit(v)
			}, completion: _forward))
		}
	}

	public struct DropWhile<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let predicate: (Upstream.Output) -> Bool

		public init(upstream: Upstream, predicate: @escaping (Output) -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let p = predicate
			var dropping = true
			upstream.subscribe(_Relay("DropWhile", subscriber, value: { v in
				if dropping, p(v) { return .skip }
				dropping = false
				return .emit(v)
			}, completion: _forward))
		}
	}

	public struct TryDropWhile<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let predicate: (Upstream.Output) throws -> Bool

		public init(upstream: Upstream, predicate: @escaping (Output) throws -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Error {
			let p = predicate
			var dropping = true
			upstream.subscribe(_Relay("TryDropWhile", subscriber, value: { v in
				guard dropping else { return .emit(v) }
				return _try({ try p(v) }) { d in
					if d { return .skip }
					dropping = false
					return .emit(v)
				}
			}, completion: _eraseFailure))
		}
	}

	public struct First<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream

		public init(upstream: Upstream) { self.upstream = upstream }

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			upstream.subscribe(_Relay("First", subscriber, value: { .emitAndFinish($0) }, completion: _forward))
		}
	}

	public struct FirstWhere<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let predicate: (Upstream.Output) -> Bool

		public init(upstream: Upstream, predicate: @escaping (Output) -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let p = predicate
			upstream.subscribe(_Relay("TryFirst", subscriber, value: { p($0) ? .emitAndFinish($0) : .skip }, completion: _forward))
		}
	}

	public struct TryFirstWhere<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let predicate: (Upstream.Output) throws -> Bool

		public init(upstream: Upstream, predicate: @escaping (Output) throws -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Error {
			let p = predicate
			upstream.subscribe(_Relay("TryFirstWhere", subscriber, value: { v in _try({ try p(v) }) { $0 ? .emitAndFinish(v) : .skip } },
			                          completion: _eraseFailure))
		}
	}

	public struct Output<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let range: CountableRange<Int>

		public init(upstream: Upstream, range: CountableRange<Int>) {
			precondition(range.lowerBound >= 0, "lowerBound must not be negative")
			self.upstream = upstream
			self.range = range
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let r = range
			var index = 0
			upstream.subscribe(_Relay("Output", subscriber, value: { v in
				defer { index += 1 }
				if index < r.lowerBound { return .skip }
				if index + 1 >= r.upperBound { return index < r.upperBound ? .emitAndFinish(v) : .finish }
				return .emit(v)
			}, completion: _forward))
		}
	}

	public struct PrefixWhile<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let predicate: (Upstream.Output) -> Bool

		public init(upstream: Upstream, predicate: @escaping (Upstream.Output) -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let p = predicate
			upstream.subscribe(_Relay("PrefixWhile", subscriber, value: { p($0) ? .emit($0) : .finish }, completion: _forward))
		}
	}

	public struct TryPrefixWhile<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let predicate: (Upstream.Output) throws -> Bool

		public init(upstream: Upstream, predicate: @escaping (Upstream.Output) throws -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Error {
			let p = predicate
			upstream.subscribe(_Relay("TryPrefixWhile", subscriber, value: { v in _try({ try p(v) }) { $0 ? .emit(v) : .finish } },
			                          completion: _eraseFailure))
		}
	}

	public struct SetFailureType<Upstream: Publisher, Failure: Error>: Publisher where Upstream.Failure == Never {
		public typealias Output = Upstream.Output
		public let upstream: Upstream

		public init(upstream: Upstream) { self.upstream = upstream }

		public func receive<S>(subscriber: S) where Failure == S.Failure, S: Subscriber, Upstream.Output == S.Input {
			upstream.subscribe(_Relay("SetFailureType", subscriber, value: { .emit($0) }, completion: { _ in .finished }))
		}

		public func setFailureType<E: Error>(to failure: E.Type) -> Publishers.SetFailureType<Upstream, E> { .init(upstream: upstream) }
	}

	public struct ReplaceError<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Never
		public let output: Upstream.Output
		public let upstream: Upstream

		public init(upstream: Upstream, output: Output) {
			self.upstream = upstream
			self.output = output
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Never {
			let out = _Outlet("ReplaceError", subscriber)
			let replacement = output
			let tap = _Tap<Output, Upstream.Failure>(value: { out.push($0); return .none }, completion: { c in
				if case .failure = c { out.push(replacement) }
				out.finish(.finished)
			})
			out.onCancel { tap.cancel() }
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct ReplaceEmpty<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let output: Upstream.Output
		public let upstream: Upstream

		public init(upstream: Upstream, output: Output) {
			self.upstream = upstream
			self.output = output
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let replacement = output
			var seen = false
			let out = _Outlet("ReplaceEmpty", subscriber)
			let tap = _Tap<Output, Failure>(value: { seen = true; out.push($0); return .none }, completion: { c in
				if case .finished = c, !seen { out.push(replacement) }
				out.finish(c)
			})
			out.onCancel { tap.cancel() }
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct AssertNoFailure<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Never
		public let upstream: Upstream
		public let prefix: String
		public let file: StaticString
		public let line: UInt

		public init(upstream: Upstream, prefix: String, file: StaticString, line: UInt) {
			self.upstream = upstream
			self.prefix = prefix
			self.file = file
			self.line = line
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Never {
			let p = prefix, f = file, l = line
			upstream.subscribe(_Relay("AssertNoFailure", subscriber, value: { .emit($0) }, completion: { c in
				if case .failure(let e) = c { fatalError("\(p)\(p.isEmpty ? "" : " ")\(e)", file: f, line: l) }
				return .finished
			}))
		}
	}

	public struct IgnoreOutput<Upstream: Publisher>: Publisher {
		public typealias Output = Never
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream

		public init(upstream: Upstream) { self.upstream = upstream }

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == Never {
			upstream.subscribe(_Relay("IgnoreOutput", subscriber, value: { _ in .skip }, completion: _forward))
		}
	}

	public struct HandleEvents<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public var receiveSubscription: ((Subscription) -> Void)?
		public var receiveOutput: ((Upstream.Output) -> Void)?
		public var receiveCompletion: ((Subscribers.Completion<Upstream.Failure>) -> Void)?
		public var receiveCancel: (() -> Void)?
		public var receiveRequest: ((Subscribers.Demand) -> Void)?

		public init(upstream: Upstream, receiveSubscription: ((Subscription) -> Void)? = nil, receiveOutput: ((Output) -> Void)? = nil,
		            receiveCompletion: ((Subscribers.Completion<Failure>) -> Void)? = nil, receiveCancel: (() -> Void)? = nil,
		            receiveRequest: ((Subscribers.Demand) -> Void)?) {
			self.upstream = upstream
			self.receiveSubscription = receiveSubscription
			self.receiveOutput = receiveOutput
			self.receiveCompletion = receiveCompletion
			self.receiveCancel = receiveCancel
			self.receiveRequest = receiveRequest
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			upstream.subscribe(_Events(subscriber, self))
		}
	}
}

// HandleEvents sees every call in both directions
final class _Events<Upstream: Publisher, Downstream: Subscriber>: Subscriber, Subscription, CustomStringConvertible
	where Upstream.Output == Downstream.Input, Upstream.Failure == Downstream.Failure
{
	typealias Input = Upstream.Output
	typealias Failure = Upstream.Failure
	private let lock = _Lock()
	private var downstream: Downstream?
	private var upstream: Subscription?
	private var hooks: Publishers.HandleEvents<Upstream>?

	init(_ d: Downstream, _ h: Publishers.HandleEvents<Upstream>) {
		downstream = d
		hooks = h
	}

	var description: String { "HandleEvents" }

	func receive(subscription: Subscription) {
		lock.lock()
		guard upstream == nil, let d = downstream else {
			lock.unlock()
			subscription.cancel()
			return
		}
		upstream = subscription
		let h = hooks
		lock.unlock()
		h?.receiveSubscription?(subscription)
		d.receive(subscription: self)
	}
	func receive(_ input: Input) -> Subscribers.Demand {
		lock.lock()
		let h = hooks, d = downstream
		lock.unlock()
		guard let d else { return .none }
		h?.receiveOutput?(input)
		let more = d.receive(input)
		if more > 0 { h?.receiveRequest?(more) }
		return more
	}
	func receive(completion: Subscribers.Completion<Failure>) {
		lock.lock()
		let h = hooks, d = downstream
		hooks = nil
		downstream = nil
		upstream = nil
		lock.unlock()
		h?.receiveCompletion?(completion)
		d?.receive(completion: completion)
	}
	func request(_ demand: Subscribers.Demand) {
		lock.lock()
		let h = hooks, u = upstream
		lock.unlock()
		h?.receiveRequest?(demand)
		u?.request(demand)
	}
	func cancel() {
		lock.lock()
		let h = hooks, u = upstream
		hooks = nil
		downstream = nil
		upstream = nil
		lock.unlock()
		h?.receiveCancel?()
		u?.cancel()
	}
}

extension Publishers.Map {
	public func map<T>(_ transform: @escaping (Output) -> T) -> Publishers.Map<Upstream, T> {
		let t = self.transform
		return .init(upstream: upstream) { transform(t($0)) }
	}
	public func tryMap<T>(_ transform: @escaping (Output) throws -> T) -> Publishers.TryMap<Upstream, T> {
		let t = self.transform
		return .init(upstream: upstream) { try transform(t($0)) }
	}
}

extension Publishers.Filter {
	public func filter(_ isIncluded: @escaping (Output) -> Bool) -> Publishers.Filter<Upstream> {
		let f = self.isIncluded
		return .init(upstream: upstream) { f($0) && isIncluded($0) }
	}
}

extension Publishers.CompactMap {
	public func compactMap<T>(_ transform: @escaping (Output) -> T?) -> Publishers.CompactMap<Upstream, T> {
		let t = self.transform
		return .init(upstream: upstream) { t($0).flatMap(transform) }
	}
}

extension Publisher {
	public func map<T>(_ transform: @escaping (Output) -> T) -> Publishers.Map<Self, T> { .init(upstream: self, transform: transform) }
	public func tryMap<T>(_ transform: @escaping (Output) throws -> T) -> Publishers.TryMap<Self, T> { .init(upstream: self, transform: transform) }
	public func mapError<E: Error>(_ transform: @escaping (Failure) -> E) -> Publishers.MapError<Self, E> { .init(upstream: self, transform: transform) }
	public func map<T>(_ keyPath: KeyPath<Output, T>) -> Publishers.MapKeyPath<Self, T> { .init(upstream: self, keyPath: keyPath) }
	public func map<T0, T1>(_ keyPath0: KeyPath<Output, T0>, _ keyPath1: KeyPath<Output, T1>) -> Publishers.MapKeyPath2<Self, T0, T1> {
		.init(upstream: self, keyPath0: keyPath0, keyPath1: keyPath1)
	}
	public func map<T0, T1, T2>(_ keyPath0: KeyPath<Output, T0>, _ keyPath1: KeyPath<Output, T1>,
	                            _ keyPath2: KeyPath<Output, T2>) -> Publishers.MapKeyPath3<Self, T0, T1, T2> {
		.init(upstream: self, keyPath0: keyPath0, keyPath1: keyPath1, keyPath2: keyPath2)
	}
	public func filter(_ isIncluded: @escaping (Output) -> Bool) -> Publishers.Filter<Self> { .init(upstream: self, isIncluded: isIncluded) }
	public func tryFilter(_ isIncluded: @escaping (Output) throws -> Bool) -> Publishers.TryFilter<Self> { .init(upstream: self, isIncluded: isIncluded) }
	public func compactMap<T>(_ transform: @escaping (Output) -> T?) -> Publishers.CompactMap<Self, T> { .init(upstream: self, transform: transform) }
	public func tryCompactMap<T>(_ transform: @escaping (Output) throws -> T?) -> Publishers.TryCompactMap<Self, T> {
		.init(upstream: self, transform: transform)
	}
	public func removeDuplicates(by predicate: @escaping (Output, Output) -> Bool) -> Publishers.RemoveDuplicates<Self> {
		.init(upstream: self, predicate: predicate)
	}
	public func tryRemoveDuplicates(by predicate: @escaping (Output, Output) throws -> Bool) -> Publishers.TryRemoveDuplicates<Self> {
		.init(upstream: self, predicate: predicate)
	}
	public func scan<T>(_ initialResult: T, _ nextPartialResult: @escaping (T, Output) -> T) -> Publishers.Scan<Self, T> {
		.init(upstream: self, initialResult: initialResult, nextPartialResult: nextPartialResult)
	}
	public func tryScan<T>(_ initialResult: T, _ nextPartialResult: @escaping (T, Output) throws -> T) -> Publishers.TryScan<Self, T> {
		.init(upstream: self, initialResult: initialResult, nextPartialResult: nextPartialResult)
	}
	public func dropFirst(_ count: Int = 1) -> Publishers.Drop<Self> { .init(upstream: self, count: count) }
	public func drop(while predicate: @escaping (Output) -> Bool) -> Publishers.DropWhile<Self> { .init(upstream: self, predicate: predicate) }
	public func tryDrop(while predicate: @escaping (Output) throws -> Bool) -> Publishers.TryDropWhile<Self> { .init(upstream: self, predicate: predicate) }
	public func first() -> Publishers.First<Self> { .init(upstream: self) }
	public func first(where predicate: @escaping (Output) -> Bool) -> Publishers.FirstWhere<Self> { .init(upstream: self, predicate: predicate) }
	public func tryFirst(where predicate: @escaping (Output) throws -> Bool) -> Publishers.TryFirstWhere<Self> { .init(upstream: self, predicate: predicate) }
	public func output(at index: Int) -> Publishers.Output<Self> { output(in: index...index) }
	public func output<R: RangeExpression>(in range: R) -> Publishers.Output<Self> where R.Bound == Int {
		.init(upstream: self, range: range.relative(to: 0..<Int.max))
	}
	public func prefix(_ maxLength: Int) -> Publishers.Output<Self> { output(in: ..<maxLength) }
	public func prefix(while predicate: @escaping (Output) -> Bool) -> Publishers.PrefixWhile<Self> { .init(upstream: self, predicate: predicate) }
	public func tryPrefix(while predicate: @escaping (Output) throws -> Bool) -> Publishers.TryPrefixWhile<Self> {
		.init(upstream: self, predicate: predicate)
	}
	public func replaceEmpty(with output: Output) -> Publishers.ReplaceEmpty<Self> { .init(upstream: self, output: output) }
	public func replaceError(with output: Output) -> Publishers.ReplaceError<Self> { .init(upstream: self, output: output) }
	public func assertNoFailure(_ prefix: String = "", file: StaticString = #file, line: UInt = #line) -> Publishers.AssertNoFailure<Self> {
		.init(upstream: self, prefix: prefix, file: file, line: line)
	}
	public func ignoreOutput() -> Publishers.IgnoreOutput<Self> { .init(upstream: self) }
	public func handleEvents(receiveSubscription: ((Subscription) -> Void)? = nil, receiveOutput: ((Output) -> Void)? = nil,
	                         receiveCompletion: ((Subscribers.Completion<Failure>) -> Void)? = nil, receiveCancel: (() -> Void)? = nil,
	                         receiveRequest: ((Subscribers.Demand) -> Void)? = nil) -> Publishers.HandleEvents<Self> {
		.init(upstream: self, receiveSubscription: receiveSubscription, receiveOutput: receiveOutput, receiveCompletion: receiveCompletion,
		      receiveCancel: receiveCancel, receiveRequest: receiveRequest)
	}
}

extension Publisher where Output: Equatable {
	public func removeDuplicates() -> Publishers.RemoveDuplicates<Self> { removeDuplicates(by: ==) }
}

extension Publisher where Failure == Never {
	public func setFailureType<E: Error>(to failureType: E.Type) -> Publishers.SetFailureType<Self, E> { .init(upstream: self) }
}



extension Publisher {
	public func replaceNil<T>(with output: T) -> Publishers.Map<Self, T> where Output == T? {
		map { $0 ?? output }
	}

	public func flatMap<P: Publisher>(maxPublishers: Subscribers.Demand = .unlimited, _ transform: @escaping (Output) -> P) -> Publishers.FlatMap<Publishers.SetFailureType<P, Failure>, Self> where P.Failure == Never {
		Publishers.FlatMap(upstream: self, maxPublishers: maxPublishers) { transform($0).setFailureType(to: Failure.self) }
	}
}

extension Publisher where Failure == Never {
	public func flatMap<P: Publisher>(maxPublishers: Subscribers.Demand = .unlimited, _ transform: @escaping (Output) -> P) -> Publishers.FlatMap<P, Self> where P.Failure == Never {
		Publishers.FlatMap(upstream: self, maxPublishers: maxPublishers, transform: transform)
	}
}
