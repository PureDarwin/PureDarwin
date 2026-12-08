// Core.swift - Combine's protocols, demand and completion, identifiers, cancellables and the type-erased subscriber and publisher
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

import Darwin

// a lock the operators keep their state under; nothing calls out while holding it
@usableFromInline
final class _Lock {
	private let p: UnsafeMutablePointer<pthread_mutex_t>
	@usableFromInline init() {
		p = .allocate(capacity: 1)
		p.initialize(to: pthread_mutex_t())
		pthread_mutex_init(p, nil)
	}
	deinit {
		pthread_mutex_destroy(p)
		p.deallocate()
	}
	@usableFromInline func lock() { pthread_mutex_lock(p) }
	@usableFromInline func unlock() { pthread_mutex_unlock(p) }
	@inline(__always) func run<T>(_ body: () throws -> T) rethrows -> T {
		lock()
		defer { unlock() }
		return try body()
	}
}

// a recursive lock, for the subjects whose subscribers may send back into them
final class _RecursiveLock {
	private var m = pthread_mutex_t()
	init() {
		var a = pthread_mutexattr_t()
		pthread_mutexattr_init(&a)
		pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE)
		pthread_mutex_init(&m, &a)
		pthread_mutexattr_destroy(&a)
	}
	deinit { pthread_mutex_destroy(&m) }
	func lock() { pthread_mutex_lock(&m) }
	func unlock() { pthread_mutex_unlock(&m) }
}

public protocol Cancellable {
	func cancel()
}

public protocol Subscription: Cancellable, CustomCombineIdentifierConvertible {
	func request(_ demand: Subscribers.Demand)
}

public protocol Subscriber<Input, Failure>: CustomCombineIdentifierConvertible {
	associatedtype Input
	associatedtype Failure: Error
	func receive(subscription: Subscription)
	func receive(_ input: Input) -> Subscribers.Demand
	func receive(completion: Subscribers.Completion<Failure>)
}

extension Subscriber where Input == Void {
	public func receive() -> Subscribers.Demand { receive(()) }
}

public protocol Publisher<Output, Failure> {
	associatedtype Output
	associatedtype Failure: Error
	func receive<S>(subscriber: S) where S: Subscriber, Failure == S.Failure, Output == S.Input
}

extension Publisher {
	public func subscribe<S>(_ subscriber: S) where S: Subscriber, Failure == S.Failure, Output == S.Input {
		receive(subscriber: subscriber)
	}
}

public protocol Subject<Output, Failure>: AnyObject, Publisher {
	func send(_ value: Output)
	func send(completion: Subscribers.Completion<Failure>)
	func send(subscription: Subscription)
}

extension Subject where Output == Void {
	public func send() { send(()) }
}

extension Publisher {
	public func subscribe<S>(_ subject: S) -> AnyCancellable where S: Subject, Failure == S.Failure, Output == S.Output {
		let sub = _SubjectSubscriber(subject)
		receive(subscriber: sub)
		return AnyCancellable(sub)
	}
}

final class _SubjectSubscriber<S: Subject>: Subscriber, Cancellable {
	typealias Input = S.Output
	typealias Failure = S.Failure
	let lock = _Lock()
	weak var subject: S?
	var upstream: Subscription?
	init(_ s: S) { subject = s }
	func receive(subscription: Subscription) {
		lock.lock()
		guard upstream == nil, let s = subject else { lock.unlock(); subscription.cancel(); return }
		upstream = subscription
		lock.unlock()
		s.send(subscription: self)
	}
	func receive(_ input: Input) -> Subscribers.Demand {
		lock.lock(); let s = subject; lock.unlock()
		s?.send(input)
		return .none
	}
	func receive(completion: Subscribers.Completion<Failure>) {
		lock.lock(); let s = subject; upstream = nil; lock.unlock()
		s?.send(completion: completion)
	}
	func cancel() {
		lock.lock(); let u = upstream; upstream = nil; subject = nil; lock.unlock()
		u?.cancel()
	}
}

extension _SubjectSubscriber: Subscription {
	func request(_ demand: Subscribers.Demand) {
		lock.lock(); let u = upstream; lock.unlock()
		u?.request(demand)
	}
}

