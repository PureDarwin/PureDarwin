// Sources.swift - the publishers that start a chain: Just, Empty, Fail, Deferred, Future, Record, sequences, optionals and results
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// hands out a fixed list of values as they are demanded, then a completion
final class _Emitter<Downstream: Subscriber>: Subscription, CustomStringConvertible, CustomReflectable, CustomPlaygroundDisplayConvertible {
	private let lock = _Lock()
	private let name: String
	private var downstream: Downstream?
	private var next: () -> Downstream.Input?
	private let completion: Subscribers.Completion<Downstream.Failure>
	private var demand = Subscribers.Demand.none
	private var running = false

	init(_ name: String, _ d: Downstream, next: @escaping () -> Downstream.Input?, completion: Subscribers.Completion<Downstream.Failure>) {
		self.name = name
		downstream = d
		self.next = next
		self.completion = completion
	}

	var description: String { name }
	var customMirror: Mirror { Mirror(self, children: [:]) }
	var playgroundDescription: Any { description }

	func request(_ d: Subscribers.Demand) {
		lock.lock()
		guard downstream != nil else {
			lock.unlock()
			return
		}
		demand += d
		if running {
			lock.unlock()
			return
		}
		running = true
		while let s = downstream, demand > 0 {
			guard let v = next() else {
				downstream = nil
				lock.unlock()
				s.receive(completion: completion)
				return
			}
			if demand != .unlimited { demand -= 1 }
			lock.unlock()
			let more = s.receive(v)
			lock.lock()
			demand += more
		}
		running = false
		lock.unlock()
	}

	// a list that is already empty completes without waiting for demand
	func startEmpty() {
		lock.lock()
		let s = downstream
		downstream = nil
		lock.unlock()
		s?.receive(completion: completion)
	}

	func cancel() {
		lock.lock()
		downstream = nil
		lock.unlock()
	}
}

public struct Just<Output>: Publisher {
	public typealias Failure = Never
	public let output: Output

	public init(_ output: Output) { self.output = output }

	public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, S.Failure == Never {
		var once: Output? = output
		let e = _Emitter("Just", subscriber, next: { defer { once = nil }; return once }, completion: .finished)
		subscriber.receive(subscription: e)
	}
}

extension Just: Equatable where Output: Equatable {}

extension Just {
	public func map<T>(_ transform: (Output) -> T) -> Just<T> { Just<T>(transform(output)) }
	public func setFailureType<E: Error>(to failureType: E.Type) -> Result<Output, E>.Publisher { .init(output) }
	public func replaceError(with output: Output) -> Just<Output> { self }
	public func replaceEmpty(with output: Output) -> Just<Output> { self }
	public func removeDuplicates(by predicate: (Output, Output) -> Bool) -> Just<Output> { self }
	public func collect() -> Just<[Output]> { Just<[Output]>([output]) }
	public func count() -> Just<Int> { Just<Int>(1) }
	public func ignoreOutput() -> Empty<Output, Never> { Empty() }
	public func retry(_ times: Int) -> Just<Output> { self }
	public func prefix(_ maxLength: Int) -> Optional<Output>.Publisher { .init(maxLength > 0 ? output : nil) }
	public func dropFirst(_ count: Int = 1) -> Optional<Output>.Publisher { .init(count > 0 ? nil : output) }
	public func filter(_ isIncluded: (Output) -> Bool) -> Optional<Output>.Publisher { .init(isIncluded(output) ? output : nil) }
	public func compactMap<T>(_ transform: (Output) -> T?) -> Optional<T>.Publisher { .init(transform(output)) }
	public func tryMap<T>(_ transform: (Output) throws -> T) -> Result<T, Error>.Publisher { .init(Result { try transform(output) }) }
	public func mapError<E: Error>(_ transform: (Never) -> E) -> Result<Output, E>.Publisher { .init(output) }
}

public struct Empty<Output, Failure: Error>: Publisher, Equatable {
	public let completeImmediately: Bool

	public init(completeImmediately: Bool = true) { self.completeImmediately = completeImmediately }
	public init(completeImmediately: Bool = true, outputType: Output.Type, failureType: Failure.Type) {
		self.completeImmediately = completeImmediately
	}

	public func receive<S>(subscriber: S) where Output == S.Input, Failure == S.Failure, S: Subscriber {
		subscriber.receive(subscription: Subscriptions.empty)
		if completeImmediately { subscriber.receive(completion: .finished) }
	}

	public static func == (lhs: Empty, rhs: Empty) -> Bool { lhs.completeImmediately == rhs.completeImmediately }
}

public struct Fail<Output, Failure: Error>: Publisher {
	public let error: Failure

	public init(error: Failure) { self.error = error }
	public init(outputType: Output.Type, failure: Failure) { error = failure }

	public func receive<S>(subscriber: S) where Output == S.Input, Failure == S.Failure, S: Subscriber {
		subscriber.receive(subscription: Subscriptions.empty)
		subscriber.receive(completion: .failure(error))
	}
}

extension Fail: Equatable where Failure: Equatable {
	public static func == (lhs: Fail, rhs: Fail) -> Bool { lhs.error == rhs.error }
}

public struct Deferred<DeferredPublisher: Publisher>: Publisher {
	public typealias Output = DeferredPublisher.Output
	public typealias Failure = DeferredPublisher.Failure
	public let createPublisher: () -> DeferredPublisher

	public init(createPublisher: @escaping () -> DeferredPublisher) { self.createPublisher = createPublisher }

	public func receive<S>(subscriber: S) where S: Subscriber, DeferredPublisher.Failure == S.Failure, DeferredPublisher.Output == S.Input {
		createPublisher().subscribe(subscriber)
	}
}

