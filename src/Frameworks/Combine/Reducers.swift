// Reducers.swift - the operators that answer once at the end: collect, count, reduce, last, contains, allSatisfy, min, max, encode, decode
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// folds every upstream value into acc, step returns true to stop early, result is what goes downstream at the end
func _reduce<Upstream: Publisher, Downstream: Subscriber, Acc>(
	_ name: String, _ upstream: Upstream, _ subscriber: Downstream, _ initial: Acc,
	step: @escaping (inout Acc, Upstream.Output) throws -> Bool, result: @escaping (Acc) -> Downstream.Input?,
	upstreamFailure: @escaping (Upstream.Failure) -> Downstream.Failure, thrown: @escaping (Error) -> Downstream.Failure
) {
	let out = _Outlet(name, subscriber)
	var acc = initial
	let tap = _Tap<Upstream.Output, Upstream.Failure>(value: { v in
		do {
			if try step(&acc, v) {
				if let r = result(acc) { out.push(r) }
				out.finish(.finished)
			}
		} catch {
			out.finish(.failure(thrown(error)))
		}
		return .none
	}, completion: { c in
		switch c {
		case .finished:
			if let r = result(acc) { out.push(r) }
			out.finish(.finished)
		case .failure(let e):
			out.finish(.failure(upstreamFailure(e)))
		}
	})
	out.onCancel { tap.cancel() }
	out.start()
	upstream.subscribe(tap)
}

func _same<F>(_ f: F) -> F { f }
func _never<F>(_ e: Error) -> F { fatalError("unexpected error \(e)") }

extension Publishers {
	public struct Collect<Upstream: Publisher>: Publisher {
		public typealias Output = [Upstream.Output]
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public init(upstream: Upstream) { self.upstream = upstream }
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == [Upstream.Output] {
			_reduce("Collect", upstream, subscriber, [Upstream.Output](), step: { $0.append($1); return false }, result: { $0 },
			        upstreamFailure: _same, thrown: _never)
		}
	}

	public struct CollectByCount<Upstream: Publisher>: Publisher {
		public typealias Output = [Upstream.Output]
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let count: Int
		public init(upstream: Upstream, count: Int) {
			self.upstream = upstream
			self.count = count
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == [Upstream.Output] {
			let n = Swift.max(1, count)
			let out = _Outlet("CollectByCount", subscriber)
			var batch: [Upstream.Output] = []
			let tap = _Tap<Upstream.Output, Upstream.Failure>(value: { v in
				batch.append(v)
				if batch.count == n {
					out.push(batch)
					batch = []
				}
				return .none
			}, completion: { c in
				if case .finished = c, !batch.isEmpty { out.push(batch) }
				out.finish(c)
			})
			out.onCancel { tap.cancel() }
			out.start()
			upstream.subscribe(tap)
		}
	}

	public struct Count<Upstream: Publisher>: Publisher {
		public typealias Output = Int
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public init(upstream: Upstream) { self.upstream = upstream }
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == Int {
			_reduce("Count", upstream, subscriber, 0, step: { n, _ in n += 1; return false }, result: { $0 }, upstreamFailure: _same, thrown: _never)
		}
	}

	public struct Reduce<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let initial: Output
		public let nextPartialResult: (Output, Upstream.Output) -> Output
		public init(upstream: Upstream, initial: Output, nextPartialResult: @escaping (Output, Upstream.Output) -> Output) {
			self.upstream = upstream
			self.initial = initial
			self.nextPartialResult = nextPartialResult
		}
		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, Upstream.Failure == S.Failure {
			let f = nextPartialResult
			_reduce("Reduce", upstream, subscriber, initial, step: { a, v in a = f(a, v); return false }, result: { $0 },
			        upstreamFailure: _same, thrown: _never)
		}
	}

	public struct TryReduce<Upstream: Publisher, Output>: Publisher {
		public typealias Failure = Error
		public let upstream: Upstream
		public let initial: Output
		public let nextPartialResult: (Output, Upstream.Output) throws -> Output
		public init(upstream: Upstream, initial: Output, nextPartialResult: @escaping (Output, Upstream.Output) throws -> Output) {
			self.upstream = upstream
			self.initial = initial
			self.nextPartialResult = nextPartialResult
		}
		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, S.Failure == Error {
			let f = nextPartialResult
			_reduce("TryReduce", upstream, subscriber, initial, step: { a, v in a = try f(a, v); return false }, result: { $0 },
			        upstreamFailure: { $0 }, thrown: { $0 })
		}
	}

