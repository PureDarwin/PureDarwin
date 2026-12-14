#!/usr/bin/env bash
# tag-release.sh - tag a PureDarwin release at the revision Hydra proved, and sign its checksums
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# The way NixOS releases: a release is never "whatever main is now", it is the revision of the
# newest Hydra evaluation whose release-gate aggregate (hydraJobs.release-gate in flake.nix) went
# green. This script finds that revision, makes a signed tag there and pushes it. The tag starts
# .github/workflows/release.yml, which collects the release files (from the Hydra binary cache)
# and creates the GitHub release as a draft. Then "sign" downloads the draft's checksum files,
# writes SHA256SUMS, signs it with the release key and uploads both. "publish" takes the draft out
# of draft once the signature is there.
#
#   tools/release/tag-release.sh find                    # print the gated revision and its eval
#
# Without Hydra (a release built before its source is public, so nothing reaches the public cache):
#   tools/release/tag-release.sh build-local 2026.12 REV # build every release file at REV on this machine
#   tools/release/tag-release.sh tag 2026.12 REV         # signed tag, LOCAL ONLY
#   tools/release/tag-release.sh draft 2026.12           # private draft release from the local build
#   tools/release/tag-release.sh sign-sb 2026.12         # into the private draft
#   tools/release/tag-release.sh sign 2026.12            # into the private draft
#   (the announcement goes up)
#   tools/release/tag-release.sh publish 2026.12         # sends the tag and publishes: the one public step
#
#   tools/release/tag-release.sh tag 2026.12 [REV]       # signed tag vVERSION at REV (default: found)
#   tools/release/tag-release.sh sign-sb 2026.12         # sign the Secure Boot image's loaders, add it to the draft
#   tools/release/tag-release.sh sign 2026.12            # SHA256SUMS + SHA256SUMS.sig on the draft
#   tools/release/tag-release.sh publish 2026.12         # draft -> released
#   tools/release/tag-release.sh verify 2026.12 [DIR]    # what a user runs, against the published key
#
# Settings, from the environment:
#   HYDRA_URL      Hydra base URL, default https://hydra.lab004.dev
#   HYDRA_PROJECT  default puredarwin
#   HYDRA_JOBSET   default ci-hydra
#   HYDRA_JOB      default release-gate
#   HYDRA_CURL     extra curl arguments, e.g. a cookie or header to get past a bot check
#   SIGNING_KEY    what ssh-keygen -Y sign gets with -f: a public key file whose private half is in
#                  ssh-agent (a hardware token added with ssh-add -s), or a private key file.
#                  Default: tools/release/release-key.pub
#   GH_REPO        default PureDarwin/PureDarwin
#   PKCS11_MODULE  the PKCS#11 module that holds the Secure Boot key (PDKEY_PKCS11 is the old name). Default:
#                  pdkey-pkcs11.so built from ../pdkey. For a YubiKey (PIV) libykcs11.so, for a TPM libtpm2_pkcs11.so
#   PKCS11_PROVIDER  OpenSSL 3 pkcs11-provider module, default: nixpkgs#pkcs11-provider
#   SBSIGN         systemd-sbsign, default: from nixpkgs#systemd
#   PDKEY_SERIAL   the stick to use when more than one is plugged in (pdkey list shows the serials)
#   OTP_WARN       warn when the stick has fewer lifetime PIN attempts left than this, default 1000
#   SB_KEY_URI     the Secure Boot key on the token,
#                  default pkcs11:token=pdkey;object=pdkey%20secure%20boot%20rsa2048;type=private
#   REMOTE         the public remote the tag goes to at publish, default origin
#   BUILD_REMOTE   the private remote release commits must be on before build-local and tag, default staging
#   BUILD_BRANCH   the branch on BUILD_REMOTE they must be on, default main. A maintenance or emergency release
#                  built from a release branch sets it, e.g. BUILD_REMOTE=origin BUILD_BRANCH=release-2026.12
#
# The Secure Boot image (hydraJobs.sb-unsigned, flake output image-sb-unsigned) is built with its loaders
# unsigned, because the MOK key is on the hardware key and the build cannot reach it. sign-sb builds or
# fetches it at the tag, signs EFI/BOOT/grubx64.efi and grubia32.efi with systemd-sbsign through the token,
# checks them against nix/secureboot/PUREDARWIN.cer, compresses the image under the release name and uploads
# it with its .sha256 to the draft. Run it before sign, so SHA256SUMS covers it.
#
# Signatures are OpenSSH SSHSIG with namespace "puredarwin-release". Users verify with
# tools/release/allowed_signers, which is in the tree and on the docs site.

