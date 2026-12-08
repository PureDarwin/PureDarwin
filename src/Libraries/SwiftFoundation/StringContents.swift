// StringContents.swift - strings read from a file or URL without naming the encoding
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_exported import FoundationEssentials

extension String {
	public init(contentsOfFile path: String) throws {
		try self.init(contentsOfFile: path, encoding: .utf8)
	}

	public init(contentsOf url: URL) throws {
		try self.init(contentsOf: url, encoding: .utf8)
	}
}

extension StringProtocol {
	public func replacingCharacters<T: StringProtocol, R: RangeExpression>(in range: R, with replacement: T) -> String where R.Bound == Index {
		var s = String(self)
		let r = range.relative(to: self)
		let lo = s.index(s.startIndex, offsetBy: distance(from: startIndex, to: r.lowerBound))
		let hi = s.index(s.startIndex, offsetBy: distance(from: startIndex, to: r.upperBound))
		s.replaceSubrange(lo..<hi, with: replacement)
		return s
	}
}

extension StringProtocol {
	public func localizedStandardContains<T: StringProtocol>(_ other: T) -> Bool { localizedCaseInsensitiveContains(other) }
}
