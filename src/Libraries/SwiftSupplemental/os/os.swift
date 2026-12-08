// os.swift - the os module on PureDarwin: Logger, OSLog, OSAllocatedUnfairLock and os_unfair_lock
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Darwin
@_exported import Darwin.os.lock

public struct OSLogType: Equatable, Sendable {
	public let rawValue: UInt8
	public init(rawValue: UInt8) { self.rawValue = rawValue }
	public static let `default` = OSLogType(rawValue: 0)
	public static let info = OSLogType(rawValue: 1)
	public static let debug = OSLogType(rawValue: 2)
	public static let error = OSLogType(rawValue: 16)
	public static let fault = OSLogType(rawValue: 17)
}

public final class OSLog: @unchecked Sendable {
	public static let `default` = OSLog(subsystem: "", category: "")
	public static let disabled = OSLog(subsystem: "", category: "")
	let subsystem: String
	let category: String
	public init(subsystem: String, category: String) {
		self.subsystem = subsystem
		self.category = category
	}
	public func isEnabled(type: OSLogType) -> Bool { type.rawValue >= OSLogType.error.rawValue }
}

public struct OSLogPrivacy: Sendable {
	public static let `public` = OSLogPrivacy()
	public static let `private` = OSLogPrivacy()
	public static let sensitive = OSLogPrivacy()
	public static let auto = OSLogPrivacy()
	public static func `private`(mask: Mask) -> OSLogPrivacy { OSLogPrivacy() }
	public static func sensitive(mask: Mask) -> OSLogPrivacy { OSLogPrivacy() }
	public static func auto(mask: Mask) -> OSLogPrivacy { OSLogPrivacy() }
	public struct Mask: Sendable {
		public static let hash = Mask()
		public static let none = Mask()
	}
}

public struct OSLogStringAlignment: Sendable {
	public static let none = OSLogStringAlignment()
	public static func right(columns: @autoclosure @escaping () -> Int) -> OSLogStringAlignment { OSLogStringAlignment() }
	public static func left(columns: @autoclosure @escaping () -> Int) -> OSLogStringAlignment { OSLogStringAlignment() }
}

public struct OSLogIntegerFormatting: Sendable {
	let radix: Int
	let uppercase: Bool
	public static let decimal = OSLogIntegerFormatting(radix: 10, uppercase: false)
	public static let hex = OSLogIntegerFormatting(radix: 16, uppercase: false)
	public static let octal = OSLogIntegerFormatting(radix: 8, uppercase: false)
	public static func decimal(explicitPositiveSign: Bool = false, minDigits: @autoclosure @escaping () -> Int = 1) -> OSLogIntegerFormatting { .decimal }
	public static func hex(explicitPositiveSign: Bool = false, includePrefix: Bool = false, uppercase: Bool = false, minDigits: @autoclosure @escaping () -> Int = 1) -> OSLogIntegerFormatting {
		OSLogIntegerFormatting(radix: 16, uppercase: uppercase)
	}
	public static func octal(explicitPositiveSign: Bool = false, includePrefix: Bool = false, uppercase: Bool = false, minDigits: @autoclosure @escaping () -> Int = 1) -> OSLogIntegerFormatting { .octal }
}

public struct OSLogMessage: ExpressibleByStringInterpolation, ExpressibleByStringLiteral {
	var text: String

	public init(stringLiteral value: String) { text = value }
	public init(stringInterpolation: Interpolation) { text = stringInterpolation.text }

	public struct Interpolation: StringInterpolationProtocol {
		var text = ""
		public init(literalCapacity: Int, interpolationCount: Int) {}
		public mutating func appendLiteral(_ literal: String) { text += literal }