public protocol ConnectablePublisher<Output, Failure>: Publisher {
	func connect() -> Cancellable
}

extension ConnectablePublisher {
	public func autoconnect() -> Publishers.Autoconnect<Self> {
		Publishers.Autoconnect(upstream: self)
	}
}

// identifiers

public struct CombineIdentifier: Hashable, CustomStringConvertible {
	private let value: UInt64
	private static let counter = _Counter()
	public init() { value = CombineIdentifier.counter.next() }
	public init(_ obj: AnyObject) { value = UInt64(UInt(bitPattern: ObjectIdentifier(obj).hashValue)) }
	public var description: String { "0x" + String(value, radix: 16) }
}

final class _Counter: @unchecked Sendable {
	private let lock = _Lock()
	private var n: UInt64 = 0
	func next() -> UInt64 { lock.run { n += 1; return n } }
}

public protocol CustomCombineIdentifierConvertible {
	var combineIdentifier: CombineIdentifier { get }
}

extension CustomCombineIdentifierConvertible where Self: AnyObject {
	public var combineIdentifier: CombineIdentifier { CombineIdentifier(self) }
}

// demand and completion

public enum Subscribers {}

public enum Publishers {}

extension Subscribers {
	@frozen
	public struct Demand: Equatable, Comparable, Hashable, Codable, CustomStringConvertible {
		@usableFromInline internal let rawValue: UInt

		@inlinable internal init(rawValue: UInt) {
			self.rawValue = min(UInt(Int.max) + 1, rawValue)
		}

		public static let unlimited = Demand(rawValue: .max)
		public static let none: Demand = .max(0)

		@inlinable public static func max(_ value: Int) -> Demand {
			precondition(value >= 0, "demand cannot be negative")
			return Demand(rawValue: UInt(value))
		}

		public var description: String { self == .unlimited ? "unlimited" : "max(\(rawValue))" }

