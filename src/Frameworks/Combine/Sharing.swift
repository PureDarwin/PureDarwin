// Sharing.swift - multicast, makeConnectable, autoconnect and share, and the print operator
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

extension Publishers {
	public final class Multicast<Upstream: Publisher, SubjectType: Subject>: ConnectablePublisher
		where Upstream.Failure == SubjectType.Failure, Upstream.Output == SubjectType.Output
	{
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let createSubject: () -> SubjectType

		private let lock = _Lock()
		private var made: SubjectType?

		public init(upstream: Upstream, createSubject: @escaping () -> SubjectType) {
			self.upstream = upstream
			self.createSubject = createSubject
		}

		private var subject: SubjectType {
			lock.lock()
			defer { lock.unlock() }
			if let s = made { return s }
			let s = createSubject()
			made = s
			return s
		}

		public func receive<S>(subscriber: S) where S: Subscriber, SubjectType.Failure == S.Failure, SubjectType.Output == S.Input {
			subject.subscribe(subscriber)
		}

		public func connect() -> Cancellable { upstream.subscribe(subject) }
	}

	public struct MakeConnectable<Upstream: Publisher>: ConnectablePublisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		private let inner: Multicast<Upstream, PassthroughSubject<Output, Failure>>

		public init(upstream: Upstream) { inner = Multicast(upstream: upstream) { PassthroughSubject() } }

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			inner.receive(subscriber: subscriber)
		}
		public func connect() -> Cancellable { inner.connect() }
	}

	public final class Autoconnect<Upstream: ConnectablePublisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public final let upstream: Upstream

		private let lock = _Lock()
		private var connection: Cancellable?
		private var count = 0

		public init(upstream: Upstream) { self.upstream = upstream }

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let counted = _Counted(subscriber) { [weak self] in self?.release() }
			upstream.subscribe(counted)
			lock.lock()
			count += 1
			let first = connection == nil
			lock.unlock()
			if first {
				let c = upstream.connect()
				lock.lock()
				if connection == nil, count > 0 {
					connection = c
					lock.unlock()
				} else {
					lock.unlock()
					if connection == nil { c.cancel() }
				}
			}
		}

		private func release() {
			lock.lock()
			count -= 1
			var c: Cancellable?
			if count == 0 {
				c = connection
				connection = nil
			}
			lock.unlock()
			c?.cancel()
		}
	}

	public final class Share<Upstream: Publisher>: Publisher, Equatable {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public final let upstream: Upstream
		private let inner: Autoconnect<Multicast<Upstream, PassthroughSubject<Output, Failure>>>

		public init(upstream: Upstream) {
			self.upstream = upstream
			inner = Autoconnect(upstream: Multicast(upstream: upstream) { PassthroughSubject() })
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			inner.receive(subscriber: subscriber)
		}

		public static func == (lhs: Share, rhs: Share) -> Bool { lhs === rhs }
	}

	public struct Print<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let prefix: String
		public let upstream: Upstream
		public let stream: TextOutputStream?

		public init(upstream: Upstream, prefix: String, to stream: TextOutputStream? = nil) {
			self.upstream = upstream
			self.prefix = prefix
			self.stream = stream
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let lead = prefix.isEmpty ? "" : prefix + ": "
			var out = stream
			let say: (String) -> Void = { s in
				if out != nil { out!.write(lead + s + "\n") } else { Swift.print(lead + s) }
			}
			upstream.handleEvents(receiveSubscription: { say("receive subscription: (\($0))") }, receiveOutput: { say("receive value: (\($0))") },
			                      receiveCompletion: {
				switch $0 {
				case .finished: say("receive finished")
				case .failure(let e): say("receive error: (\(e))")
				}
			}, receiveCancel: { say("receive cancel") }, receiveRequest: { say("request \($0)") }).subscribe(subscriber)
		}
	}
}

// tells Autoconnect when one of its subscribers goes away
final class _Counted<Downstream: Subscriber>: Subscriber, Subscription {
	typealias Input = Downstream.Input
	typealias Failure = Downstream.Failure
	private let lock = _Lock()
	private var downstream: Downstream?
	private var upstream: Subscription?
	private var gone: (() -> Void)?

	init(_ d: Downstream, gone: @escaping () -> Void) {
		downstream = d
		self.gone = gone
	}

	private func leave() {
		lock.lock()
		let g = gone
		gone = nil
		lock.unlock()
		g?()
	}

	func receive(subscription: Subscription) {
		lock.lock()
		upstream = subscription
		let d = downstream
		lock.unlock()
		d?.receive(subscription: self)
	}
	func receive(_ input: Input) -> Subscribers.Demand {
		lock.lock()
		let d = downstream
		lock.unlock()
		return d?.receive(input) ?? .none
	}
	func receive(completion: Subscribers.Completion<Failure>) {
		lock.lock()
		let d = downstream
		downstream = nil
		upstream = nil
		lock.unlock()
		d?.receive(completion: completion)
		leave()
	}
	func request(_ demand: Subscribers.Demand) {
		lock.lock()
		let u = upstream
		lock.unlock()
		u?.request(demand)
	}
	func cancel() {
		lock.lock()
		let u = upstream
		upstream = nil
		downstream = nil
		lock.unlock()
		u?.cancel()
		leave()
	}
}

extension Publisher {
	public func multicast<S: Subject>(_ createSubject: @escaping () -> S) -> Publishers.Multicast<Self, S> where Failure == S.Failure, Output == S.Output {
		.init(upstream: self, createSubject: createSubject)
	}
	public func multicast<S: Subject>(subject: S) -> Publishers.Multicast<Self, S> where Failure == S.Failure, Output == S.Output {
		.init(upstream: self) { subject }
	}
	public func share() -> Publishers.Share<Self> { .init(upstream: self) }
	public func print(_ prefix: String = "", to stream: TextOutputStream? = nil) -> Publishers.Print<Self> {
		.init(upstream: self, prefix: prefix, to: stream)
	}
}

extension Publisher where Failure == Never {
	public func makeConnectable() -> Publishers.MakeConnectable<Self> { .init(upstream: self) }
}
