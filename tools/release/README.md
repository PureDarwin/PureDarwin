# Releasing PureDarwin

How a release gets built, signed and published, and how to sign with your own hardware key.
`tag-release.sh` does the work, and its header lists every setting.

## The flow

A release is built locally, kept private until the announcement, and made public in one step.

    tools/release/tag-release.sh build-local 2026.12 REV   # every release file at REV, on this machine
    tools/release/tag-release.sh tag 2026.12 REV           # signed tag, local only
    tools/release/tag-release.sh draft 2026.12             # private draft release on GitHub
    tools/release/tag-release.sh sign-sb 2026.12           # signs the Secure Boot image (MOK holder only)
    tools/release/tag-release.sh sign 2026.12              # SHA256SUMS and SHA256SUMS.sig
    # the announcement goes up, main goes to the public remote
    tools/release/tag-release.sh publish 2026.12           # sends the signed tag and publishes

REV must be on `staging/main` for build-local and tag. publish refuses until it is on the
public `origin/main` too. Nothing is built on Hydra or GitHub Actions while a release is private,
so nothing shows up in a public cache before the announcement.

After each signing step the script prints how many PIN attempts the pdkey stick has left in its
life. Plan a replacement stick if it warns.

## What gets signed, and with which key

| What | Key | Checked with |
|---|---|---|
| The git tag | a release signer's SSH key | `git verify-tag` with `allowed_signers` |
| `SHA256SUMS` | a release signer's SSH key | `ssh-keygen -Y verify -n puredarwin-release` with `allowed_signers` |
| The Secure Boot loaders | the MOK key behind `nix/secureboot/PUREDARWIN.cer` | users' firmware, through shim |

`allowed_signers` can list more than one key. Every line uses the principal
`release@puredarwin.org` and the namespace `puredarwin-release`, so users always verify against
the same name, whoever signed.

Secure Boot is different. Machines trust the one certificate users enrolled, so only the holder
of that MOK key can sign Secure Boot images. A second signer would need a second certificate,
and every Secure Boot user would have to enroll it. For now the MOK key stays on the
maintainer's pdkey sticks.

## Signing with pdkey

pdkey is what I use and what the tooling is built around: an RP2350 stick whose firmware is
small enough to audit all the way down. See https://github.com/PureDarwin/pdkey, an A4 stepping
is recommended, older steppings work as cold spares. The module is a PKCS#11 module, so:

    eval "$(ssh-agent -P '/nix/store/*')"
    ssh-add -s /path/to/pdkey-pkcs11.so
    SIGNING_KEY=tools/release/release-key.pub tools/release/tag-release.sh sign 2026.12
    ssh-add -e /path/to/pdkey-pkcs11.so

With more than one stick plugged in, set `PDKEY_SERIAL` to the one to use (`pdkey list` shows
them).

## Signing with a YubiKey or a TPM

The signing chain is plain OpenSSH and PKCS#11, so other hardware keys work for the tag and
`SHA256SUMS`. I'd still rather release signers use a pdkey stick, since it's a standalone key just
for PureDarwin and runs headless on a build box, but both are supported.

**YubiKey, FIDO2 (simplest).** Needs YubiKey firmware 5.2.3 or newer for Ed25519.

    ssh-keygen -t ed25519-sk -O resident -O verify-required -O application=ssh:puredarwin-release \
        -C "release@puredarwin.org" -f ~/.ssh/puredarwin-release
    SIGNING_KEY=~/.ssh/puredarwin-release tools/release/tag-release.sh sign 2026.12

The file `~/.ssh/puredarwin-release` is only a handle, the key never leaves the YubiKey. Every
signature asks for a touch, and `verify-required` makes it ask for the FIDO2 PIN too.

**YubiKey, PIV.** Uses Yubico's PKCS#11 module from yubico-piv-tool:

    eval "$(ssh-agent -P '/nix/store/*,/usr/lib*/*')"
    ssh-add -s /path/to/libykcs11.so
    ssh-add -L          # your public key, for allowed_signers

**TPM.** Uses tpm2-pkcs11. Create a token and an ECC P-256 key with `tpm2_ptool`, then:

    ssh-add -s /path/to/libtpm2_pkcs11.so
    ssh-add -L

A TPM key lives in one machine, so it only suits a signer who always releases from that machine.

**Adding your key.** Only I add keys to `allowed_signers`, and only keys I've agreed to. Send me
your public key line and I'll add it myself. If I see anyone adding a key to it without my
permission, in a commit, a pull request or anywhere else, they're banned from contributing to
PureDarwin, without further notice.

The line looks like this:

    release@puredarwin.org namespaces="puredarwin-release" <key type> <base64 key>

and is committed before the first release you sign. A key that stops being used keeps its line
with a `valid-before="YYYYMMDD"` option, so releases it signed still verify.

**Secure Boot with another key.** `PKCS11_MODULE` points `sign-sb` at any PKCS#11 module, such as
`libykcs11.so`, and `SB_KEY_URI` at the key. That only helps if the key is the MOK key users
enrolled, see above.
