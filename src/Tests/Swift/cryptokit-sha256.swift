// cryptokit-sha256.swift - CryptoKit SHA256 against the FIPS 180-2 vectors, whole and in pieces
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CryptoKit
import Foundation

func hex<D: Digest>(_ d: D) -> String {
    d.map { ($0 < 16 ? "0" : "") + String($0, radix: 16) }.joined()
}

var failed = 0
func check(_ name: String, _ got: String, _ want: String) {
    print("\(got == want ? "ok  " : "FAIL") \(name) \(got)")
    if got != want { failed += 1 }
}

let empty = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
let abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

check("empty", hex(SHA256.hash(data: Data())), empty)
check("abc", hex(SHA256.hash(data: Data("abc".utf8))), abc)
var h = SHA256()
for c in "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq".utf8 { h.update(data: [c]) }
check("448 bits, bytewise", hex(h.finalize()), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1")
check("SHA256Digest count", String(Array(SHA256.hash(data: Data())).count), "32")
exit(failed == 0 ? 0 : 1)
