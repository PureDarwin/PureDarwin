# copyright (c) 2026 the puredarwin project, spdx-license-identifier: mpl-2.0 or bsd-2-clause
# pure nix rust 1.98.0 cross-toolchain targeting darwin (host linux, target x86_64- or aarch64-apple-darwin)
{ lib
, pkgs
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, targetTriple ? "x86_64-apple-darwin20.4"
}:

let
  inherit (pkgs) stdenv fetchurl autoPatchelfHook;
  cross = import ../nix/cross.nix {
    inherit lib darwinCrossToolchain nativeLd libSystem libcxxDylib libcxxabiDylib targetTriple;
    inherit (pkgs) appleSdk pkg-config cmake;
  };
  version = "1.98.0";
  rustcSrc = fetchurl {
    url = "https://static.rust-lang.org/dist/rustc-${version}-x86_64-unknown-linux-gnu.tar.xz";
    sha256 = "1vdcygsndhl4gr60wq7j29bdrgyfrax7643qdm6w8zs4kwrwndqf";
  };
  cargoSrc = fetchurl {
    url = "https://static.rust-lang.org/dist/cargo-${version}-x86_64-unknown-linux-gnu.tar.xz";
    sha256 = "1fgsr9qf5cg00ksz2yhshqnigmg6w8pa7kdbmcb3xlix1lbjsl9g";
  };
  stdLinuxSrc = fetchurl {
    url = "https://static.rust-lang.org/dist/rust-std-${version}-x86_64-unknown-linux-gnu.tar.xz";
    sha256 = "18vnz11ql4kvlc53grld33x8bx8028lchgailb627bd5jmn2w0pm";
  };
  stdDarwinHashes = {
    x86_64-apple-darwin = "1jwh70vp9qb03cz2xvhyksa7bzyfga75d7g5jajbh1q41sfzl8w9";
    aarch64-apple-darwin = "1kmjah6m82bjkgnwz44dhv5rzr8zi5b521iqhh55zyrnxmlm5h28";
  };
  stdDarwinSrc = fetchurl {
    url = "https://static.rust-lang.org/dist/rust-std-${version}-${cross.info.rustTarget}.tar.xz";
    sha256 = stdDarwinHashes.${cross.info.rustTarget};
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-ladybird-rust";
  inherit version;
  dontUnpack = true;
  dontStrip = true;
  nativeBuildInputs = [ autoPatchelfHook ];
  buildInputs = [ pkgs.zlib pkgs.stdenv.cc.cc.lib pkgs.openssl pkgs.curl ];

  installPhase = ''
    mkdir -p $out work
    for t in ${rustcSrc} ${cargoSrc} ${stdLinuxSrc} ${stdDarwinSrc}; do
      tar -xf "$t" -C work
    done
    for d in work/*/; do
      sh "$d/install.sh" --prefix=$out --disable-ldconfig
    done
    # darwin linker wrapper for cargo target ${cross.info.rustTarget}
    cat > $out/bin/pd-darwin-linker <<'EOF'
#!/bin/sh
exec ${cross.cc} ${cross.ldflags} "$@" -lSystem
EOF
    chmod +x $out/bin/pd-darwin-linker
  '';

  # the Rust standard library is MIT or Apache-2.0
  meta = { platforms = lib.platforms.linux; license = with lib.licenses; [ mit asl20 ]; };
}
