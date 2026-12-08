// Observable.swift - ObservableObject, its publisher and the Published property wrapper
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

import ObjectiveC

public final class ObservableObjectPublisher: Publisher {
	public typealias Output = Void
	public typealias Failure = Never

	let core = _SubjectCore<Void, Never>("ObservableObjectPublisher")

	public init() {}

	public func receive<S>(subscriber: S) where S: Subscriber, S.Failure == Never, S.Input == () {
		core.attach(subscriber) { nil }
	}

	public func send() { core.send(()) }
}

public protocol ObservableObject: AnyObject {
	associatedtype ObjectWillChangePublisher: Publisher = ObservableObjectPublisher where ObjectWillChangePublisher.Failure == Never
	var objectWillChange: ObjectWillChangePublisher { get }
}

// the publisher the default objectWillChange hands out lives on the object, and Published finds it there
private var _willChangeKey: UInt8 = 0
private let _willChangeLock = _Lock()

func _existingWillChange(_ object: AnyObject) -> ObservableObjectPublisher? {
	objc_getAssociatedObject(object, &_willChangeKey) as? ObservableObjectPublisher
}

extension ObservableObject where ObjectWillChangePublisher == ObservableObjectPublisher {
	public var objectWillChange: ObservableObjectPublisher {
		_willChangeLock.lock()
		defer { _willChangeLock.unlock() }
		if let p = _existingWillChange(self) { return p }
		let p = ObservableObjectPublisher()
		objc_setAssociatedObject(self, &_willChangeKey, p, .OBJC_ASSOCIATION_RETAIN)
		return p
	}
}

// keeps the value of a Published and tells its subscribers, it sends before the property changes
final class _PublishedSubject<Output>: Subject {
	typealias Failure = Never
	let core = _SubjectCore<Output, Never>("PublishedSubject")
	private var current: Output

	init(_ v: Output) { current = v }

	var value: Output {
		get { core.lock.run { current } }
		set { send(newValue) }
	}

	func send(subscription: Subscription) { core.send(subscription: subscription) }
	func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, S.Failure == Never {
		core.attach(subscriber) { current }
	}
	func send(_ input: Output) {
		core.send(input)
		core.lock.lock()
		current = input
		core.lock.unlock()
	}
	func send(completion: Subscribers.Completion<Never>) { core.send(completion: completion) }
}

@propertyWrapper
public struct Published<Value> {
	enum Storage {
		case value(Value)
		case publisher(Publisher)
	}

	var storage: Storage

	public init(wrappedValue: Value) { storage = .value(wrappedValue) }
	public init(initialValue: Value) { storage = .value(initialValue) }

	@available(*, unavailable, message: "@Published is only available on properties of classes")
	public var wrappedValue: Value {
		get { fatalError() }
		set { fatalError() }
	}

	public struct Publisher: Combine.Publisher {
		public typealias Output = Value
		public typealias Failure = Never
		let subject: _PublishedSubject<Value>

		init(_ v: Value) { subject = _PublishedSubject(v) }

		public func receive<S>(subscriber: S) where Value == S.Input, S: Subscriber, S.Failure == Never {
			subject.subscribe(subscriber)
		}
	}

	public var projectedValue: Published<Value>.Publisher {
		mutating get {
			switch storage {
			case .publisher(let p):
				return p
			case .value(let v):
				let p = Publisher(v)
				storage = .publisher(p)
				return p
			}
		}
		set {
			storage = .publisher(newValue)
		}
	}

	public static subscript<EnclosingSelf: AnyObject>(
		_enclosingInstance object: EnclosingSelf,
		wrapped wrappedKeyPath: ReferenceWritableKeyPath<EnclosingSelf, Value>,
		storage storageKeyPath: ReferenceWritableKeyPath<EnclosingSelf, Published<Value>>
	) -> Value {
		get {
			switch object[keyPath: storageKeyPath].storage {
			case .value(let v): return v
			case .publisher(let p): return p.subject.value
			}
		}
		set {
			_existingWillChange(object)?.send()
			switch object[keyPath: storageKeyPath].storage {
			case .value:
				object[keyPath: storageKeyPath].storage = .value(newValue)
			case .publisher(let p):
				p.subject.send(newValue)
			}
		}
	}
}

extension Publisher where Failure == Never {
	// the subscription lives as long as the Published it feeds
	public func assign(to published: inout Published<Output>.Publisher) {
		let target = published.subject
		subscribe(_AssignToPublished(target))
	}
}

final class _AssignToPublished<Input>: Subscriber, Cancellable {
	typealias Failure = Never
	private weak var target: _PublishedSubject<Input>?
	private var subscription: Subscription?
	private let lock = _Lock()

	init(_ t: _PublishedSubject<Input>) { target = t }

	func receive(subscription s: Subscription) {
		lock.lock()
		guard subscription == nil else {
			lock.unlock()
			s.cancel()
			return
		}
		subscription = s
		lock.unlock()
		s.request(.unlimited)
	}
	func receive(_ input: Input) -> Subscribers.Demand {
		guard let t = target else {
			cancel()
			return .none
		}
		t.send(input)
		return .none
	}
	func receive(completion: Subscribers.Completion<Never>) {
		lock.lock()
		subscription = nil
		lock.unlock()
	}
	func cancel() {
		lock.lock()
		let s = subscription
		subscription = nil
		lock.unlock()
		s?.cancel()
	}
}
