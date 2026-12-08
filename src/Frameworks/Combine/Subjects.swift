// Subjects.swift - PassthroughSubject, CurrentValueSubject and the sink and assign subscribers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// one subscriber of a subject, with its own demand
final class _Conduit<Output, Failure: Error>: Subscription, CustomStringConvertible, CustomReflectable, CustomPlaygroundDisplayConvertible {
	let lock = _Lock()
	var downstream: AnySubscriber<Output, Failure>?
	var demand = Subscribers.Demand.none
	// a CurrentValueSubject hands its value over at the first demand
	var initial: Output?
	weak var owner: _SubjectCore<Output, Failure>?

	init(_ d: AnySubscriber<Output, Failure>, owner: _SubjectCore<Output, Failure>, initial: Output?) {
		downstream = d
		self.owner = owner
		self.initial = initial
	}

	var description: String { owner?.name ?? "Subject" }
	var customMirror: Mirror { Mirror(self, children: [:]) }
	var playgroundDescription: Any { description }

	func offer(_ v: Output) {
		lock.lock()
		guard let d = downstream, demand > 0 else {
			lock.unlock()
			return
		}
		if demand != .unlimited { demand -= 1 }
		lock.unlock()
		let more = d.receive(v)
		if more > 0 {
			lock.lock()
			demand += more
			lock.unlock()
		}
	}

	func complete(_ c: Subscribers.Completion<Failure>) {
		lock.lock()
		let d = downstream
		downstream = nil
		lock.unlock()
		d?.receive(completion: c)
	}

	func request(_ d: Subscribers.Demand) {
		lock.lock()
		guard let s = downstream else {
			lock.unlock()
			return
		}
		demand += d
		if let v = initial, demand > 0 {
			initial = nil
			if demand != .unlimited { demand -= 1 }
			lock.unlock()
			let more = s.receive(v)
			if more > 0 {
				lock.lock()
				demand += more
				lock.unlock()
			}
			return
		}
		lock.unlock()
	}

	func cancel() {
		lock.lock()
		downstream = nil
		lock.unlock()
		owner?.remove(self)
	}
}

// what both subjects share: the subscribers, the completion and the upstream subscriptions
final class _SubjectCore<Output, Failure: Error> {
	let lock = _Lock()
	let name: String
	var conduits: [ObjectIdentifier: _Conduit<Output, Failure>] = [:]
	var completion: Subscribers.Completion<Failure>?
	var upstreams: [Subscription] = []

	init(_ name: String) { self.name = name }

	func attach<S: Subscriber>(_ s: S, initial: () -> Output?) where S.Input == Output, S.Failure == Failure {
		lock.lock()
		if let c = completion {
			lock.unlock()
			s.receive(subscription: Subscriptions.empty)
			s.receive(completion: c)
			return
		}
		let conduit = _Conduit(AnySubscriber(s), owner: self, initial: initial())
		conduits[ObjectIdentifier(conduit)] = conduit
		lock.unlock()
		s.receive(subscription: conduit)
	}

	func remove(_ c: _Conduit<Output, Failure>) {
		lock.lock()
		conduits[ObjectIdentifier(c)] = nil
		lock.unlock()
	}

	func send(_ v: Output) {
		lock.lock()
		guard completion == nil else {
			lock.unlock()
			return
		}
		let all = Array(conduits.values)
		lock.unlock()
		for c in all { c.offer(v) }
	}

	func send(completion c: Subscribers.Completion<Failure>) {
		lock.lock()
		guard completion == nil else {
			lock.unlock()
			return
		}
		completion = c
		let all = Array(conduits.values)
		conduits.removeAll()
		upstreams.removeAll()
		lock.unlock()
		for x in all { x.complete(c) }
	}

	func send(subscription: Subscription) {
		lock.lock()
		upstreams.append(subscription)
		lock.unlock()
		subscription.request(.unlimited)
	}

	deinit {
		for u in upstreams { u.cancel() }
	}
}

public final class PassthroughSubject<Output, Failure: Error>: Subject {
	let core = _SubjectCore<Output, Failure>("PassthroughSubject")

	public init() {}

	public func send(subscription: Subscription) { core.send(subscription: subscription) }
	public func receive<S>(subscriber: S) where Output == S.Input, Failure == S.Failure, S: Subscriber {
		core.attach(subscriber) { nil }
	}
	public func send(_ input: Output) { core.send(input) }
	public func send(completion: Subscribers.Completion<Failure>) { core.send(completion: completion) }
}

public final class CurrentValueSubject<Output, Failure: Error>: Subject {
	let core = _SubjectCore<Output, Failure>("CurrentValueSubject")
	private var current: Output

	public final var value: Output {
		get { core.lock.run { current } }
		set { send(newValue) }
	}

	public init(_ value: Output) { current = value }