set -euo pipefail

HYDRA_URL=${HYDRA_URL:-https://hydra.lab004.dev}
HYDRA_PROJECT=${HYDRA_PROJECT:-puredarwin}
HYDRA_JOBSET=${HYDRA_JOBSET:-ci-hydra}
HYDRA_JOB=${HYDRA_JOB:-release-gate}
GH_REPO=${GH_REPO:-PureDarwin/PureDarwin}
REMOTE=${REMOTE:-origin}
# where unreleased work lives: release commits are checked against BUILD_REMOTE/main, because they are not on the
# public REMOTE/main until the release goes out
BUILD_REMOTE=${BUILD_REMOTE:-staging}
BUILD_BRANCH=${BUILD_BRANCH:-main}
NAMESPACE=puredarwin-release
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
SIGNING_KEY=${SIGNING_KEY:-$HERE/release-key.pub}
ALLOWED_SIGNERS=$HERE/allowed_signers
SIGNER_ID=release@puredarwin.org

die() { echo "tag-release: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null || die "$1 is not installed"; }

hydra() {
    # shellcheck disable=SC2086
    curl -fsSL -H 'Accept: application/json' ${HYDRA_CURL:-} "$HYDRA_URL$1"
}

check_version() {
    [[ ${1:-} =~ ^[0-9]{4}\.[0-9]{1,2}(\.[0-9]+)?$ ]] || die "version must look like 2026.12 or 2026.12.1, not '${1:-}'"
}

# the newest finished release-gate build that succeeded, its evaluation, and the git revision of that evaluation
find_rev() {
    need curl; need jq
    local build status evals eval rev
    build=$(hydra "/job/$HYDRA_PROJECT/$HYDRA_JOBSET/$HYDRA_JOB/latest") \
        || die "no succeeded $HYDRA_JOB build in $HYDRA_PROJECT:$HYDRA_JOBSET (or $HYDRA_URL refused the request)"
    status=$(jq -r '.buildstatus' <<<"$build")
    [ "$status" = 0 ] || die "the latest $HYDRA_JOB build has status $status, not 0 (succeeded)"
    evals=$(jq -r '.jobsetevals | max' <<<"$build")
    [ "$evals" != null ] || die "the $HYDRA_JOB build belongs to no evaluation"
    eval=$(hydra "/eval/$evals") || die "cannot read evaluation $evals"
    # a flake jobset records the locked flake URL, a legacy one its git input
    rev=$(jq -r '(try (.flake | capture("[?&]rev=(?<r>[0-9a-f]{40})").r) catch empty), (.jobsetevalinputs // {} | to_entries[] | select(.value.type == "git") | .value.revision)' <<<"$eval" | head -n 1)
    [ -n "$rev" ] || die "evaluation $evals has no git revision"
    echo "$rev $evals $(jq -r '.id' <<<"$build")"
}

cmd_find() {
    read -r rev eval build < <(find_rev)
    echo "revision   $rev"
    echo "evaluation $HYDRA_URL/eval/$eval"
    echo "gate build $HYDRA_URL/build/$build"
}

cmd_tag() {
    local version=$1 rev=${2:-} tag
    check_version "$version"
    need git; need ssh-keygen
    tag=v$version
    if [ -z "$rev" ]; then
        read -r rev eval build < <(find_rev)
        echo "Hydra evaluation $eval passed $HYDRA_JOB (build $build) at $rev"
    else
        echo "using the revision given: $rev (not checked against Hydra)"
    fi
    git rev-parse -q --verify "refs/tags/$tag" >/dev/null && die "$tag already exists"
    git fetch -q "$BUILD_REMOTE"
    git cat-file -e "$rev^{commit}" 2>/dev/null || die "$rev is not in this repository, fetch it first"
    git merge-base --is-ancestor "$rev" "$BUILD_REMOTE/$BUILD_BRANCH" || die "$rev is not on $BUILD_REMOTE/$BUILD_BRANCH"
    [ -f "$SIGNING_KEY" ] || die "no signing key at $SIGNING_KEY"

    echo
    git log -1 --format='  %h %s%n  %an, %ad' "$rev"
    echo
    read -r -p "Make the signed tag $tag at ${rev:0:12} (local only, publish pushes it)? [y/N] " ok
    [ "$ok" = y ] || die "stopped"

    git -c gpg.format=ssh -c user.signingkey="$SIGNING_KEY" \
        tag -s "$tag" "$rev" -m "PureDarwin $version"
    git -c gpg.ssh.allowedSignersFile="$ALLOWED_SIGNERS" verify-tag "$tag"
    report_otp_budget
    # the tag stays local: sending it to the remote is what makes the release public, and that is publish's job,
    # after the announcement
    echo "tagged $tag locally, not on $REMOTE yet. Next: $0 draft $version"
}

# token_open asks the passphrase once and writes an OpenSSL config that reaches the token through
# pkcs11-provider, token_close destroys both. The PIN file lives in a private directory in /dev/shm, never on disk
TOKEN_DIR=
token_open() {
    local pin
    [ -n "$TOKEN_DIR" ] && return 0
    TOKEN_DIR=$(mktemp -d /dev/shm/pdkey.XXXXXX)
    chmod 700 "$TOKEN_DIR"
    read -r -s -p "pdkey passphrase: " pin; echo
    ( umask 077; printf '%s' "$pin" > "$TOKEN_DIR/pin" )
    pin=
    cat > "$TOKEN_DIR/openssl.cnf" <<EOF
openssl_conf = openssl_init
[openssl_init]
providers = provider_sect
[provider_sect]
default = default_sect
pkcs11 = pkcs11_sect
[default_sect]
activate = 1
[pkcs11_sect]
module = $PKCS11_PROVIDER
pkcs11-module-path = $PDKEY_PKCS11
pkcs11-module-token-pin = file:$TOKEN_DIR/pin
activate = 1
EOF
}
token_close() {
    [ -n "$TOKEN_DIR" ] || return 0
    rm -rf "$TOKEN_DIR"
    TOKEN_DIR=
}
with_token() {
    token_open
    OPENSSL_CONF=$TOKEN_DIR/openssl.cnf "$@"
}

# signs one loader: through the token, or with SB_KEY_FILE, a PEM private key, for testing the steps without one
sb_sign() {
    if [ -n "${SB_KEY_FILE:-}" ]; then
        "$SBSIGN" sign --private-key="$SB_KEY_FILE" --certificate="$3" --output="$2" "$1"
    else
        with_token "$SBSIGN" sign --private-key-source=provider:pkcs11 --private-key="$SB_KEY_URI" \
            --certificate="$3" --output="$2" "$1"
    fi
}

# signs the loaders on the ESP of an unsigned Secure Boot image in place: sign_sb_image IMAGE CERT.der
sign_sb_image() {
    local image=$1 work f esp signed=0
    work=$(mktemp -d)
    # one passphrase for every loader, the PIN file goes when this function returns
    trap token_close RETURN
    openssl x509 -inform DER -in "$2" -out "$work/mok.pem"
    # the ESP is the first partition, at 1 MiB in every PureDarwin image
    esp="$image@@1048576"
    for f in grubx64.efi grubia32.efi; do
        mcopy -n -i "$esp" "::/EFI/BOOT/$f" "$work/$f" 2>/dev/null || continue
        if sbverify --cert "$work/mok.pem" "$work/$f" >/dev/null 2>&1; then
            rm -rf "$work"
            die "$f is already signed, this is not an image-sb-unsigned image"
        fi
        echo "signing $f (a button-mode stick blinks: press its button)"
        sb_sign "$work/$f" "$work/$f.signed" "$work/mok.pem"
        sbverify --cert "$work/mok.pem" "$work/$f.signed"
        mcopy -o -i "$esp" "$work/$f.signed" "::/EFI/BOOT/$f"
        signed=$((signed + 1))
    done
    rm -rf "$work"
    [ "$signed" -gt 0 ] || die "no loader found on the image's ESP"
    echo "signed $signed loader(s)"
}

sb_tools() {
    local top=$1
    need nix; need mcopy; need sbverify; need openssl
    if [ -z "${SB_KEY_FILE:-}" ]; then
        PDKEY_PKCS11=${PKCS11_MODULE:-${PDKEY_PKCS11:-$(nix build --no-link --print-out-paths "$top/../pdkey#pdkey-host")/lib/pdkey-pkcs11.so}}
        PKCS11_PROVIDER=${PKCS11_PROVIDER:-$(nix build --no-link --print-out-paths nixpkgs#pkcs11-provider)/lib/ossl-modules/pkcs11.so}
        [ -r "$PDKEY_PKCS11" ] || die "no PKCS#11 module at $PDKEY_PKCS11, set PKCS11_MODULE"
        [ -r "$PKCS11_PROVIDER" ] || die "no pkcs11-provider at $PKCS11_PROVIDER, set PKCS11_PROVIDER"
    fi
    SBSIGN=${SBSIGN:-$(nix build --no-link --print-out-paths nixpkgs#systemd.out)/lib/systemd/systemd-sbsign}
    # with two sticks plugged in, token=pdkey alone is ambiguous: PDKEY_SERIAL names the one to use
    SB_KEY_URI=${SB_KEY_URI:-pkcs11:token=pdkey${PDKEY_SERIAL:+;serial=$PDKEY_SERIAL};object=pdkey%20secure%20boot%20rsa2048;type=private}
}

cmd_sign_sb() {
    local version=$1 tag top rev dir img name wayland
    check_version "$version"
    need gh; need zstd
    tag=v$version
    top=$(git rev-parse --show-toplevel)
    rev=$(git rev-parse "refs/tags/$tag^{commit}") || die "no tag $tag, run: $0 tag $version"
    [ -f "$top/nix/secureboot/PUREDARWIN.cer" ] || die "no nix/secureboot/PUREDARWIN.cer, the release MOK certificate"
    [ "$(gh release view "$tag" -R "$GH_REPO" --json isDraft -q .isDraft)" = true ] || die "$tag is not a draft release"
    sb_tools "$top"

    # the release file name follows the wayland image's: same version, date, time and commit
    wayland=$(gh release view "$tag" -R "$GH_REPO" --json assets -q '.assets[].name' | grep -E '^puredarwin-wayland-.*\.img\.zst$' | head -n 1)
    [ -n "$wayland" ] || die "the draft has no puredarwin-wayland image to take the release name from"
    name=${wayland/puredarwin-wayland-/puredarwin-sb-}
    name=${name%.zst}

    dir=$(mktemp -d)
    trap "rm -rf '$dir'" EXIT
    echo "building the unsigned Secure Boot image at ${rev:0:12} (from the Hydra cache when it has it)"
    img=$(nix build --no-link --print-out-paths "git+file://$top?rev=$rev&submodules=1#image-sb-unsigned")
    cp "$(find "$img" -maxdepth 1 -name '*.img' | head -n 1)" "$dir/$name"
    chmod u+w "$dir/$name"
    sign_sb_image "$dir/$name" "$top/nix/secureboot/PUREDARWIN.cer"
    zstd -T0 -19 --long -q "$dir/$name" -o "$dir/$name.zst"
    (cd "$dir" && sha256sum "$name.zst" > "$name.zst.sha256")
    gh release upload "$tag" -R "$GH_REPO" --clobber "$dir/$name.zst" "$dir/$name.zst.sha256"
    report_otp_budget
    echo "uploaded $name.zst. Next: $0 sign $version"
}

# signs a local unsigned Secure Boot image in place, outside a release: sign-sb-image IMAGE [CERT.der]
cmd_sign_sb_image() {
    local top
    top=$(git rev-parse --show-toplevel)
    [ -f "${1:-}" ] || die "usage: $0 sign-sb-image IMAGE [CERT.der]"
    sb_tools "$top"
    sign_sb_image "$1" "${2:-$top/nix/secureboot/PUREDARWIN.cer}"
}

# the stick's lifetime PIN attempt budget: every unlock burns one OTP bit, and in passphrase mode every signature
# is an unlock. Printed after each signing step, with a warning when it runs low. Read with the pdkey CLI as the
# user running the release: Hydra never touches the stick
OTP_WARN=${OTP_WARN:-1000}
report_otp_budget() {
    local left
    command -v pdkey >/dev/null || { echo "(pdkey CLI not on PATH, OTP budget not checked)"; return 0; }
    left=$(pdkey status 2>/dev/null | sed -n 's/^OTP counter: *\([0-9]*\) PIN attempts left.*/\1/p')
    if [ -z "$left" ]; then
        echo "(could not read the stick's OTP budget)"
    elif [ "$left" -lt "$OTP_WARN" ]; then
        echo "WARNING: the stick has $left lifetime PIN attempts left. Plan a replacement stick (import from the backup stick)."
    else
        echo "OTP budget: $left lifetime PIN attempts left on the stick."
    fi
}

# ---- local release build, no Hydra ----
# the release files of VERSION live under OUT_ROOT/release-VERSION, one out-link per job (also GC roots), with
# REV in rev.txt so draft can check the tag points at what was built
OUT_ROOT=${OUT_ROOT:-$HOME/puredarwin-worktrees/out}

cmd_build_local() {
    local version=$1 rev=${2:-} top dir flake targets t
    check_version "$version"
    need nix; need git
    [ -n "$rev" ] || die "usage: $0 build-local VERSION REV (the commit to release, full or short hash)"
    top=$(git rev-parse --show-toplevel)
    rev=$(git rev-parse --verify "$rev^{commit}") || die "$rev is not a commit here"
    git fetch -q "$BUILD_REMOTE"
    git merge-base --is-ancestor "$rev" "$BUILD_REMOTE/$BUILD_BRANCH" || die "$rev is not on $BUILD_REMOTE/$BUILD_BRANCH"
    dir=$OUT_ROOT/release-$version
    mkdir -p "$dir"
    echo "$rev" > "$dir/rev.txt"
    flake="git+file://$top?rev=$rev&submodules=1"
    targets=$(nix eval --json "$flake#hydraJobs.release" --apply builtins.attrNames | tr -d '[]"' | tr ',' ' ')
    echo "building release $version at ${rev:0:12} on $(hostname): $targets sources-tarball"
    # one job at a time keeps the machine usable, every out-link is a GC root until publish
    for t in $targets; do
        nix build --max-jobs "${MAX_JOBS:-2}" -o "$dir/$t" "$flake#hydraJobs.release.$t"
    done
    nix build --max-jobs "${MAX_JOBS:-2}" -o "$dir/sources-tarball" "$flake#hydraJobs.sources-tarball"
    # the Secure Boot image is signed by sign-sb, which builds it at the tag; building it here warms the store
    nix build --max-jobs "${MAX_JOBS:-2}" -o "$dir/sb-unsigned" "$flake#image-sb-unsigned" \
        || echo "(no image-sb-unsigned at this revision, skipping)"
    ls -l "$dir"/*/puredarwin-* 2>/dev/null || true
    echo "built. Next: $0 tag $version $rev, then $0 draft $version"
}

cmd_draft() {
    local version=$1 tag dir rev tagrev files=()
    check_version "$version"
    need gh; need git
    tag=v$version
    dir=$OUT_ROOT/release-$version
    [ -f "$dir/rev.txt" ] || die "no local build for $version, run: $0 build-local $version REV"
    rev=$(cat "$dir/rev.txt")
    tagrev=$(git rev-parse "refs/tags/$tag^{commit}") || die "no tag $tag, run: $0 tag $version $rev"
    [ "$tagrev" = "$rev" ] || die "$tag is at ${tagrev:0:12} but the local build is of ${rev:0:12}"
    gh release view "$tag" -R "$GH_REPO" >/dev/null 2>&1 && die "a release $tag already exists on $GH_REPO"
    mapfile -t files < <(find -L "$dir" -mindepth 2 -maxdepth 2 -type f -name 'puredarwin-*' \
        \( -name '*.zst' -o -name '*.sha256' \) ! -path '*/sb-unsigned/*' | sort)
    [ "${#files[@]}" -gt 0 ] || die "no release files under $dir"
    printf '%s\n' "${files[@]##*/}" | grep -q -- '-sources\.tar\.zst$' || die "no sources tarball, no release without it"
    printf '  %s\n' "${files[@]##*/}"
    read -r -p "Create the draft $tag on $GH_REPO with these ${#files[@]} files? [y/N] " ok
    [ "$ok" = y ] || die "stopped"
    # a draft is visible only to people with access to the repository. It names the branch, not the commit, because
    # the commit is not in the public repository yet: the signed tag sent at publish decides what it points at
    gh release create "$tag" -R "$GH_REPO" --draft --target main --title "$tag" \
        --notes "PureDarwin $tag. The GPL and LGPL sources are in the sources tarball." "${files[@]}"
    echo "draft created. Next: $0 sign-sb $version, then $0 sign $version"
}

cmd_sign() {
    local version=$1 tag dir
    check_version "$version"
    need gh; need ssh-keygen; need sha256sum
    tag=v$version
    [ "$(gh release view "$tag" -R "$GH_REPO" --json isDraft -q .isDraft)" = true ] \
        || die "$tag is not a draft release (already published, or the workflow has not finished)"
    dir=$(mktemp -d)
    trap "rm -rf '$dir'" EXIT
    gh release download "$tag" -R "$GH_REPO" -D "$dir" -p '*.sha256'
    ls "$dir"/*.sha256 >/dev/null 2>&1 || die "the draft has no .sha256 files"
    ls "$dir"/puredarwin-*-sources.tar.zst.sha256 >/dev/null 2>&1 || die "the draft has no sources tarball, no release without it"
    # one line per file, in name order, the same format sha256sum -c reads
    (cd "$dir" && cat ./*.sha256 | sort -k2 > SHA256SUMS)
    # the draft's own assets must be exactly the files SHA256SUMS names, plus the .sha256 files
    gh release view "$tag" -R "$GH_REPO" --json assets -q '.assets[].name' | grep -v -e '\.sha256$' -e '^SHA256SUMS' | sort > "$dir/assets"
    awk '{print $2}' "$dir/SHA256SUMS" | sed 's/^\*//' | sort > "$dir/listed"
    diff -u "$dir/listed" "$dir/assets" || die "the draft's files and its checksums do not match"
    echo "SHA256SUMS:"; cat "$dir/SHA256SUMS"
    ssh-keygen -Y sign -n "$NAMESPACE" -f "$SIGNING_KEY" "$dir/SHA256SUMS"
    ssh-keygen -Y verify -n "$NAMESPACE" -f "$ALLOWED_SIGNERS" -I "$SIGNER_ID" \
        -s "$dir/SHA256SUMS.sig" < "$dir/SHA256SUMS"
    gh release upload "$tag" -R "$GH_REPO" --clobber "$dir/SHA256SUMS" "$dir/SHA256SUMS.sig"
    report_otp_budget
    echo "signed. Check the draft, then run: $0 publish $version"
}

cmd_publish() {
    local version=$1 tag
    check_version "$version"
    need gh
    tag=v$version
    gh release view "$tag" -R "$GH_REPO" --json assets -q '.assets[].name' | grep -qx 'SHA256SUMS.sig' \
        || die "$tag has no SHA256SUMS.sig, run: $0 sign $version"
    git rev-parse -q --verify "refs/tags/$tag" >/dev/null || die "no local tag $tag, run: $0 tag $version REV"
    git -c gpg.ssh.allowedSignersFile="$ALLOWED_SIGNERS" verify-tag "$tag" || die "$tag does not verify"
    git fetch -q "$REMOTE"
    git merge-base --is-ancestor "$(git rev-parse "refs/tags/$tag^{commit}")" "$REMOTE/main" \
        || die "the $tag commit is not on $REMOTE/main yet: put main on $REMOTE first, then publish"
    echo "This makes $tag public: it sends the signed tag to $REMOTE and publishes the release."
    echo "Do it after the announcement is up."
    read -r -p "Publish $tag now? [y/N] " ok
    [ "$ok" = y ] || die "stopped"
    # the signed tag first, so the release attaches to it rather than GitHub making an unsigned one
    git push "$REMOTE" "refs/tags/$tag"
    gh release edit "$tag" -R "$GH_REPO" --draft=false --latest
    echo "published $tag."
}

# what the docs tell users to run in the directory with their download
cmd_verify() {
    local version=$1 dir=${2:-.}
    check_version "$version"
    need ssh-keygen; need sha256sum
    ssh-keygen -Y verify -n "$NAMESPACE" -f "$ALLOWED_SIGNERS" -I "$SIGNER_ID" \
        -s "$dir/SHA256SUMS.sig" < "$dir/SHA256SUMS"
    (cd "$dir" && sha256sum -c --ignore-missing SHA256SUMS)
}

case ${1:-} in
    find) cmd_find ;;
    tag) shift; cmd_tag "$@" ;;
    build-local) shift; cmd_build_local "$@" ;;
    draft) shift; cmd_draft "$@" ;;
    sign-sb) shift; cmd_sign_sb "$@" ;;
    sign-sb-image) shift; cmd_sign_sb_image "$@" ;;
    sign) shift; cmd_sign "$@" ;;
    publish) shift; cmd_publish "$@" ;;
    verify) shift; cmd_verify "$@" ;;
    *) sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