		public mutating func appendInterpolation(_ value: @autoclosure @escaping () -> String, align: OSLogStringAlignment = .none, privacy: OSLogPrivacy = .auto) {
			text += value()
		}
		public mutating func appendInterpolation<T: BinaryInteger>(_ value: @autoclosure @escaping () -> T, format: OSLogIntegerFormatting = .decimal, align: OSLogStringAlignment = .none, privacy: OSLogPrivacy = .auto) {
			text += String(value(), radix: format.radix, uppercase: format.uppercase)
		}
		public mutating func appendInterpolation<T: BinaryFloatingPoint>(_ value: @autoclosure @escaping () -> T, align: OSLogStringAlignment = .none, privacy: OSLogPrivacy = .auto) {
			text += "\(Double(value()))"
		}
		public mutating func appendInterpolation(_ value: @autoclosure @escaping () -> Bool, align: OSLogStringAlignment = .none, privacy: OSLogPrivacy = .auto) {
			text += value() ? "true" : "false"
		}
		public mutating func appendInterpolation<T>(_ value: @autoclosure @escaping () -> T, align: OSLogStringAlignment = .none, privacy: OSLogPrivacy = .auto) {
			text += String(describing: value())
		}
	}
}

// the unified log has no home here yet: errors and faults go to stderr, the rest is dropped
public struct Logger: Sendable {
	let log: OSLog

	public init() { log = .default }
	public init(_ log: OSLog) { self.log = log }
	public init(subsystem: String, category: String) { log = OSLog(subsystem: subsystem, category: category) }

	public func log(level: OSLogType, _ message: OSLogMessage) {
		guard level.rawValue >= OSLogType.error.rawValue else { return }
		var line = "[\(log.subsystem):\(log.category)] \(message.text)\n"
		line.withUTF8 { _ = fwrite($0.baseAddress, 1, $0.count, stderr) }
	}
	public func log(_ message: OSLogMessage) { log(level: .default, message) }
	public func trace(_ message: OSLogMessage) { log(level: .debug, message) }
	public func debug(_ message: OSLogMessage) { log(level: .debug, message) }
	public func info(_ message: OSLogMessage) { log(level: .info, message) }
	public func notice(_ message: OSLogMessage) { log(level: .default, message) }
	public func warning(_ message: OSLogMessage) { log(level: .default, message) }
	public func error(_ message: OSLogMessage) { log(level: .error, message) }
	public func critical(_ message: OSLogMessage) { log(level: .fault, message) }
	public func fault(_ message: OSLogMessage) { log(level: .fault, message) }
}

public func os_log(_ type: OSLogType = .default, log: OSLog = .default, _ message: OSLogMessage) {
	Logger(log).log(level: type, message)
}

public struct OSAllocatedUnfairLock<State>: @unchecked Sendable {
	private final class Box {
		var lock = os_unfair_lock()
		var state: State
		init(_ state: State) { self.state = state }
	}
	private let box: Box

	public init(initialState: State) { box = Box(initialState) }
	public init(uncheckedState initialState: State) { box = Box(initialState) }

	public func withLockUnchecked<R>(_ body: (inout State) throws -> R) rethrows -> R {
		os_unfair_lock_lock(&box.lock)
		defer { os_unfair_lock_unlock(&box.lock) }
		return try body(&box.state)
	}
	public func withLock<R: Sendable>(_ body: @Sendable (inout State) throws -> R) rethrows -> R {
		try withLockUnchecked(body)
	}
}

extension OSAllocatedUnfairLock where State == Void {
	public init() { self.init(initialState: ()) }
	public func lock() { os_unfair_lock_lock(&box.lock) }
	public func unlock() { os_unfair_lock_unlock(&box.lock) }
	public func withLockUnchecked<R>(_ body: () throws -> R) rethrows -> R {
		os_unfair_lock_lock(&box.lock)
		defer { os_unfair_lock_unlock(&box.lock) }
		return try body()
	}
	public func withLock<R: Sendable>(_ body: @Sendable () throws -> R) rethrows -> R {
		try withLockUnchecked(body)
	}
}

// os_log with a static format, as code built against macOS calls it: the type is the C os_log_type_t (a byte) and the
// log is the C log object, so the symbol is spelled by hand. Errors and faults go to standard error, the rest is dropped
@_silgen_name("$s2os0A4_log_3dso0B0__ySo0a1_B7_type_ta_SVSo03OS_a1_B0Cs12StaticStringVs7CVarArg_pdtF")
public func __pd_os_log(_ type: UInt8, dso: UnsafeRawPointer, log: UnsafeRawPointer, _ message: StaticString, _ args: [CVarArg]) {
	guard type >= OSLogType.error.rawValue else { return }
	// %{public}s and the like are printf conversions with a privacy word in braces
	var format = ""
	var skip = false
	for c in message.description {
		if c == "{" { skip = true; continue }
		if skip { if c == "}" { skip = false }; continue }
		format.append(c)
	}
	withVaList(args) { va in
		var buf = [CChar](repeating: 0, count: 1024)
		_ = vsnprintf(&buf, buf.count, format, va)
		fputs(String(cString: buf) + "\n", stderr)
	}
}