		@inlinable public static func + (lhs: Demand, rhs: Demand) -> Demand {
			if lhs == .unlimited || rhs == .unlimited { return .unlimited }
			let (r, o) = Int(lhs.rawValue).addingReportingOverflow(Int(rhs.rawValue))
			return o ? .unlimited : .max(r)
		}
		@inlinable public static func += (lhs: inout Demand, rhs: Demand) {
			if lhs == .unlimited { return }
			lhs = lhs + rhs
		}
		@inlinable public static func + (lhs: Demand, rhs: Int) -> Demand {
			if lhs == .unlimited { return .unlimited }
			let (r, o) = Int(lhs.rawValue).addingReportingOverflow(rhs)
			return o ? .unlimited : .max(r)
		}
		@inlinable public static func += (lhs: inout Demand, rhs: Int) { lhs = lhs + rhs }
		@inlinable public static func * (lhs: Demand, rhs: Int) -> Demand {
			if lhs == .unlimited { return .unlimited }
			let (r, o) = Int(lhs.rawValue).multipliedReportingOverflow(by: rhs)
			return o ? .unlimited : .max(r)
		}
		@inlinable public static func *= (lhs: inout Demand, rhs: Int) { lhs = lhs * rhs }
		@inlinable public static func - (lhs: Demand, rhs: Demand) -> Demand {
			switch (lhs, rhs) {
			case (.unlimited, .unlimited): return .none
			case (.unlimited, _): return .unlimited
			case (_, .unlimited): return .none
			default:
				let (r, o) = Int(lhs.rawValue).subtractingReportingOverflow(Int(rhs.rawValue))
				precondition(!o && r >= 0, "demand cannot be negative")
				return .max(r)
			}
		}
		@inlinable public static func -= (lhs: inout Demand, rhs: Demand) { lhs = lhs - rhs }
		@inlinable public static func - (lhs: Demand, rhs: Int) -> Demand {
			if lhs == .unlimited { return .unlimited }
			let (r, o) = Int(lhs.rawValue).subtractingReportingOverflow(rhs)
			precondition(!o && r >= 0, "demand cannot be negative")
				return .max(r)
		}
		@inlinable public static func -= (lhs: inout Demand, rhs: Int) {
			if lhs == .unlimited { return }
			lhs = lhs - rhs
		}
		@inlinable public static func > (lhs: Demand, rhs: Int) -> Bool {
			lhs == .unlimited ? true : Int(lhs.rawValue) > rhs
		}
		@inlinable public static func >= (lhs: Demand, rhs: Int) -> Bool {
			lhs == .unlimited ? true : Int(lhs.rawValue) >= rhs
		}
		@inlinable public static func > (lhs: Int, rhs: Demand) -> Bool {
			rhs == .unlimited ? false : lhs > Int(rhs.rawValue)
		}
		@inlinable public static func >= (lhs: Int, rhs: Demand) -> Bool {
			rhs == .unlimited ? false : lhs >= Int(rhs.rawValue)
		}
		@inlinable public static func < (lhs: Demand, rhs: Int) -> Bool {
			lhs == .unlimited ? false : Int(lhs.rawValue) < rhs
		}
		@inlinable public static func < (lhs: Int, rhs: Demand) -> Bool {
			rhs == .unlimited ? true : lhs < Int(rhs.rawValue)
		}
		@inlinable public static func <= (lhs: Demand, rhs: Int) -> Bool {
			lhs == .unlimited ? false : Int(lhs.rawValue) <= rhs
		}
		@inlinable public static func <= (lhs: Int, rhs: Demand) -> Bool {
			rhs == .unlimited ? true : lhs <= Int(rhs.rawValue)
		}
		@inlinable public static func < (lhs: Demand, rhs: Demand) -> Bool {
			switch (lhs, rhs) {
			case (.unlimited, _): return false
			case (_, .unlimited): return true
			default: return lhs.rawValue < rhs.rawValue
			}
		}
		@inlinable public static func <= (lhs: Demand, rhs: Demand) -> Bool { !(rhs < lhs) }
		@inlinable public static func >= (lhs: Demand, rhs: Demand) -> Bool { !(lhs < rhs) }
		@inlinable public static func > (lhs: Demand, rhs: Demand) -> Bool { rhs < lhs }
		@inlinable public static func == (lhs: Demand, rhs: Int) -> Bool {
			lhs == .unlimited ? false : Int(lhs.rawValue) == rhs
		}
		@inlinable public static func != (lhs: Demand, rhs: Int) -> Bool { !(lhs == rhs) }
		@inlinable public static func == (lhs: Int, rhs: Demand) -> Bool { rhs == lhs }
		@inlinable public static func != (lhs: Int, rhs: Demand) -> Bool { !(rhs == lhs) }
		@inlinable public static func == (lhs: Demand, rhs: Demand) -> Bool { lhs.rawValue == rhs.rawValue }

		@inlinable public var max: Int? { self == .unlimited ? nil : Int(rawValue) }

		public init(from decoder: Decoder) throws {
			try self.init(rawValue: decoder.singleValueContainer().decode(UInt.self))
		}
		public func encode(to encoder: Encoder) throws {
			var c = encoder.singleValueContainer()
			try c.encode(rawValue)
		}
	}

	@frozen
	public enum Completion<Failure: Error> {
		case finished
		case failure(Failure)
	}
}

extension Subscribers.Completion: Equatable where Failure: Equatable {}
extension Subscribers.Completion: Hashable where Failure: Hashable {}
extension Subscribers.Completion: Sendable where Failure: Sendable {}

private enum _CompletionKeys: String, CodingKey { case success, error }

extension Subscribers.Completion: Encodable where Failure: Encodable {
	public func encode(to encoder: Encoder) throws {
		var c = encoder.container(keyedBy: _CompletionKeys.self)
		switch self {
		case .finished: try c.encode(true, forKey: .success)
		case .failure(let e): try c.encode(false, forKey: .success); try c.encode(e, forKey: .error)
		}
	}
}

extension Subscribers.Completion: Decodable where Failure: Decodable {
	public init(from decoder: Decoder) throws {
		let c = try decoder.container(keyedBy: _CompletionKeys.self)
		self = try c.decode(Bool.self, forKey: .success) ? .finished : .failure(c.decode(Failure.self, forKey: .error))
	}
}

extension Subscribers.Completion {
	// the same completion with its error erased or replaced, for the operators
	func eraseError() -> Subscribers.Completion<Error> {
		switch self {
		case .finished: return .finished
		case .failure(let e): return .failure(e)
		}
	}
}

