// Timing.swift - the operators that run on a scheduler or keep a buffer: receive(on:), subscribe(on:), debounce, throttle, delay, timeout,
// measureInterval, collect by time and buffer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// receive(on:): the subscription arrives at once, values and the completion go through the scheduler
final class _ReceiveOn<Context: Scheduler, Downstream: Subscriber>: Subscriber, Subscription, CustomStringConvertible {
	typealias Input = Downstream.Input
	typealias Failure = Downstream.Failure
	private let lock = _Lock()
	private var downstream: Downstream?
	private var upstream: Subscription?
	private let scheduler: Context
	private let options: Context.SchedulerOptions?

	init(_ d: Downstream, _ s: Context, _ o: Context.SchedulerOptions?) {
		downstream = d
		scheduler = s
		options = o
	}

	var description: String { "ReceiveOn" }

	func receive(subscription: Subscription) {
		lock.lock()
		guard upstream == nil, let d = downstream else {
			lock.unlock()
			subscription.cancel()
			return
		}
		upstream = subscription
		lock.unlock()
		d.receive(subscription: self)
	}
	func receive(_ input: Input) -> Subscribers.Demand {
		scheduler.schedule(options: options) { [self] in
			lock.lock()
			let d = downstream, u = upstream
			lock.unlock()
			guard let d else { return }
			let more = d.receive(input)
			if more > 0 { u?.request(more) }
		}
		return .none
	}
	func receive(completion: Subscribers.Completion<Failure>) {
		scheduler.schedule(options: options) { [self] in
			lock.lock()
			let d = downstream
			downstream = nil
			upstream = nil
			lock.unlock()
			d?.receive(completion: completion)
		}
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
	}
}

// subscribe(on:): the upstream sees subscribe, request and cancel on the scheduler
final class _SubscribeOn<Context: Scheduler, Downstream: Subscriber>: Subscriber, Subscription, CustomStringConvertible {
	typealias Input = Downstream.Input
	typealias Failure = Downstream.Failure
	private let lock = _Lock()
	private var downstream: Downstream?
	private var upstream: Subscription?
	private let scheduler: Context
	private let options: Context.SchedulerOptions?

	init(_ d: Downstream, _ s: Context, _ o: Context.SchedulerOptions?) {
		downstream = d
		scheduler = s
		options = o
	}

	var description: String { "SubscribeOn" }

	func receive(subscription: Subscription) {
		lock.lock()
		guard upstream == nil, let d = downstream else {
			lock.unlock()
			subscription.cancel()
			return
		}
		upstream = subscription
		lock.unlock()
		d.receive(subscription: self)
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
	}
	func request(_ demand: Subscribers.Demand) {
		lock.lock()
		let u = upstream
		lock.unlock()
		scheduler.schedule(options: options) { u?.request(demand) }
	}
	func cancel() {
		lock.lock()
		let u = upstream
		upstream = nil
		downstream = nil
		lock.unlock()
		scheduler.schedule(options: options) { u?.cancel() }
	}
}

extension Publishers {
	public struct ReceiveOn<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let scheduler: Context
		public let options: Context.SchedulerOptions?

