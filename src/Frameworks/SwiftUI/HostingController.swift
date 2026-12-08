// HostingController.swift - NSHostingController, a view controller whose view shows a SwiftUI view
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit

open class NSHostingController<Content: View>: NSViewController {
	let hostingView: NSHostingView<Content>

	open var rootView: Content {
		get { hostingView.rootView }
		set { hostingView.rootView = newValue }
	}

	open var sizingOptions: NSHostingSizingOptions {
		get { hostingView.sizingOptions }
		set { hostingView.sizingOptions = newValue }
	}

	open var sceneBridgingOptions: NSHostingSceneBridgingOptions = .all

	open func sizeThatFits(in size: CGSize) -> CGSize {
		hostingView.sizeThatFits(in: size)
	}

	public init(rootView: Content) {
		hostingView = NSHostingView(rootView: rootView)
		super.init(nibName: nil, bundle: nil)
		view = hostingView
	}

	public required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }

	open override func loadView() { view = hostingView }
}
