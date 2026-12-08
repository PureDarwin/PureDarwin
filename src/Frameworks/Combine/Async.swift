// Async.swift - publishers as async sequences
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// asks upstream for one value per next() and parks the caller until it comes
final class _AsyncInner<Output, Failure: Error>: Subscriber, Cancellable, @unchecked Sendable {
	typealias Input = Output
	private let lock = _Lock()
	private var subscription: Subscription?
	private var waiting: UnsafeContinuation<Output?, Error>?
	private var wantsDemand = false
	private var ended: Subscribers.Completion<Failure>?
	private var cancelled = false

	func receive(subscription s: Subscription) {
		lock.lock()
		guard subscription == nil, !cancelled else {
			lock.unlock()
			s.cancel()
			return
		}
		subscription = s
		let ask = wantsDemand
		wantsDemand = false
		lock.unlock()
		if ask { s.request(.max(1)) }
	}

	func receive(_ input: Output) -> Subscribers.Demand {
		lock.lock()
		let w = waiting
		waiting = nil
		lock.unlock()
		w?.resume(returning: input)
		return .none
	}

	func receive(completion: Subscribers.Completion<Failure>) {
		lock.lock()
		ended = completion
		subscription = nil
		let w = waiting
		waiting = nil
		lock.unlock()
		guard let w else { return }
		switch completion {
		case .finished: w.resume(returning: nil)
		case .failure(let e): w.resume(throwing: e)
		}
	}

	func cancel() {
		lock.lock()
		cancelled = true
		let s = subscription
		subscription = nil
		let w = waiting
		waiting = nil
		lock.unlock()
		s?.cancel()
		w?.resume(returning: nil)
	}

	func next() async throws -> Output? {
		try await withTaskCancellationHandler {
			try await withUnsafeThrowingContinuation { (c: UnsafeContinuation<Output?, Error>) in
				lock.lock()
				if cancelled {
					lock.unlock()
					c.resume(returning: nil)
					return
				}
				if let e = ended {
					ended = .finished
					lock.unlock()
					switch e {
					case .finished: c.resume(returning: nil)
					case .failure(let err): c.resume(throwing: err)
					}
					return
				}
				waiting = c
				let s = subscription
				if s == nil { wantsDemand = true }
				lock.unlock()
				s?.request(.max(1))
			}
		} onCancel: {
			cancel()
		}
	}
}

public struct AsyncPublisher<P: Publisher>: AsyncSequence where P.Failure == Never {
	public typealias Element = P.Output

	public struct Iterator: AsyncIteratorProtocol {
		public typealias Element = P.Output
		let inner: _AsyncInner<P.Output, Never>

		public mutating func next() async -> P.Output? {
			try! await inner.next()
		}
	}

	let publisher: P

	public init(_ publisher: P) { self.publisher = publisher }

	public func makeAsyncIterator() -> Iterator {
		let inner = _AsyncInner<P.Output, Never>()
		publisher.subscribe(inner)
		return Iterator(inner: inner)
	}
}

public struct AsyncThrowingPublisher<P: Publisher>: AsyncSequence {
	public typealias Element = P.Output

	public struct Iterator: AsyncIteratorProtocol {
		public typealias Element = P.Output
		let inner: _AsyncInner<P.Output, P.Failure>

		public mutating func next() async throws -> P.Output? {
			try await inner.next()
		}
	}

	let publisher: P

	public init(_ publisher: P) { self.publisher = publisher }

	public func makeAsyncIterator() -> Iterator {
		let inner = _AsyncInner<P.Output, P.Failure>()
		publisher.subscribe(inner)
		return Iterator(inner: inner)
	}
}

extension Publisher where Failure == Never {
	public var values: AsyncPublisher<Self> { AsyncPublisher(self) }
}

extension Publisher {
	public var values: AsyncThrowingPublisher<Self> { AsyncThrowingPublisher(self) }
}
