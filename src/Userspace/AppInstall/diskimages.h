// diskimages.h - the messages hdiutil and diskimagesd exchange
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef DISKIMAGES_H
#define DISKIMAGES_H

#define kDIServiceName "org.puredarwin.diskimagesd"

// every request carries an op, the reply carries error (an errno) or the result
#define kDIKeyOp "op"
#define kDIKeyError "error"
#define kDIKeyMessage "message"

// attach: fd, path (shown by info), readwrite, reply disks [{bsd, content, leaf}]
#define kDIOpAttach "attach"
#define kDIKeyFD "fd"
#define kDIKeyPath "path"
#define kDIKeyReadWrite "readwrite"
#define kDIKeyDisks "disks"
#define kDIKeyBSD "bsd"
#define kDIKeyContent "content"
#define kDIKeyLeaf "leaf"

// detach: disk (whole BSD name), force
#define kDIOpDetach "detach"
#define kDIKeyDisk "disk"
#define kDIKeyForce "force"

// info: reply images [{disk, path, owner}]
#define kDIOpInfo "info"
#define kDIKeyImages "images"
#define kDIKeyOwner "owner"

#endif
