/*
 * pd_cdsa_signing.cpp - the one signing entry the validation side links to
 *
 * Signing is not built here, it needs the CMS timestamp support. signerutils.cpp still
 * names SecCodeSigner::returnDetachedSignature, which has nothing to return a signature to.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include "CodeSigner.h"
#include <security_utilities/errors.h>

namespace Security {
namespace CodeSigning {

void SecCodeSigner::returnDetachedSignature(BlobCore *blob, Signer &signer)
{
    MacOSError::throwMe(errSecCSUnimplemented);
}

}
}