	public struct Last<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public init(upstream: Upstream) { self.upstream = upstream }
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			_reduce("Last", upstream, subscriber, Output?.none, step: { a, v in a = v; return false }, result: { $0 },
			        upstreamFailure: _same, thrown: _never)
		}
	}

	public struct LastWhere<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let predicate: (Upstream.Output) -> Bool
		public init(upstream: Upstream, predicate: @escaping (Output) -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let p = predicate
			_reduce("LastWhere", upstream, subscriber, Output?.none, step: { a, v in if p(v) { a = v }; return false }, result: { $0 },
			        upstreamFailure: _same, thrown: _never)
		}
	}

	public struct TryLastWhere<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let predicate: (Upstream.Output) throws -> Bool
		public init(upstream: Upstream, predicate: @escaping (Output) throws -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Error {
			let p = predicate
			_reduce("TryLastWhere", upstream, subscriber, Output?.none, step: { a, v in if try p(v) { a = v }; return false }, result: { $0 },
			        upstreamFailure: { $0 }, thrown: { $0 })
		}
	}

	public struct Contains<Upstream: Publisher>: Publisher where Upstream.Output: Equatable {
		public typealias Output = Bool
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let output: Upstream.Output
		public init(upstream: Upstream, output: Upstream.Output) {
			self.upstream = upstream
			self.output = output
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == Bool {
			let x = output
			_reduce("Contains", upstream, subscriber, false, step: { a, v in a = v == x; return a }, result: { $0 },
			        upstreamFailure: _same, thrown: _never)
		}
	}

	public struct ContainsWhere<Upstream: Publisher>: Publisher {
		public typealias Output = Bool
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let predicate: (Upstream.Output) -> Bool
		public init(upstream: Upstream, predicate: @escaping (Upstream.Output) -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == Bool {
			let p = predicate
			_reduce("ContainsWhere", upstream, subscriber, false, step: { a, v in a = p(v); return a }, result: { $0 },
			        upstreamFailure: _same, thrown: _never)
		}
	}

	public struct TryContainsWhere<Upstream: Publisher>: Publisher {
		public typealias Output = Bool
		public typealias Failure = Error
		public let upstream: Upstream
		public let predicate: (Upstream.Output) throws -> Bool
		public init(upstream: Upstream, predicate: @escaping (Upstream.Output) throws -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}
		public func receive<S>(subscriber: S) where S: Subscriber, S.Failure == Error, S.Input == Bool {
			let p = predicate
			_reduce("TryContainsWhere", upstream, subscriber, false, step: { a, v in a = try p(v); return a }, result: { $0 },
			        upstreamFailure: { $0 }, thrown: { $0 })
		}
	}

	public struct AllSatisfy<Upstream: Publisher>: Publisher {
		public typealias Output = Bool
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let predicate: (Upstream.Output) -> Bool
		public init(upstream: Upstream, predicate: @escaping (Upstream.Output) -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, S.Input == Bool {
			let p = predicate
			_reduce("AllSatisfy", upstream, subscriber, true, step: { a, v in a = p(v); return !a }, result: { $0 },
			        upstreamFailure: _same, thrown: _never)
		}
	}

	public struct TryAllSatisfy<Upstream: Publisher>: Publisher {
		public typealias Output = Bool
		public typealias Failure = Error
		public let upstream: Upstream
		public let predicate: (Upstream.Output) throws -> Bool
		public init(upstream: Upstream, predicate: @escaping (Upstream.Output) throws -> Bool) {
			self.upstream = upstream
			self.predicate = predicate
		}
		public func receive<S>(subscriber: S) where S: Subscriber, S.Failure == Error, S.Input == Bool {
			let p = predicate
			_reduce("TryAllSatisfy", upstream, subscriber, true, step: { a, v in a = try p(v); return !a }, result: { $0 },
			        upstreamFailure: { $0 }, thrown: { $0 })
		}
	}

	public struct Comparison<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let areInIncreasingOrder: (Upstream.Output, Upstream.Output) -> Bool
		public init(upstream: Upstream, areInIncreasingOrder: @escaping (Upstream.Output, Upstream.Output) -> Bool) {
			self.upstream = upstream
			self.areInIncreasingOrder = areInIncreasingOrder
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let f = areInIncreasingOrder
			_reduce("Comparison", upstream, subscriber, Output?.none, step: { a, v in
				if let c = a { if f(c, v) { a = v } } else { a = v }
				return false
			}, result: { $0 }, upstreamFailure: _same, thrown: _never)
		}
	}

	public struct TryComparison<Upstream: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Error
		public let upstream: Upstream
		public let areInIncreasingOrder: (Upstream.Output, Upstream.Output) throws -> Bool
		public init(upstream: Upstream, areInIncreasingOrder: @escaping (Upstream.Output, Upstream.Output) throws -> Bool) {
			self.upstream = upstream
			self.areInIncreasingOrder = areInIncreasingOrder
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Output == S.Input, S.Failure == Error {
			let f = areInIncreasingOrder
			_reduce("TryComparison", upstream, subscriber, Output?.none, step: { a, v in
				if let c = a { if try f(c, v) { a = v } } else { a = v }
				return false
			}, result: { $0 }, upstreamFailure: { $0 }, thrown: { $0 })
		}
	}

	public struct Encode<Upstream: Publisher, Coder: TopLevelEncoder>: Publisher where Upstream.Output: Encodable {
		public typealias Failure = Error
		public typealias Output = Coder.Output
		public let upstream: Upstream
		private let encoder: Coder
		public init(upstream: Upstream, encoder: Coder) {
			self.upstream = upstream
			self.encoder = encoder
		}
		public func receive<S>(subscriber: S) where S: Subscriber, Coder.Output == S.Input, S.Failure == Error {
			let e = encoder
			upstream.subscribe(_Relay("Encode", subscriber, value: { v in _try({ try e.encode(v) }) { .emit($0) } }, completion: _eraseFailure))
		}
	}

	public struct Decode<Upstream: Publisher, Output: Decodable, Coder: TopLevelDecoder>: Publisher where Upstream.Output == Coder.Input {
		public typealias Failure = Error
		public let upstream: Upstream
		private let decoder: Coder
		public init(upstream: Upstream, decoder: Coder) {
			self.upstream = upstream
			self.decoder = decoder
		}
		public func receive<S>(subscriber: S) where Output == S.Input, S: Subscriber, S.Failure == Error {
			let d = decoder
			upstream.subscribe(_Relay("Decode", subscriber, value: { v in _try({ try d.decode(Output.self, from: v) }) { .emit($0) } },
			                          completion: _eraseFailure))
		}
	}
}

extension Publisher {
	public func collect() -> Publishers.Collect<Self> { .init(upstream: self) }
	public func collect(_ count: Int) -> Publishers.CollectByCount<Self> { .init(upstream: self, count: count) }
	public func count() -> Publishers.Count<Self> { .init(upstream: self) }
	public func reduce<T>(_ initialResult: T, _ nextPartialResult: @escaping (T, Output) -> T) -> Publishers.Reduce<Self, T> {
		.init(upstream: self, initial: initialResult, nextPartialResult: nextPartialResult)
	}
	public func tryReduce<T>(_ initialResult: T, _ nextPartialResult: @escaping (T, Output) throws -> T) -> Publishers.TryReduce<Self, T> {
		.init(upstream: self, initial: initialResult, nextPartialResult: nextPartialResult)
	}
	public func last() -> Publishers.Last<Self> { .init(upstream: self) }
	public func last(where predicate: @escaping (Output) -> Bool) -> Publishers.LastWhere<Self> { .init(upstream: self, predicate: predicate) }
	public func tryLast(where predicate: @escaping (Output) throws -> Bool) -> Publishers.TryLastWhere<Self> { .init(upstream: self, predicate: predicate) }
	public func contains(where predicate: @escaping (Output) -> Bool) -> Publishers.ContainsWhere<Self> { .init(upstream: self, predicate: predicate) }
	public func tryContains(where predicate: @escaping (Output) throws -> Bool) -> Publishers.TryContainsWhere<Self> {
		.init(upstream: self, predicate: predicate)
	}
	public func allSatisfy(_ predicate: @escaping (Output) -> Bool) -> Publishers.AllSatisfy<Self> { .init(upstream: self, predicate: predicate) }
	public func tryAllSatisfy(_ predicate: @escaping (Output) throws -> Bool) -> Publishers.TryAllSatisfy<Self> { .init(upstream: self, predicate: predicate) }
	public func min(by areInIncreasingOrder: @escaping (Output, Output) -> Bool) -> Publishers.Comparison<Self> {
		.init(upstream: self) { areInIncreasingOrder($1, $0) }
	}
	public func max(by areInIncreasingOrder: @escaping (Output, Output) -> Bool) -> Publishers.Comparison<Self> {
		.init(upstream: self, areInIncreasingOrder: areInIncreasingOrder)
	}
	public func tryMin(by areInIncreasingOrder: @escaping (Output, Output) throws -> Bool) -> Publishers.TryComparison<Self> {
		.init(upstream: self) { try areInIncreasingOrder($1, $0) }
	}
	public func tryMax(by areInIncreasingOrder: @escaping (Output, Output) throws -> Bool) -> Publishers.TryComparison<Self> {
		.init(upstream: self, areInIncreasingOrder: areInIncreasingOrder)
	}
	public func decode<Item: Decodable, Coder: TopLevelDecoder>(type: Item.Type, decoder: Coder) -> Publishers.Decode<Self, Item, Coder>
		where Output == Coder.Input
	{
		.init(upstream: self, decoder: decoder)
	}
}

extension Publisher where Output: Encodable {
	public func encode<Coder: TopLevelEncoder>(encoder: Coder) -> Publishers.Encode<Self, Coder> { .init(upstream: self, encoder: encoder) }
}

extension Publisher where Output: Equatable {
	public func contains(_ output: Output) -> Publishers.Contains<Self> { .init(upstream: self, output: output) }
}

extension Publisher where Output: Comparable {
	public func min() -> Publishers.Comparison<Self> { min(by: <) }
	public func max() -> Publishers.Comparison<Self> { max(by: <) }
}