	public func send(subscription: Subscription) { core.send(subscription: subscription) }
	public func receive<S>(subscriber: S) where Output == S.Input, Failure == S.Failure, S: Subscriber {
		core.attach(subscriber) { current }
	}
	public func send(_ input: Output) {
		core.lock.lock()
		if core.completion != nil {
			core.lock.unlock()
			return
		}
		current = input
		core.lock.unlock()
		core.send(input)
	}
	public func send(completion: Subscribers.Completion<Failure>) { core.send(completion: completion) }
}

// subscribers

extension Subscribers {
	public final class Sink<Input, Failure: Error>: Subscriber, Cancellable, CustomStringConvertible, CustomReflectable,
		CustomPlaygroundDisplayConvertible
	{
		public var receiveValue: (Input) -> Void { lock.run { valueHandler ?? { _ in } } }
		public var receiveCompletion: (Subscribers.Completion<Failure>) -> Void { lock.run { completionHandler ?? { _ in } } }

		private let lock = _Lock()
		private var valueHandler: ((Input) -> Void)?
		private var completionHandler: ((Subscribers.Completion<Failure>) -> Void)?
		private var subscription: Subscription?
		private var done = false

		public var description: String { "Sink" }
		public var customMirror: Mirror { Mirror(self, children: [:]) }
		public var playgroundDescription: Any { description }

		public init(receiveCompletion: @escaping (Subscribers.Completion<Failure>) -> Void, receiveValue: @escaping (Input) -> Void) {
			valueHandler = receiveValue
			completionHandler = receiveCompletion
		}

		public func receive(subscription s: Subscription) {
			lock.lock()
			guard subscription == nil, !done else {
				lock.unlock()
				s.cancel()
				return
			}
			subscription = s
			lock.unlock()
			s.request(.unlimited)
		}

		public func receive(_ value: Input) -> Subscribers.Demand {
			lock.lock()
			let h = valueHandler
			lock.unlock()
			h?(value)
			return .none
		}

		public func receive(completion: Subscribers.Completion<Failure>) {
			lock.lock()
			let h = completionHandler
			done = true
			subscription = nil
			valueHandler = nil
			completionHandler = nil
			lock.unlock()
			h?(completion)
		}

		public func cancel() {
			lock.lock()
			done = true
			let s = subscription
			subscription = nil
			valueHandler = nil
			completionHandler = nil
			lock.unlock()
			s?.cancel()
		}
	}

	public final class Assign<Root, Input>: Subscriber, Cancellable, CustomStringConvertible, CustomReflectable,
		CustomPlaygroundDisplayConvertible
	{
		public typealias Failure = Never

		public private(set) var object: Root?
		public let keyPath: ReferenceWritableKeyPath<Root, Input>

		private let lock = _Lock()
		private var subscription: Subscription?

		public var description: String { "Assign \(Root.self)." }
		public var customMirror: Mirror { Mirror(self, children: ["object": object as Any, "keyPath": keyPath]) }
		public var playgroundDescription: Any { description }

		public init(object: Root, keyPath: ReferenceWritableKeyPath<Root, Input>) {
			self.object = object
			self.keyPath = keyPath
		}

		public func receive(subscription s: Subscription) {
			lock.lock()
			guard subscription == nil, object != nil else {
				lock.unlock()
				s.cancel()
				return
			}
			subscription = s
			lock.unlock()
			s.request(.unlimited)
		}

		public func receive(_ value: Input) -> Subscribers.Demand {
			lock.lock()
			let o = object
			lock.unlock()
			o?[keyPath: keyPath] = value
			return .none
		}

		public func receive(completion: Subscribers.Completion<Never>) {
			lock.lock()
			object = nil
			subscription = nil
			lock.unlock()
		}

		public func cancel() {
			lock.lock()
			let s = subscription
			subscription = nil
			object = nil
			lock.unlock()
			s?.cancel()
		}
	}
}

extension Publisher {
	public func sink(receiveCompletion: @escaping (Subscribers.Completion<Failure>) -> Void,
	                 receiveValue: @escaping (Output) -> Void) -> AnyCancellable {
		let s = Subscribers.Sink<Output, Failure>(receiveCompletion: receiveCompletion, receiveValue: receiveValue)
		subscribe(s)
		return AnyCancellable(s)
	}
}

extension Publisher where Failure == Never {
	public func sink(receiveValue: @escaping (Output) -> Void) -> AnyCancellable {
		sink(receiveCompletion: { _ in }, receiveValue: receiveValue)
	}

	public func assign<Root>(to keyPath: ReferenceWritableKeyPath<Root, Output>, on object: Root) -> AnyCancellable {
		let s = Subscribers.Assign(object: object, keyPath: keyPath)
		subscribe(s)
		return AnyCancellable(s)
	}
}
