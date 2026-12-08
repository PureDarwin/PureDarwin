// Plumbing.swift - the subscriptions the operators are built from: a relay for one upstream, a demand-keeping outlet and an upstream tap
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// what a relay does with one upstream value
enum _Step<Value, Failure: Error> {
	case emit(Value)
	case skip
	// send the value, then finish and cancel upstream
	case emitAndFinish(Value)
	case finish
	case fail(Failure)
}

// sits between one upstream and one downstream, demand passes straight through, a skipped value asks upstream for one more
final class _Relay<Downstream: Subscriber, UpstreamOutput, UpstreamFailure: Error>: Subscriber, Subscription, CustomStringConvertible,
	CustomReflectable, CustomPlaygroundDisplayConvertible
{
	typealias Input = UpstreamOutput
	typealias Failure = UpstreamFailure

	private let lock = _Lock()
	private let name: String
	private var downstream: Downstream?
	private var upstream: Subscription?
	private var done = false
	private let onValue: (UpstreamOutput) -> _Step<Downstream.Input, Downstream.Failure>
	private let onCompletion: (Subscribers.Completion<UpstreamFailure>) -> Subscribers.Completion<Downstream.Failure>

	init(_ name: String, _ downstream: Downstream, value: @escaping (UpstreamOutput) -> _Step<Downstream.Input, Downstream.Failure>,
	     completion: @escaping (Subscribers.Completion<UpstreamFailure>) -> Subscribers.Completion<Downstream.Failure>) {
		self.name = name
		self.downstream = downstream
		onValue = value
		onCompletion = completion
	}

	var description: String { name }
	var customMirror: Mirror { Mirror(self, children: [:]) }
	var playgroundDescription: Any { description }

	func receive(subscription: Subscription) {
		lock.lock()
		guard upstream == nil, !done, let d = downstream else {
			lock.unlock()
			subscription.cancel()
			return
		}
		upstream = subscription
		lock.unlock()
		d.receive(subscription: self)
	}

	func receive(_ input: UpstreamOutput) -> Subscribers.Demand {
		lock.lock()
		guard !done, let d = downstream else {
			lock.unlock()
			return .none
		}
		lock.unlock()
		switch onValue(input) {
		case .emit(let v):
			return d.receive(v)
		case .skip:
			return .max(1)
		case .emitAndFinish(let v):
			guard end() else { return .none }
			_ = d.receive(v)
			d.receive(completion: .finished)
		case .finish:
			guard end() else { return .none }
			d.receive(completion: .finished)
		case .fail(let e):
			guard end() else { return .none }
			d.receive(completion: .failure(e))
		}
		return .none
	}

	func receive(completion: Subscribers.Completion<UpstreamFailure>) {
		lock.lock()
		guard !done, let d = downstream else {
			lock.unlock()
			return
		}
		done = true
		downstream = nil
		upstream = nil
		lock.unlock()
		d.receive(completion: onCompletion(completion))
	}

	func request(_ demand: Subscribers.Demand) {
		lock.lock()
		let u = upstream
		lock.unlock()
		u?.request(demand)
	}

	func cancel() {
		lock.lock()
		done = true
		let u = upstream
		upstream = nil
		downstream = nil
		lock.unlock()
		u?.cancel()
	}

	// finishes early: false if something else got there first
	private func end() -> Bool {
		lock.lock()
		if done {
			lock.unlock()
			return false
		}
		done = true
		let u = upstream
		upstream = nil
		downstream = nil
		lock.unlock()
		u?.cancel()
		return true
	}
}

// the downstream side of the operators with several upstreams or their own timing: values queue until demanded
final class _Outlet<Downstream: Subscriber>: Subscription, CustomStringConvertible, CustomReflectable, CustomPlaygroundDisplayConvertible {
	private let lock = _Lock()
	private let name: String
	private var downstream: Downstream?
	private var demand = Subscribers.Demand.none
	private var queue: [Downstream.Input] = []
	private var head = 0
	private var pending: Subscribers.Completion<Downstream.Failure>?
	private var delivering = false
	private var closed = false
	private var cancelHandler: (() -> Void)?
	private var demandHandler: ((Subscribers.Demand) -> Void)?

	init(_ name: String, _ downstream: Downstream) {
		self.name = name
		self.downstream = downstream
	}

	var description: String { name }
	var customMirror: Mirror { Mirror(self, children: [:]) }
	var playgroundDescription: Any { description }

	// what to cancel upstream, and who to tell about new demand
	func onCancel(_ body: @escaping () -> Void) {
		lock.lock()
		if closed {
			lock.unlock()
			body()
			return
		}
		cancelHandler = body
		lock.unlock()
	}
	func onDemand(_ body: @escaping (Subscribers.Demand) -> Void) {
		lock.lock()
		demandHandler = body
		lock.unlock()
	}