// cancellables

public final class AnyCancellable: Cancellable, Hashable {
	private var _cancel: (() -> Void)?
	private let lock = _Lock()

	public init(_ cancel: @escaping () -> Void) { _cancel = cancel }
	public init<C: Cancellable>(_ canceller: C) { _cancel = canceller.cancel }
	deinit { cancel() }

	public func cancel() {
		lock.lock()
		let c = _cancel
		_cancel = nil
		lock.unlock()
		c?()
	}

	public static func == (lhs: AnyCancellable, rhs: AnyCancellable) -> Bool { lhs === rhs }
	public func hash(into hasher: inout Hasher) { hasher.combine(ObjectIdentifier(self)) }

	public func store<C>(in collection: inout C) where C: RangeReplaceableCollection, C.Element == AnyCancellable {
		collection.append(self)
	}
	public func store(in set: inout Set<AnyCancellable>) {
		set.insert(self)
	}
}

extension Cancellable {
	public func store<C>(in collection: inout C) where C: RangeReplaceableCollection, C.Element == AnyCancellable {
		AnyCancellable(self).store(in: &collection)
	}
	public func store(in set: inout Set<AnyCancellable>) {
		AnyCancellable(self).store(in: &set)
	}
}

public enum Subscriptions {}

extension Subscriptions {
	public static var empty: Subscription { _EmptySubscription.shared }
}

final class _EmptySubscription: Subscription, CustomStringConvertible {
	static let shared = _EmptySubscription()
	func request(_ demand: Subscribers.Demand) {}
	func cancel() {}
	var description: String { "Empty" }
}

// the type-erased subscriber

@usableFromInline
internal class AnySubscriberBase<Input, Failure: Error>: Subscriber {
	@usableFromInline init() {}
	@usableFromInline func receive(subscription: Subscription) { fatalError() }
	@usableFromInline func receive(_ input: Input) -> Subscribers.Demand { fatalError() }
	@usableFromInline func receive(completion: Subscribers.Completion<Failure>) { fatalError() }
}

@usableFromInline
internal final class AnySubscriberBox<Base: Subscriber>: AnySubscriberBase<Base.Input, Base.Failure> {
	@usableFromInline let base: Base
	@usableFromInline init(_ base: Base) { self.base = base }
	@inlinable override func receive(subscription: Subscription) { base.receive(subscription: subscription) }
	@inlinable override func receive(_ input: Base.Input) -> Subscribers.Demand { base.receive(input) }
	@inlinable override func receive(completion: Subscribers.Completion<Base.Failure>) { base.receive(completion: completion) }
}

@usableFromInline
internal final class ClosureBasedAnySubscriber<Input, Failure: Error>: AnySubscriberBase<Input, Failure> {
	@usableFromInline let receiveSubscriptionThunk: (Subscription) -> Void
	@usableFromInline let receiveValueThunk: (Input) -> Subscribers.Demand
	@usableFromInline let receiveCompletionThunk: (Subscribers.Completion<Failure>) -> Void
	@usableFromInline init(_ rcvSubscription: @escaping (Subscription) -> Void, _ rcvValue: @escaping (Input) -> Subscribers.Demand,
	                _ rcvCompletion: @escaping (Subscribers.Completion<Failure>) -> Void) {
		receiveSubscriptionThunk = rcvSubscription
		receiveValueThunk = rcvValue
		receiveCompletionThunk = rcvCompletion
	}
	@inlinable override func receive(subscription: Subscription) { receiveSubscriptionThunk(subscription) }
	@inlinable override func receive(_ input: Input) -> Subscribers.Demand { receiveValueThunk(input) }
	@inlinable override func receive(completion: Subscribers.Completion<Failure>) { receiveCompletionThunk(completion) }
}

@frozen
public struct AnySubscriber<Input, Failure: Error>: Subscriber, CustomStringConvertible, CustomReflectable, CustomPlaygroundDisplayConvertible {
	@usableFromInline internal let box: AnySubscriberBase<Input, Failure>
	@usableFromInline internal let descriptionThunk: () -> String
	@usableFromInline internal let customMirrorThunk: () -> Mirror
	@usableFromInline internal let playgroundDescriptionThunk: () -> Any
	public let combineIdentifier: CombineIdentifier

