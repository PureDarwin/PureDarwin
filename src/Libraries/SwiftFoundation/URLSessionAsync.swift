// URLSessionAsync.swift - the async URLSession calls over the completion handler tasks, and WebSocket messages
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

extension NSURLSession {
	public func data(for request: URLRequest, delegate: NSURLSessionTaskDelegate? = nil) async throws -> (Data, NSURLResponse) {
		return try await withCheckedThrowingContinuation { c in
			let task = dataTask(with: request as NSURLRequest) { data, response, error in
				if let error = error { c.resume(throwing: error); return }
				c.resume(returning: ((data as Data?) ?? Data(), response ?? NSURLResponse()))
			}
			task?.resume()
		}
	}

	public func data(from url: URL, delegate: NSURLSessionTaskDelegate? = nil) async throws -> (Data, NSURLResponse) {
		return try await data(for: URLRequest(url: url), delegate: delegate)
	}

	public func upload(for request: URLRequest, from bodyData: Data, delegate: NSURLSessionTaskDelegate? = nil) async throws -> (Data, NSURLResponse) {
		return try await withCheckedThrowingContinuation { c in
			let task = uploadTask(with: request as NSURLRequest, from: bodyData) { data, response, error in
				if let error = error { c.resume(throwing: error); return }
				c.resume(returning: ((data as Data?) ?? Data(), response ?? NSURLResponse()))
			}
			task?.resume()
		}
	}

	public func download(for request: URLRequest, delegate: NSURLSessionTaskDelegate? = nil) async throws -> (URL, NSURLResponse) {
		return try await withCheckedThrowingContinuation { c in
			let task = downloadTask(with: request as NSURLRequest) { location, response, error in
				if let error = error { c.resume(throwing: error); return }
				guard let location = location else { c.resume(throwing: URLError(.unknown)); return }
				c.resume(returning: (location as URL, response ?? NSURLResponse()))
			}
			task?.resume()
		}
	}
}

extension NSURLSessionWebSocketTask {
	public enum Message: Sendable {
		case data(Data)
		case string(String)
	}

	public func send(_ message: Message, completionHandler: @escaping (Error?) -> Void) {
		let m: NSURLSessionWebSocketMessage
		switch message {
		case .data(let d): m = NSURLSessionWebSocketMessage(data: d)
		case .string(let s): m = NSURLSessionWebSocketMessage(string: s)
		}
		sendMessage(m) { error in completionHandler(error) }
	}

	public func receive(completionHandler: @escaping (Result<Message, Error>) -> Void) {
		receiveMessage { message, error in
			if let message = message {
				if message.type == .string { completionHandler(.success(.string(message.string as String))) } else { completionHandler(.success(.data(message.data as Data))) }
			} else {
				completionHandler(.failure(error ?? URLError(.unknown)))
			}
		}
	}

	public func send(_ message: Message) async throws {
		try await withCheckedThrowingContinuation { (c: CheckedContinuation<Void, Error>) in
			send(message) { error in if let error = error { c.resume(throwing: error) } else { c.resume() } }
		}
	}

	public func receive() async throws -> Message {
		return try await withCheckedThrowingContinuation { c in receive { c.resume(with: $0) } }
	}
}
