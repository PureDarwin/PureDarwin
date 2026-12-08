// DateRange.swift - Date.formatted() and the NSRange of a Swift range
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_exported import FoundationEssentials

extension Date {
	// the short date and time of the current locale, in the form 11/27/2026, 1:45 PM
	public func formatted() -> String {
		let c = Calendar.current.dateComponents([.year, .month, .day, .hour, .minute], from: self)
		let hour = c.hour ?? 0
		let h12 = hour % 12 == 0 ? 12 : hour % 12
		let minute = c.minute ?? 0
		return "\(c.month ?? 1)/\(c.day ?? 1)/\(c.year ?? 1970), \(h12):\(minute < 10 ? "0" : "")\(minute) \(hour < 12 ? "AM" : "PM")"
	}
}

extension NSRange {
	public init<R: RangeExpression, S: StringProtocol>(_ region: R, in target: S) where R.Bound == String.Index {
		let r = region.relative(to: target)
		let s = String(target)
		let lo = s.utf16.distance(from: s.utf16.startIndex, to: r.lowerBound)
		let hi = s.utf16.distance(from: s.utf16.startIndex, to: r.upperBound)
		self.init(location: lo, length: hi - lo)
	}
}

extension BinaryInteger {
	public func formatted() -> String { String(describing: self) }
}

extension BinaryFloatingPoint {
	public func formatted() -> String { String(describing: self) }
}