	public var description: String { descriptionThunk() }
	public var customMirror: Mirror { customMirrorThunk() }
	public var playgroundDescription: Any { playgroundDescriptionThunk() }

	@inlinable public init<S>(_ s: S) where Input == S.Input, Failure == S.Failure, S: Subscriber {
		if let erased = s as? AnySubscriber<Input, Failure> {
			self = erased
			return
		}
		box = AnySubscriberBox(s)
		combineIdentifier = s.combineIdentifier
		descriptionThunk = { (s as? CustomStringConvertible)?.description ?? String(describing: S.self) }
		customMirrorThunk = { (s as? CustomReflectable)?.customMirror ?? Mirror(s, children: [:]) }
		playgroundDescriptionThunk = { (s as? CustomPlaygroundDisplayConvertible)?.playgroundDescription ?? String(describing: S.self) }
	}

	public init<S: Subject>(_ s: S) where Input == S.Output, Failure == S.Failure {
		self.init(receiveSubscription: { s.send(subscription: $0); $0.request(.unlimited) },
		          receiveValue: { s.send($0); return .none },
		          receiveCompletion: { s.send(completion: $0) })
	}

	@inlinable public init(receiveSubscription: ((Subscription) -> Void)? = nil, receiveValue: ((Input) -> Subscribers.Demand)? = nil,
	                       receiveCompletion: ((Subscribers.Completion<Failure>) -> Void)? = nil) {
		box = ClosureBasedAnySubscriber({ receiveSubscription?($0) }, { receiveValue?($0) ?? .none }, { receiveCompletion?($0) })
		combineIdentifier = CombineIdentifier()
		descriptionThunk = { "Anonymous AnySubscriber" }
		customMirrorThunk = { Mirror(reflecting: "Anonymous AnySubscriber") }
		playgroundDescriptionThunk = { "Anonymous AnySubscriber" }
	}

	@inlinable public func receive(subscription: Subscription) { box.receive(subscription: subscription) }
	@inlinable public func receive(_ value: Input) -> Subscribers.Demand { box.receive(value) }
	@inlinable public func receive(completion: Subscribers.Completion<Failure>) { box.receive(completion: completion) }
}

// the type-erased publisher

@usableFromInline
internal class PublisherBoxBase<Output, Failure: Error>: Publisher {
	@usableFromInline init() {}
	@usableFromInline func receive<S>(subscriber: S) where S: Subscriber, Failure == S.Failure, Output == S.Input { fatalError() }
}

@usableFromInline
internal final class PublisherBox<Base: Publisher>: PublisherBoxBase<Base.Output, Base.Failure> {
	@usableFromInline let base: Base
	@usableFromInline init(_ base: Base) { self.base = base }
	@inlinable override func receive<S>(subscriber: S) where S: Subscriber, Base.Failure == S.Failure, Base.Output == S.Input {
		base.receive(subscriber: subscriber)
	}
}

@frozen
public struct AnyPublisher<Output, Failure: Error>: CustomStringConvertible, CustomPlaygroundDisplayConvertible {
	@usableFromInline internal let box: PublisherBoxBase<Output, Failure>

	public var description: String { "AnyPublisher" }
	public var playgroundDescription: Any { description }

	@inlinable public init<P>(_ publisher: P) where Output == P.Output, Failure == P.Failure, P: Publisher {
		if let erased = publisher as? AnyPublisher<Output, Failure> {
			box = erased.box
		} else {
			box = PublisherBox(publisher)
		}
	}
}

extension AnyPublisher: Publisher {
	@inlinable public func receive<S>(subscriber: S) where Output == S.Input, Failure == S.Failure, S: Subscriber {
		box.receive(subscriber: subscriber)
	}
}

extension Publisher {
	@inlinable public func eraseToAnyPublisher() -> AnyPublisher<Output, Failure> {
		AnyPublisher(self)
	}
}

// encoders and decoders the encode and decode operators take

public protocol TopLevelEncoder {
	associatedtype Output
	func encode<T>(_ value: T) throws -> Output where T: Encodable
}

public protocol TopLevelDecoder {
	associatedtype Input
	func decode<T>(_ type: T.Type, from: Input) throws -> T where T: Decodable
}
