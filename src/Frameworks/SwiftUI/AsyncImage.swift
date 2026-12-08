// AsyncImage.swift - AsyncImage and ImageRenderer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import AppKit

public enum AsyncImagePhase: Sendable {
	case empty
	case success(Image)
	case failure(any Error)
	public var image: Image? { if case .success(let i) = self { return i }; return nil }
	public var error: (any Error)? { if case .failure(let e) = self { return e }; return nil }
}

struct _AsyncImageError: Error {}

// file and data URLs load at once, other URLs stay empty since nothing fetches them yet
public struct AsyncImage<Content: View>: View {
	let phase: AsyncImagePhase
	let content: (AsyncImagePhase) -> Content

	public init(url: URL?, scale: CGFloat = 1, transaction: Transaction = Transaction(), @ViewBuilder content: @escaping (AsyncImagePhase) -> Content) {
		self.content = content
		guard let url else { phase = .empty; return }
		if url.isFileURL || url.scheme == "data" {
			if let data = try? Data(contentsOf: url), let image = NSImage(data: data) {
				if scale != 1 { image.size = NSSize(width: image.size.width / scale, height: image.size.height / scale) }
				phase = .success(Image(nsImage: image))
			} else {
				phase = .failure(_AsyncImageError())
			}
		} else {
			phase = .empty
		}
	}

	public var body: some View { content(phase) }
}

// renders a view once into an image at its ideal size
public final class ImageRenderer<Content: View> {
	public var content: Content
	public var scale: CGFloat = 1
	public var proposedSize: ProposedViewSize = .unspecified

	public init(content: Content) { self.content = content }

	public var nsImage: NSImage? {
		let host = NSHostingView(rootView: content)
		var size = host.fittingSize
		if let w = proposedSize.width { size.width = w }
		if let h = proposedSize.height { size.height = h }
		guard size.width > 0, size.height > 0 else { return nil }
		host.frame = NSRect(origin: .zero, size: size)
		host.layoutSubtreeIfNeeded()
		let made: NSBitmapImageRep? = host.bitmapImageRepForCachingDisplay(in: host.bounds)
		guard let rep = made else { return nil }
		host.cacheDisplay(in: host.bounds, to: rep)
		let image = NSImage(size: size)
		image.addRepresentation(rep)
		return image
	}
}
