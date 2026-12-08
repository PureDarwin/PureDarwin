// Scheduler.swift - the scheduler protocols and the immediate scheduler
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

public protocol SchedulerTimeIntervalConvertible {
	static func seconds(_ s: Int) -> Self
	static func seconds(_ s: Double) -> Self
	static func milliseconds(_ ms: Int) -> Self
	static func microseconds(_ us: Int) -> Self
	static func nanoseconds(_ ns: Int) -> Self
}

public protocol Scheduler<SchedulerTimeType> {
	associatedtype SchedulerTimeType: Strideable where SchedulerTimeType.Stride: SchedulerTimeIntervalConvertible
	associatedtype SchedulerOptions
	var now: SchedulerTimeType { get }
	var minimumTolerance: SchedulerTimeType.Stride { get }
	func schedule(options: SchedulerOptions?, _ action: @escaping () -> Void)
	func schedule(after date: SchedulerTimeType, tolerance: SchedulerTimeType.Stride, options: SchedulerOptions?, _ action: @escaping () -> Void)
	func schedule(after date: SchedulerTimeType, interval: SchedulerTimeType.Stride, tolerance: SchedulerTimeType.Stride,
	              options: SchedulerOptions?, _ action: @escaping () -> Void) -> Cancellable
}

extension Scheduler {
	public func schedule(after date: SchedulerTimeType, _ action: @escaping () -> Void) {
		schedule(after: date, tolerance: minimumTolerance, action)
	}
	public func schedule(_ action: @escaping () -> Void) {
		schedule(options: nil, action)
	}
	public func schedule(after date: SchedulerTimeType, tolerance: SchedulerTimeType.Stride, _ action: @escaping () -> Void) {
		schedule(after: date, tolerance: tolerance, options: nil, action)
	}
	public func schedule(after date: SchedulerTimeType, interval: SchedulerTimeType.Stride, tolerance: SchedulerTimeType.Stride,
	                     _ action: @escaping () -> Void) -> Cancellable {
		schedule(after: date, interval: interval, tolerance: tolerance, options: nil, action)
	}
	public func schedule(after date: SchedulerTimeType, interval: SchedulerTimeType.Stride, _ action: @escaping () -> Void) -> Cancellable {
		schedule(after: date, interval: interval, tolerance: minimumTolerance, action)
	}
}

// runs every action at once, on the calling thread
public struct ImmediateScheduler: Scheduler {
	public struct SchedulerTimeType: Strideable {
		public struct Stride: ExpressibleByFloatLiteral, Comparable, SignedNumeric, Codable, SchedulerTimeIntervalConvertible {
			public typealias FloatLiteralType = Double
			public typealias IntegerLiteralType = Int
			public typealias Magnitude = Int
			public var magnitude: Int

			public init(_ value: Int) { magnitude = value }
			public init(integerLiteral value: Int) { magnitude = value }
			public init(floatLiteral value: Double) { magnitude = Int(value) }
			public init?<T: BinaryInteger>(exactly source: T) {
				guard let v = Int(exactly: source) else { return nil }
				magnitude = v
			}

			public static func < (lhs: Stride, rhs: Stride) -> Bool { lhs.magnitude < rhs.magnitude }
			public static func * (lhs: Stride, rhs: Stride) -> Stride { Stride(lhs.magnitude * rhs.magnitude) }
			public static func + (lhs: Stride, rhs: Stride) -> Stride { Stride(lhs.magnitude + rhs.magnitude) }
			public static func - (lhs: Stride, rhs: Stride) -> Stride { Stride(lhs.magnitude - rhs.magnitude) }
			public static func -= (lhs: inout Stride, rhs: Stride) { lhs.magnitude -= rhs.magnitude }
			public static func *= (lhs: inout Stride, rhs: Stride) { lhs.magnitude *= rhs.magnitude }
			public static func += (lhs: inout Stride, rhs: Stride) { lhs.magnitude += rhs.magnitude }

			public static func seconds(_ s: Int) -> Stride { Stride(0) }
			public static func seconds(_ s: Double) -> Stride { Stride(0) }
			public static func milliseconds(_ ms: Int) -> Stride { Stride(0) }
			public static func microseconds(_ us: Int) -> Stride { Stride(0) }
			public static func nanoseconds(_ ns: Int) -> Stride { Stride(0) }
		}

		public func distance(to other: SchedulerTimeType) -> Stride { Stride(0) }
		public func advanced(by n: Stride) -> SchedulerTimeType { self }
	}

	public typealias SchedulerOptions = Never

	public static let shared = ImmediateScheduler()

	public var now: SchedulerTimeType { SchedulerTimeType() }
	public var minimumTolerance: SchedulerTimeType.Stride { SchedulerTimeType.Stride(0) }

	public func schedule(options: SchedulerOptions?, _ action: @escaping () -> Void) { action() }
	public func schedule(after date: SchedulerTimeType, tolerance: SchedulerTimeType.Stride, options: SchedulerOptions?,
	                     _ action: @escaping () -> Void) { action() }
	@discardableResult
	public func schedule(after date: SchedulerTimeType, interval: SchedulerTimeType.Stride, tolerance: SchedulerTimeType.Stride,
	                     options: SchedulerOptions?, _ action: @escaping () -> Void) -> Cancellable {
		action()
		return AnyCancellable {}
	}
}