// Code built against macOS sees the log as the C os_log_t object and its types as C enums, where PD's are Swift
// types: those entry points are spelled by hand below. The log object is one plain Objective-C object, which takes
// the retains and releases the callers make, and signposts are dropped
@_silgen_name("objc_getClass") private func pd_objc_getClass(_ name: UnsafePointer<CChar>) -> UnsafeRawPointer?
@_silgen_name("class_createInstance") private func pd_class_createInstance(_ cls: UnsafeRawPointer?, _ extra: Int) -> UnsafeMutableRawPointer?
@_silgen_name("objc_retain") private func pd_objc_retain(_ obj: UnsafeMutableRawPointer?) -> UnsafeMutableRawPointer?

private let pdLogObject: UnsafeMutableRawPointer? = pd_class_createInstance(pd_objc_getClass("NSObject"), 0)
private func pdRetainedLog() -> UnsafeMutableRawPointer? { pd_objc_retain(pdLogObject) }

@_silgen_name("$sSo9OS_os_logC0B0E7defaultABvgZ") public func __pd_os_log_default() -> UnsafeMutableRawPointer? { pdRetainedLog() }
@_silgen_name("$sSo9OS_os_logC0B0E8disabledABvgZ") public func __pd_os_log_disabled() -> UnsafeMutableRawPointer? { pdRetainedLog() }
@_silgen_name("$sSo9OS_os_logC0B0E9subsystem8categoryABSS_SStcfC")
public func __pd_os_log_create(subsystem: String, category: String) -> UnsafeMutableRawPointer? { pdRetainedLog() }
@_silgen_name("$s2os6LoggerV9logObjectSo03OS_a1_C0Cvg") public func __pd_logger_logObject() -> UnsafeMutableRawPointer? { pdRetainedLog() }

// os_log_type_t and os_signpost_type_t values, as the C headers number them
@_silgen_name("$sSo13os_log_type_ta0A0E7defaultABvgZ") public func __pd_log_type_default() -> UInt8 { 0x00 }
@_silgen_name("$sSo13os_log_type_ta0A0E4infoABvgZ") public func __pd_log_type_info() -> UInt8 { 0x01 }
@_silgen_name("$sSo13os_log_type_ta0A0E5debugABvgZ") public func __pd_log_type_debug() -> UInt8 { 0x02 }
@_silgen_name("$sSo13os_log_type_ta0A0E5errorABvgZ") public func __pd_log_type_error() -> UInt8 { 0x10 }
@_silgen_name("$sSo13os_log_type_ta0A0E5faultABvgZ") public func __pd_log_type_fault() -> UInt8 { 0x11 }
@_silgen_name("$sSo18os_signpost_type_ta0A0E5eventABvgZ") public func __pd_signpost_event() -> UInt8 { 0x00 }
@_silgen_name("$sSo18os_signpost_type_ta0A0E5beginABvgZ") public func __pd_signpost_begin() -> UInt8 { 0x01 }
@_silgen_name("$sSo18os_signpost_type_ta0A0E3endABvgZ") public func __pd_signpost_end() -> UInt8 { 0x02 }

public struct OSSignpostID: Hashable, Sendable {
	public let rawValue: UInt64
	public init(_ value: UInt64) { rawValue = value }
	// os_signpost_id_t's exclusive value
	public static var exclusive: OSSignpostID { OSSignpostID(0xEEEEB0B5B2B2EEEE) }
	public static var invalid: OSSignpostID { OSSignpostID(~0) }
	public static var null: OSSignpostID { OSSignpostID(0) }
}

@_silgen_name("$s2os12OSSignpostIDV3logACSo03OS_a1_D0C_tcfC")
public func __pd_signpost_id(log: UnsafeMutableRawPointer?) -> UInt64 { 1 }

public struct OSSignposter: Sendable {
	public init(logger: Logger) {}
}