	func start() {
		lock.lock()
		let d = downstream
		lock.unlock()
		d?.receive(subscription: self)
	}

	var isClosed: Bool { lock.run { closed } }
	var queuedCount: Int { lock.run { queue.count - head } }
	var currentDemand: Subscribers.Demand { lock.run { demand } }

	func push(_ value: Downstream.Input) {
		lock.lock()
		guard !closed, pending == nil else {
			lock.unlock()
			return
		}
		queue.append(value)
		lock.unlock()
		drain()
	}

	// a failure overtakes queued values, finished waits behind them
	func finish(_ completion: Subscribers.Completion<Downstream.Failure>) {
		lock.lock()
		guard !closed, pending == nil else {
			lock.unlock()
			return
		}
		if case .failure = completion {
			queue.removeAll()
			head = 0
		}
		pending = completion
		let c = cancelHandler
		cancelHandler = nil
		lock.unlock()
		c?()
		drain()
	}

	func request(_ d: Subscribers.Demand) {
		lock.lock()
		if closed {
			lock.unlock()
			return
		}
		demand += d
		let h = demandHandler
		lock.unlock()
		h?(d)
		drain()
	}

	func cancel() {
		lock.lock()
		closed = true
		queue.removeAll()
		head = 0
		downstream = nil
		pending = nil
		let c = cancelHandler
		cancelHandler = nil
		demandHandler = nil
		lock.unlock()
		c?()
	}

	private func drain() {
		lock.lock()
		if delivering {
			lock.unlock()
			return
		}
		delivering = true
		while !closed, let d = downstream {
			if head < queue.count, demand > 0 {
				let v = queue[head]
				head += 1
				if head == queue.count {
					queue.removeAll(keepingCapacity: true)
					head = 0
				} else if head > 64, head * 2 > queue.count {
					queue.removeFirst(head)
					head = 0
				}
				if demand != .unlimited { demand -= 1 }
				lock.unlock()
				let more = d.receive(v)
				lock.lock()
				if more > 0 { demand += more }
				continue
			}
			if head >= queue.count, let c = pending {
				closed = true
				pending = nil
				downstream = nil
				demandHandler = nil
				delivering = false
				lock.unlock()
				d.receive(completion: c)
				return
			}
			break
		}
		delivering = false
		lock.unlock()
	}
}

// subscribes to an upstream for an operator, with closures for what arrives
final class _Tap<Input, Failure: Error>: Subscriber, Cancellable, CustomStringConvertible {
	private let lock = _Lock()
	private var subscription: Subscription?
	private var cancelled = false
	private let initial: Subscribers.Demand
	private let onValue: (Input) -> Subscribers.Demand
	private let onCompletion: (Subscribers.Completion<Failure>) -> Void

	init(demand: Subscribers.Demand = .unlimited, value: @escaping (Input) -> Subscribers.Demand,
	     completion: @escaping (Subscribers.Completion<Failure>) -> Void) {
		initial = demand
		onValue = value
		onCompletion = completion
	}

	var description: String { "Tap" }

	func receive(subscription s: Subscription) {
		lock.lock()
		guard subscription == nil, !cancelled else {
			lock.unlock()
			s.cancel()
			return
		}
		subscription = s
		lock.unlock()
		if initial > 0 { s.request(initial) }
	}

	func receive(_ input: Input) -> Subscribers.Demand {
		lock.lock()
		let c = cancelled
		lock.unlock()
		return c ? .none : onValue(input)
	}

	func receive(completion: Subscribers.Completion<Failure>) {
		lock.lock()
		let c = cancelled
		cancelled = true
		subscription = nil
		lock.unlock()
		if !c { onCompletion(completion) }
	}

	func request(_ d: Subscribers.Demand) {
		lock.lock()
		let s = subscription
		lock.unlock()
		s?.request(d)
	}

	func cancel() {
		lock.lock()
		cancelled = true
		let s = subscription
		subscription = nil
		lock.unlock()
		s?.cancel()
	}
}

// a value boxed so closures can share it
final class _Box<T> {
	var value: T
	init(_ v: T) { value = v }
}

extension Subscribers.Completion {
	func mapFailure<E: Error>(_ f: (Failure) -> E) -> Subscribers.Completion<E> {
		switch self {
		case .finished: return .finished
		case .failure(let e): return .failure(f(e))
		}
	}
}

extension Subscribers.Completion where Failure == Never {
	func promote<E: Error>(to: E.Type = E.self) -> Subscribers.Completion<E> { .finished }
}

func _forward<F: Error>(_ c: Subscribers.Completion<F>) -> Subscribers.Completion<F> { c }
func _eraseFailure<F: Error>(_ c: Subscribers.Completion<F>) -> Subscribers.Completion<Error> { c.mapFailure { $0 as Error } }