		public init(upstream: Upstream, scheduler: Context, options: Context.SchedulerOptions?) {
			self.upstream = upstream
			self.scheduler = scheduler
			self.options = options
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			upstream.subscribe(_ReceiveOn(subscriber, scheduler, options))
		}
	}

	public struct SubscribeOn<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let scheduler: Context
		public let options: Context.SchedulerOptions?

		public init(upstream: Upstream, scheduler: Context, options: Context.SchedulerOptions?) {
			self.upstream = upstream
			self.scheduler = scheduler
			self.options = options
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let inner = _SubscribeOn(subscriber, scheduler, options)
			let up = upstream
			scheduler.schedule(options: options) { up.subscribe(inner) }
		}
	}

	public struct Debounce<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let dueTime: Context.SchedulerTimeType.Stride
		public let scheduler: Context
		public let options: Context.SchedulerOptions?

		public init(upstream: Upstream, dueTime: Context.SchedulerTimeType.Stride, scheduler: Context, options: Context.SchedulerOptions?) {
			self.upstream = upstream
			self.dueTime = dueTime
			self.scheduler = scheduler
			self.options = options
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let out = _Outlet("Debounce", subscriber)
			let lock = _Lock()
			var generation = 0
			let sch = scheduler, due = dueTime, opts = options
			let tap = _Tap<Output, Failure>(value: { v in
				lock.lock()
				generation += 1
				let g = generation
				lock.unlock()
				sch.schedule(after: sch.now.advanced(by: due), tolerance: sch.minimumTolerance, options: opts) {
					lock.lock()
					let live = g == generation
					lock.unlock()
					if live { out.push(v) }
				}
				return .none
			}, completion: { c in
				lock.lock()
				generation += 1
				lock.unlock()
				sch.schedule(options: opts) { out.finish(c) }
			})
			out.onCancel { tap.cancel() }
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct Throttle<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let interval: Context.SchedulerTimeType.Stride
		public let scheduler: Context
		public let latest: Bool

		public init(upstream: Upstream, interval: Context.SchedulerTimeType.Stride, scheduler: Context, latest: Bool) {
			self.upstream = upstream
			self.interval = interval
			self.scheduler = scheduler
			self.latest = latest
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let out = _Outlet("Throttle", subscriber)
			let lock = _Lock()
			let sch = scheduler, step = interval, keepLatest = latest
			var lastSent: Context.SchedulerTimeType?
			var pending: Output?
			var timer = false
			func flush() {
				lock.lock()
				let v = pending
				pending = nil
				timer = false
				if v != nil { lastSent = sch.now }
				lock.unlock()
				if let v { out.push(v) }
			}
			let tap = _Tap<Output, Failure>(value: { v in
				let now = sch.now
				lock.lock()
				if !timer, lastSent.map({ $0.distance(to: now) >= step }) ?? true {
					lastSent = now
					lock.unlock()
					sch.schedule { out.push(v) }
					return .none
				}
				if keepLatest || pending == nil { pending = v }
				let arm = !timer
				timer = true
				let at = (lastSent ?? now).advanced(by: step)
				lock.unlock()
				if arm { sch.schedule(after: at) { flush() } }
				return .none
			}, completion: { c in
				sch.schedule {
					if case .finished = c { flush() }
					out.finish(c)
				}
			})
			out.onCancel { tap.cancel() }
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct Delay<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let interval: Context.SchedulerTimeType.Stride
		public let tolerance: Context.SchedulerTimeType.Stride
		public let scheduler: Context
		public let options: Context.SchedulerOptions?

		public init(upstream: Upstream, interval: Context.SchedulerTimeType.Stride, tolerance: Context.SchedulerTimeType.Stride,
		            scheduler: Context, options: Context.SchedulerOptions? = nil) {
			self.upstream = upstream
			self.interval = interval
			self.tolerance = tolerance
			self.scheduler = scheduler
			self.options = options
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let out = _Outlet("Delay", subscriber)
			let sch = scheduler, step = interval, tol = tolerance, opts = options
			let tap = _Tap<Output, Failure>(value: { v in
				sch.schedule(after: sch.now.advanced(by: step), tolerance: tol, options: opts) { out.push(v) }
				return .none
			}, completion: { c in
				sch.schedule(after: sch.now.advanced(by: step), tolerance: tol, options: opts) { out.finish(c) }
			})
			out.onCancel { tap.cancel() }
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct Timeout<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let interval: Context.SchedulerTimeType.Stride
		public let scheduler: Context
		public let options: Context.SchedulerOptions?
		public let customError: (() -> Upstream.Failure)?

		public init(upstream: Upstream, interval: Context.SchedulerTimeType.Stride, scheduler: Context, options: Context.SchedulerOptions?,
		            customError: (() -> Publishers.Timeout<Upstream, Context>.Failure)?) {
			self.upstream = upstream
			self.interval = interval
			self.scheduler = scheduler
			self.options = options
			self.customError = customError
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let out = _Outlet("Timeout", subscriber)
			let lock = _Lock()
			var generation = 0
			let sch = scheduler, step = interval, opts = options, err = customError
			func arm() {
				lock.lock()
				generation += 1
				let g = generation
				lock.unlock()
				sch.schedule(after: sch.now.advanced(by: step), tolerance: sch.minimumTolerance, options: opts) {
					lock.lock()
					let live = g == generation
					lock.unlock()
					if live { out.finish(err.map { .failure($0()) } ?? .finished) }
				}
			}
			let tap = _Tap<Output, Failure>(value: { v in
				arm()
				sch.schedule(options: opts) { out.push(v) }
				return .none
			}, completion: { c in
				lock.lock()
				generation += 1
				lock.unlock()
				sch.schedule(options: opts) { out.finish(c) }
			})
			out.onCancel { tap.cancel() }
			out.start()
			arm()
			upstream.subscribe(tap)
		}
	}

	public struct MeasureInterval<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = Context.SchedulerTimeType.Stride
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let scheduler: Context

		public init(upstream: Upstream, scheduler: Context) {
			self.upstream = upstream
			self.scheduler = scheduler
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == Context.SchedulerTimeType.Stride {
			let sch = scheduler
			var last = sch.now
			upstream.subscribe(_Relay("MeasureInterval", subscriber, value: { _ in
				let now = sch.now
				defer { last = now }
				return .emit(last.distance(to: now))
			}, completion: _forward))
		}
	}

	public enum TimeGroupingStrategy<Context: Scheduler> {
		case byTime(Context, Context.SchedulerTimeType.Stride)
		case byTimeOrCount(Context, Context.SchedulerTimeType.Stride, Int)
	}

	public struct CollectByTime<Upstream: Publisher, Context: Scheduler>: Publisher {
		public typealias Output = [Upstream.Output]
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let strategy: Publishers.TimeGroupingStrategy<Context>
		public let options: Context.SchedulerOptions?

		public init(upstream: Upstream, strategy: Publishers.TimeGroupingStrategy<Context>, options: Context.SchedulerOptions?) {
			self.upstream = upstream
			self.strategy = strategy
			self.options = options
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == [Upstream.Output] {
			let sch: Context, step: Context.SchedulerTimeType.Stride, limit: Int
			switch strategy {
			case .byTime(let c, let s):
				(sch, step, limit) = (c, s, Int.max)
			case .byTimeOrCount(let c, let s, let n):
				(sch, step, limit) = (c, s, Swift.max(1, n))
			}
			let opts = options
			let out = _Outlet("CollectByTime", subscriber)
			let lock = _Lock()
			var batch: [Upstream.Output] = []
			func flush() {
				lock.lock()
				let b = batch
				batch = []
				lock.unlock()
				if !b.isEmpty { out.push(b) }
			}
			let timer = sch.schedule(after: sch.now.advanced(by: step), interval: step, tolerance: sch.minimumTolerance, options: opts) { flush() }
			let tap = _Tap<Upstream.Output, Failure>(value: { v in
				lock.lock()
				batch.append(v)
				let full = batch.count >= limit
				lock.unlock()
				if full { sch.schedule(options: opts) { flush() } }
				return .none
			}, completion: { c in
				sch.schedule(options: opts) {
					timer.cancel()
					if case .finished = c { flush() }
					out.finish(c)
				}
			})
			out.onCancel {
				timer.cancel()
				tap.cancel()
			}
			out.start()
			upstream.subscribe(tap)
		}
	}

	public enum PrefetchStrategy: Equatable, Hashable {
		case keepFull
		case byRequest
	}

	public enum BufferingStrategy<Failure: Error> {
		case dropNewest
		case dropOldest
		case customError(() -> Failure)
	}

	public struct Buffer<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let size: Int
		public let prefetch: Publishers.PrefetchStrategy
		public let whenFull: Publishers.BufferingStrategy<Upstream.Failure>

		public init(upstream: Upstream, size: Int, prefetch: Publishers.PrefetchStrategy, whenFull: Publishers.BufferingStrategy<Failure>) {
			self.upstream = upstream
			self.size = size
			self.prefetch = prefetch
			self.whenFull = whenFull
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			upstream.subscribe(_Buffer(subscriber, size: Swift.max(0, size), prefetch: prefetch, whenFull: whenFull))
		}
	}
}

final class _Buffer<Downstream: Subscriber>: Subscriber, Subscription, CustomStringConvertible {
	typealias Input = Downstream.Input
	typealias Failure = Downstream.Failure
	private let lock = _Lock()
	private var downstream: Downstream?
	private var upstream: Subscription?
	private var queue: [Input] = []
	private var demand = Subscribers.Demand.none
	private var pending: Subscribers.Completion<Failure>?
	private var draining = false
	private let size: Int
	private let prefetch: Publishers.PrefetchStrategy
	private let whenFull: Publishers.BufferingStrategy<Failure>

	init(_ d: Downstream, size: Int, prefetch: Publishers.PrefetchStrategy, whenFull: Publishers.BufferingStrategy<Failure>) {
		downstream = d
		self.size = size
		self.prefetch = prefetch
		self.whenFull = whenFull
	}

	var description: String { "Buffer" }

	func receive(subscription: Subscription) {
		lock.lock()
		guard upstream == nil, let d = downstream else {
			lock.unlock()
			subscription.cancel()
			return
		}
		upstream = subscription
		lock.unlock()
		d.receive(subscription: self)
		if prefetch == .keepFull { subscription.request(size > 0 ? .max(size) : .unlimited) }
	}

	func receive(_ input: Input) -> Subscribers.Demand {
		lock.lock()
		guard downstream != nil, pending == nil else {
			lock.unlock()
			return .none
		}
		if queue.count >= size, size > 0 {
			switch whenFull {
			case .dropNewest:
				lock.unlock()
				return .none
			case .dropOldest:
				queue.removeFirst()
				queue.append(input)
			case .customError(let make):
				lock.unlock()
				let u = upstream
				u?.cancel()
				finish(.failure(make()))
				return .none
			}
		} else {
			queue.append(input)
		}
		lock.unlock()
		drain()
		return .none
	}

	func receive(completion: Subscribers.Completion<Failure>) { finish(completion) }

	private func finish(_ c: Subscribers.Completion<Failure>) {
		lock.lock()
		guard pending == nil else {
			lock.unlock()
			return
		}
		if case .failure = c { queue.removeAll() }
		pending = c
		upstream = nil
		lock.unlock()
		drain()
	}

	func request(_ d: Subscribers.Demand) {
		lock.lock()
		demand += d
		let u = upstream
		lock.unlock()
		if prefetch == .byRequest { u?.request(d) }
		drain()
	}

	func cancel() {
		lock.lock()
		let u = upstream
		upstream = nil
		downstream = nil
		queue.removeAll()
		lock.unlock()
		u?.cancel()
	}

	private func drain() {
		lock.lock()
		if draining {
			lock.unlock()
			return
		}
		draining = true
		while let d = downstream {
			if !queue.isEmpty, demand > 0 {
				let v = queue.removeFirst()
				if demand != .unlimited { demand -= 1 }
				let u = upstream
				lock.unlock()
				let more = d.receive(v)
				if prefetch == .keepFull { u?.request(.max(1)) }
				lock.lock()
				demand += more
				continue
			}
			if queue.isEmpty, let c = pending {
				downstream = nil
				draining = false
				lock.unlock()
				d.receive(completion: c)
				return
			}
			break
		}
		draining = false
		lock.unlock()
	}
}

extension Publisher {
	public func receive<S: Scheduler>(on scheduler: S, options: S.SchedulerOptions? = nil) -> Publishers.ReceiveOn<Self, S> {
		.init(upstream: self, scheduler: scheduler, options: options)
	}
	public func subscribe<S: Scheduler>(on scheduler: S, options: S.SchedulerOptions? = nil) -> Publishers.SubscribeOn<Self, S> {
		.init(upstream: self, scheduler: scheduler, options: options)
	}
	public func debounce<S: Scheduler>(for dueTime: S.SchedulerTimeType.Stride, scheduler: S,
	                                   options: S.SchedulerOptions? = nil) -> Publishers.Debounce<Self, S> {
		.init(upstream: self, dueTime: dueTime, scheduler: scheduler, options: options)
	}
	public func throttle<S: Scheduler>(for interval: S.SchedulerTimeType.Stride, scheduler: S, latest: Bool) -> Publishers.Throttle<Self, S> {
		.init(upstream: self, interval: interval, scheduler: scheduler, latest: latest)
	}
	public func delay<S: Scheduler>(for interval: S.SchedulerTimeType.Stride, tolerance: S.SchedulerTimeType.Stride? = nil, scheduler: S,
	                                options: S.SchedulerOptions? = nil) -> Publishers.Delay<Self, S> {
		.init(upstream: self, interval: interval, tolerance: tolerance ?? scheduler.minimumTolerance, scheduler: scheduler, options: options)
	}
	public func timeout<S: Scheduler>(_ interval: S.SchedulerTimeType.Stride, scheduler: S, options: S.SchedulerOptions? = nil,
	                                  customError: (() -> Failure)? = nil) -> Publishers.Timeout<Self, S> {
		.init(upstream: self, interval: interval, scheduler: scheduler, options: options, customError: customError)
	}
	public func measureInterval<S: Scheduler>(using scheduler: S, options: S.SchedulerOptions? = nil) -> Publishers.MeasureInterval<Self, S> {
		.init(upstream: self, scheduler: scheduler)
	}
	public func collect<S: Scheduler>(_ strategy: Publishers.TimeGroupingStrategy<S>,
	                                  options: S.SchedulerOptions? = nil) -> Publishers.CollectByTime<Self, S> {
		.init(upstream: self, strategy: strategy, options: options)
	}
	public func buffer(size: Int, prefetch: Publishers.PrefetchStrategy,
	                   whenFull: Publishers.BufferingStrategy<Failure>) -> Publishers.Buffer<Self> {
		.init(upstream: self, size: size, prefetch: prefetch, whenFull: whenFull)
	}
}
