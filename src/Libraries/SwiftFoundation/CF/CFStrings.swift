// CFStrings.swift - String and CFString conversions for the CoreFoundation backends
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CoreFoundation

// String and CFString meet without Foundation here, which needs this module's bridging to be in place
func cfString(_ s: String) -> CFString {
	s.withCString { CFStringCreateWithCString(nil, $0, CFStringEncoding(CFStringBuiltInEncodings.UTF8.rawValue)) }
}

func swiftString(_ c: CFString?) -> String? {
	guard let c else { return nil }
	let n = CFStringGetMaximumSizeForEncoding(CFStringGetLength(c), CFStringEncoding(CFStringBuiltInEncodings.UTF8.rawValue)) + 1
	var buf = [CChar](repeating: 0, count: n)
	guard CFStringGetCString(c, &buf, n, CFStringEncoding(CFStringBuiltInEncodings.UTF8.rawValue)) else { return nil }
	return String(cString: buf)
}

func localeIdentifier(_ s: String) -> CFLocaleIdentifier { CFLocaleIdentifier(rawValue: cfString(s)) }
func swiftString(_ i: CFLocaleIdentifier?) -> String? { i.flatMap { swiftString($0.rawValue) } }
