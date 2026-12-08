// StringFormat.swift - String(format:) over NSString's printf style formatting
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

extension String {
	public init(format: __shared String, _ arguments: CVarArg...) {
		self = withVaList(arguments) { NSString(format: format, arguments: $0) as String }
	}

	public init(format: __shared String, arguments: __shared [CVarArg]) {
		self = withVaList(arguments) { NSString(format: format, arguments: $0) as String }
	}
}
