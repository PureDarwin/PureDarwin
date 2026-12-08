// DragDrop.swift - onDrag and onDrop are taken in, nothing is dragged yet
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import UniformTypeIdentifiers

public struct DropInfo {
	public var location: CGPoint { .zero }
	public func hasItemsConforming(to types: [UTType]) -> Bool { false }
	public func itemProviders(for types: [UTType]) -> [NSItemProvider] { [] }
}

extension View {
	public func onDrag(_ data: @escaping () -> NSItemProvider) -> some View { self }
	public func onDrop(of supportedContentTypes: [UTType], isTargeted: Binding<Bool>?, perform action: @escaping ([NSItemProvider]) -> Bool) -> some View { self }
	public func onDrop(of supportedContentTypes: [UTType], isTargeted: Binding<Bool>?, perform action: @escaping ([NSItemProvider], CGPoint) -> Bool) -> some View { self }
}

extension View {
	public func onDrag<V: View>(_ data: @escaping () -> NSItemProvider, @ViewBuilder preview: () -> V) -> some View { self }
	public func contextMenu<M: View>(@ViewBuilder menuItems: () -> M) -> some View { self }
}

// rows can be dropped between, deleted and moved once there is something to drag
extension ForEach {
	public func onInsert(of acceptedContentTypes: [UTType], perform action: @escaping (Int, [NSItemProvider]) -> Void) -> ForEach { self }
	public func onDelete(perform action: ((IndexSet) -> Void)?) -> ForEach { self }
	public func onMove(perform action: ((IndexSet, Int) -> Void)?) -> ForEach { self }
}