@_silgen_name("$s2os0A9_signpost_3dso3log4name0B2IDySo0a1_B7_type_ta_SVSo03OS_a1_D0Cs12StaticStringVAA010OSSignpostF0VtF")
public func __pd_os_signpost(_ type: UInt8, dso: UnsafeRawPointer, log: UnsafeMutableRawPointer?, name: StaticString, signpostID: UInt64) {}

@_silgen_name("$s2os0A9_signpost_3dso3log4name0B2ID__ySo0a1_B7_type_ta_SVSo03OS_a1_D0Cs12StaticStringVAA010OSSignpostF0VALs7CVarArg_pdtF")
public func __pd_os_signpost_format(_ type: UInt8, dso: UnsafeRawPointer, log: UnsafeMutableRawPointer?, name: StaticString, signpostID: UInt64, _ format: StaticString, _ args: [CVarArg]) {}


public struct _PDOSLogCategory: Hashable, Sendable {
	public let rawValue: String
	public init(rawValue: String) { self.rawValue = rawValue }
}

@_silgen_name("$sSo9OS_os_logC0B0E8CategoryVMa")
public func __pd_os_log_category_ma(_ req: Int) -> (UnsafeRawPointer, Int) {
	(unsafeBitCast(_PDOSLogCategory.self as Any.Type, to: UnsafeRawPointer.self), 0)
}

@_silgen_name("$sSo9OS_os_logC0B0E8CategoryV16pointsOfInterestAEvgZ")
public func __pd_os_log_category_poi() -> _PDOSLogCategory {
	_PDOSLogCategory(rawValue: "PointsOfInterest")
}

@_silgen_name("$sSo9OS_os_logC0B0E8CategoryV8rawValueSSvg")
public func __pd_os_log_category_raw(_ cat: _PDOSLogCategory) -> String {
	cat.rawValue
}

@_silgen_name("$sSo9OS_os_logC0B0E9subsystem8categoryABSS_AbCE8CategoryVtcfC")
public func __pd_os_log_create_cat(subsystem: String, category: _PDOSLogCategory) -> UnsafeMutableRawPointer? {
	pdRetainedLog()
}

@_silgen_name("$sSo9OS_os_logC0B0E16signpostsEnabledSbvg")
public func __pd_os_log_signpostsEnabled() -> Bool { false }

@_silgen_name("$s2os6LoggerVyACSo03OS_A4_logCcfC")
public func __pd_logger_init_oslog(_ log: UnsafeMutableRawPointer?) -> Logger {
	Logger(subsystem: "", category: "")
}

@_silgen_name("$s2os12OSSignpostIDV3log6objectACSo03OS_a1_D0C_yXltcfC")
public func __pd_signpost_id_obj(log: UnsafeMutableRawPointer?, object: AnyObject) -> UInt64 { 1 }

extension OSSignposter {
	public static var disabled: OSSignposter { OSSignposter(logger: Logger(subsystem: "", category: "")) }
	public init(subsystem: String, category: String) { self.init(logger: Logger(subsystem: subsystem, category: category)) }
	@_silgen_name("$s2os12OSSignposterV9logHandleACSo03OS_a1_C0C_tcfC")
	public init(_logHandle log: UnsafeMutableRawPointer?) { self.init(logger: Logger(subsystem: "", category: "")) }
	@_silgen_name("$s2os12OSSignposterV9logHandleSo03OS_a1_C0Cvg")
	public var _logHandle: UnsafeMutableRawPointer? { pdRetainedLog() }
}

public enum OSSignpostError: Error, Sendable {
	case doubleEnd
}

public final class OSSignpostIntervalState: @unchecked Sendable {
	public let signpostID: OSSignpostID
	public var isOpen: Bool
	public init(id: OSSignpostID, isOpen: Bool) {
		self.signpostID = id
		self.isOpen = isOpen
	}
}

public func checkForErrorAndConsumeState(state: OSSignpostIntervalState) -> OSSignpostError {
	state.isOpen = false
	return .doubleEnd
}

@_silgen_name("$s2os0A4_log_3dso0B04type_ys12StaticStringV_SVSgSo03OS_a1_B0CSo0a1_b1_D2_tas7CVarArg_pdtF")
public func __pd_os_log_c(_ message: StaticString, dso: UnsafeRawPointer?, log: UnsafeMutableRawPointer?, type: UInt8, _ args: [CVarArg]) {}
