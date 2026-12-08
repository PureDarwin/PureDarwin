// AttributedStringExtras.swift - clean-room AttributedStringProtocol search and NSAttributedString bridging
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

extension AttributedStringProtocol {
	public func range<T: StringProtocol>(
		of stringToFind: T,
		options: NSString.CompareOptions = [],
		locale: Locale? = nil
	) -> Range<AttributedString.Index>? {
		let s = String(self.characters) as NSString
		let r = s.range(of: String(stringToFind), options: options, range: NSRange(location: 0, length: s.length))
		guard r.location != NSNotFound else { return nil }
		let full = String(self.characters)
		guard let sr = Range(r, in: full) else { return nil }
		let startOff = full.distance(from: full.startIndex, to: sr.lowerBound)
		let endOff = full.distance(from: full.startIndex, to: sr.upperBound)
		let lo = self.characters.index(self.startIndex, offsetBy: startOff)
		let hi = self.characters.index(self.startIndex, offsetBy: endOff)
		return lo..<hi
	}
}

extension AttributedString {
	public init(_ nsStr: NSAttributedString) {
		self.init(nsStr.string)
	}
}

extension NSAttributedString {
	public convenience init(_ attrStr: AttributedString) {
		self.init(string: String(attrStr.characters))
	}
}
