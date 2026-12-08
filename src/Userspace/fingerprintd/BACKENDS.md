# Fingerprint reader backends

fingerprintd is the one process that talks to a fingerprint reader. It keeps the records in
/var/db/fingerprintd, checks who is asking, asks for the password before an enroll, counts failed
tries and locks fingerprints out after five in a row. A backend drives one kind of reader and knows
nothing of users, records or the socket. The interface is in `fp_backend.h`, and the ControlVault
backend in `backends/controlvault` is a complete example.

## Adding a backend

1. Give the reader's kernel driver a `FingerprintBackend` property naming the backend, in its IOKit
   personality or set on its service. fingerprintd looks the property up in the registry, so no bus
   or device ID goes into the daemon, and a USB, device tree or ACPI driver all work the same way.
2. Fill in `struct fp_caps`: the name (lowercase letters and digits), whether matching happens on
   the chip or on the host, swipe or press, how many samples an enroll takes, and the two sentences
   the user sees (how to touch the reader, and what to do when a sample could not be read).
3. Write `open`, `hello`, `lost` and `close`, and either `enroll` and `verify` for a reader that
   matches on the chip, or `capture` and `match` for one that matches on the host.
4. Add the backend to the list in `fp_backends.c` and its sources to `nix/pkgs/apps/fingerprintd.nix`.
   `fp_test.c` checks that every listed backend fills in what its kind needs.

The rules every backend follows are written at the top of `fp_backend.h`. In short, it opens its
device as root and works without root afterwards. Every wait has a limit and checks for a cancel.
Any doubt is a failure, never a match, and images never leave the backend.

## What fingerprintd gives a backend

For each operation the backend gets a 32-byte machine secret, made once per backend and kept in
`machine.<backend>`, the account's random 20-byte ID, and the device key pinned for it, if any.
A backend whose reader proves itself with a key (the ControlVault one sends an RSA key) reports that
key's hash through `session_pin`. fingerprintd saves the first one and refuses any other from then
on, so the backend returns `FP_R_PIN` when the key differs.

## Readers that match on the host

No backend does this yet, and fingerprintd answers "unavailable" for one until the following is
written. The backend's `capture` returns features for one sample, never an image, and `match`
compares them with a template inside fingerprintd's own process, after it has given up root.
Templates are stored in the user's record, encrypted with AES-128-CBC and authenticated with
HMAC-SHA1 over the backend name, the uid, the finger's label, the IV and the ciphertext. The MAC is
checked before anything is decrypted. The two keys come from `/var/db/fingerprintd/hostkey`, 32
random bytes readable only by `_fingerprintd` (and root). They are held in locked memory, wiped
after use, and never sent over the socket or handed to a backend. A decrypted template is wiped as
soon as `match` returns. The failure count and the lockout apply as they do for readers that match
on the chip.

## The ControlVault backend

The reader matches on the chip. The template never leaves it, and fingerprintd keeps the chip's
4-byte handle. The session's AES key comes from both sides' nonces, and the host's nonce travels
under the reader's RSA key. The protocol's MAC key is a fixed public value, so it adds nothing an
attacker could not recompute. What protects a reply is that it decrypts under the session key, and
against someone who can also send on the USB link that holds only while the RSA key is the reader's
own. The key is therefore pinned the first time a session gets past the key exchange. Before that
first use there is no such protection. Deleting a finger only makes this computer forget it, and the
template stays in the reader's memory.

## ThinkPad X13s reader: open questions

The X13s reader is meant to be the next backend, on the arm64 port. Nothing below is known yet, and
none of it should be guessed:

- Which bus it sits on (USB, and behind which controller, or SPI, I2C or something else).
- Its USB vendor and product ID, or its device tree or ACPI compatible string.
- Whether it matches on the chip or sends features or images to the host.
- Whether it is a swipe or a press sensor, and how many samples an enroll needs.
- Whether it needs pairing, keys or firmware loaded before it answers.
- Whether there is a protocol description that a clean-room implementation may use.
- Whether the arm64 port already has a driver for that bus, or the backend's kext needs one.
