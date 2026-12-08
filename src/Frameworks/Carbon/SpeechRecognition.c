// SpeechRecognition.c - the Speech Recognition Manager with no recognizer: opening the system fails, so apps go without
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// the calls Chess makes, from its binds. Every call returns an error before touching its arguments,
// so the argument lists are left out
typedef short OSErr;

// kSRNotAvailable in the Speech Recognition Manager's error range
#define SR_NOT_AVAILABLE ((OSErr)-5100)

#define SR_UNAVAILABLE(name) OSErr name(void) { return SR_NOT_AVAILABLE; }
SR_UNAVAILABLE(SROpenRecognitionSystem)
SR_UNAVAILABLE(SRNewRecognizer)
SR_UNAVAILABLE(SRNewLanguageModel)
SR_UNAVAILABLE(SRNewPath)
SR_UNAVAILABLE(SRAddText)
SR_UNAVAILABLE(SRAddLanguageObject)
SR_UNAVAILABLE(SREmptyLanguageObject)
SR_UNAVAILABLE(SRSetLanguageModel)
SR_UNAVAILABLE(SRSetProperty)
SR_UNAVAILABLE(SRGetProperty)
SR_UNAVAILABLE(SRCountItems)
SR_UNAVAILABLE(SRGetIndexedItem)
SR_UNAVAILABLE(SRStartListening)
SR_UNAVAILABLE(SRStopListening)
SR_UNAVAILABLE(SRReleaseObject)
SR_UNAVAILABLE(SRCloseRecognitionSystem)