public final class Future<Output, Failure: Error>: Publisher {
	public typealias Promise = (Result<Output, Failure>) -> Void

	private let lock = _Lock()
	private var result: Result<Output, Failure>?
	private var waiting: [(Result<Output, Failure>) -> Void] = []

	public init(_ attemptToFulfill: @escaping (@escaping Promise) -> Void) {
		attemptToFulfill { [weak self] r in self?.fulfill(r) }
	}

	private func fulfill(_ r: Result<Output, Failure>) {
		lock.lock()
		guard result == nil else {
			lock.unlock()
			return
		}
		result = r
		let w = waiting
		waiting = []
		lock.unlock()
		for f in w { f(r) }
	}

	public func receive<S>(subscriber: S) where Output == S.Input, Failure == S.Failure, S: Subscriber {
		let out = _Outlet("Future", subscriber)
		let deliver: (Result<Output, Failure>) -> Void = { r in
			switch r {
			case .success(let v):
				out.push(v)
				out.finish(.finished)
			case .failure(let e):
				out.finish(.failure(e))
			}
		}
		out.start()
		lock.lock()
		if let r = result {
			lock.unlock()
			deliver(r)
			return
		}
		waiting.append(deliver)
		lock.unlock()
	}
}

public struct Record<Output, Failure: Error>: Publisher {
	public struct Recording {
		public typealias Input = Output
		public private(set) var output: [Output] = []
		public private(set) var completion: Subscribers.Completion<Failure> = .finished
		private var closed = false

		public init() {}
		public init(output: [Output], completion: Subscribers.Completion<Failure> = .finished) {
			self.output = output
			self.completion = completion
			closed = true
		}

		public mutating func receive(_ input: Input) {
			precondition(!closed, "Recording already received a completion")
			output.append(input)
		}
		public mutating func receive(completion: Subscribers.Completion<Failure>) {
			precondition(!closed, "Recording already received a completion")
			self.completion = completion
			closed = true
		}
	}

	public let recording: Recording

	public init(record: (inout Recording) -> Void) {
		var r = Recording()
		record(&r)
		recording = r
	}
	public init(recording: Recording) { self.recording = recording }
	public init(output: [Output], completion: Subscribers.Completion<Failure>) { recording = Recording(output: output, completion: completion) }

	public func receive<S>(subscriber: S) where Output == S.Input, Failure == S.Failure, S: Subscriber {
		var it = recording.output.makeIterator()
		let e = _Emitter("Record", subscriber, next: { it.next() }, completion: recording.completion)
		subscriber.receive(subscription: e)
		if recording.output.isEmpty { e.startEmpty() }
	}
}

extension Publishers {
	public struct Sequence<Elements: Swift.Sequence, Failure: Error>: Publisher {
		public typealias Output = Elements.Element
		public let sequence: Elements

		public init(sequence: Elements) { self.sequence = sequence }

		public func receive<S>(subscriber: S) where Failure == S.Failure, S: Subscriber, Elements.Element == S.Input {
			var it = sequence.makeIterator()
			var peeked = it.next()
			let empty = peeked == nil
			let e = _Emitter("Sequence", subscriber, next: {
				guard let v = peeked else { return nil }
				peeked = it.next()
				return v
			}, completion: .finished)
			subscriber.receive(subscription: e)
			if empty { e.startEmpty() }
		}
	}
}

extension Sequence {
	public var publisher: Publishers.Sequence<Self, Never> { Publishers.Sequence(sequence: self) }
}

extension Publishers.Sequence: Equatable where Elements: Equatable {}

extension Optional {
	public struct Publisher: Combine.Publisher {
		public typealias Output = Wrapped
		public typealias Failure = Never
		public let output: Wrapped?

		public init(_ output: Output?) { self.output = output }

		public func receive<S>(subscriber: S) where Wrapped == S.Input, S: Subscriber, S.Failure == Never {
			guard let v = output else {
				subscriber.receive(subscription: Subscriptions.empty)
				subscriber.receive(completion: .finished)
				return
			}
			Just(v).subscribe(subscriber)
		}
	}

	public var publisher: Optional<Wrapped>.Publisher { .init(self) }
}

extension Result {
	public struct Publisher: Combine.Publisher {
		public typealias Output = Success
		public let result: Result<Success, Failure>

		public init(_ result: Result<Output, Failure>) { self.result = result }
		public init(_ output: Output) { result = .success(output) }
		public init(_ failure: Failure) { result = .failure(failure) }

		public func receive<S>(subscriber: S) where Success == S.Input, Failure == S.Failure, S: Subscriber {
			switch result {
			case .success(let v):
				var once: Success? = v
				let e = _Emitter("Once", subscriber, next: { defer { once = nil }; return once }, completion: .finished)
				subscriber.receive(subscription: e)
			case .failure(let err):
				subscriber.receive(subscription: Subscriptions.empty)
				subscriber.receive(completion: .failure(err))
			}
		}
	}

	public var publisher: Result<Success, Failure>.Publisher { .init(self) }
}

extension Record.Recording: Codable where Output: Codable, Failure: Codable {
	private enum CodingKeys: String, CodingKey { case output, completion }
	public init(from decoder: Decoder) throws {
		let c = try decoder.container(keyedBy: CodingKeys.self)
		self.init(output: try c.decode([Output].self, forKey: .output), completion: try c.decode(Subscribers.Completion<Failure>.self, forKey: .completion))
	}
	public func encode(to encoder: Encoder) throws {
		var c = encoder.container(keyedBy: CodingKeys.self)
		try c.encode(output, forKey: .output)
		try c.encode(completion, forKey: .completion)
	}
}

extension Record: Codable where Output: Codable, Failure: Codable {}
