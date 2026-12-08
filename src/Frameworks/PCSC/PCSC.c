// PCSC.c - the smart card API on a system with no readers: contexts work, nothing is ever attached
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Contexts are real handles, so a client can establish, validate and release them. The reader list is
// always empty and there is no card to connect to, the errors are the ones pcsc-lite and macOS return
// for that. No PC/SC daemon and no reader drivers are provided.

#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t LONG;
typedef uint32_t DWORD;
typedef LONG SCARDCONTEXT, SCARDHANDLE;
typedef const char *LPCSTR;
typedef char *LPSTR;
typedef const void *LPCVOID;
typedef void *LPVOID;
typedef uint8_t BYTE;
typedef const BYTE *LPCBYTE;
typedef BYTE *LPBYTE;
typedef DWORD *LPDWORD;
typedef SCARDCONTEXT *LPSCARDCONTEXT;
typedef SCARDHANDLE *LPSCARDHANDLE;

typedef struct {
    DWORD dwProtocol;
    DWORD cbPciLength;
} SCARD_IO_REQUEST;

typedef struct {
    const char *szReader;
    void *pvUserData;
    DWORD dwCurrentState;
    DWORD dwEventState;
    DWORD cbAtr;
    unsigned char rgbAtr[33];
} __attribute__((packed)) SCARD_READERSTATE;

#define SCARD_S_SUCCESS 0
#define SCARD_E_INVALID_HANDLE ((LONG)0x80100003)
#define SCARD_E_INVALID_PARAMETER ((LONG)0x80100004)
#define SCARD_E_UNKNOWN_READER ((LONG)0x80100009)
#define SCARD_E_TIMEOUT ((LONG)0x8010000A)
#define SCARD_E_INVALID_VALUE ((LONG)0x80100011)
#define SCARD_E_NO_SERVICE ((LONG)0x8010001D)
#define SCARD_E_NO_READERS_AVAILABLE ((LONG)0x8010002E)
#define SCARD_E_CANCELLED ((LONG)0x80100002)
#define SCARD_STATE_UNKNOWN 0x0004
#define SCARD_STATE_IGNORE 0x0001
#define SCARD_STATE_CHANGED 0x0002

// the protocol control blocks clients pass to SCardTransmit
const SCARD_IO_REQUEST g_rgSCardT0Pci = { 1, sizeof(SCARD_IO_REQUEST) };
const SCARD_IO_REQUEST g_rgSCardT1Pci = { 2, sizeof(SCARD_IO_REQUEST) };
const SCARD_IO_REQUEST g_rgSCardRawPci = { 4, sizeof(SCARD_IO_REQUEST) };

#define MAX_CONTEXTS 64
static SCARDCONTEXT sContexts[MAX_CONTEXTS];
static SCARDCONTEXT sNext = 0x10000;
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;

static int findContext(SCARDCONTEXT c)
{
    for (int i = 0; i < MAX_CONTEXTS; i++) {
        if (sContexts[i] == c && c != 0)
            return i;
    }
    return -1;
}

LONG SCardEstablishContext(DWORD dwScope, LPCVOID pvReserved1, LPCVOID pvReserved2, LPSCARDCONTEXT phContext)
{
    if (phContext == NULL)
        return SCARD_E_INVALID_PARAMETER;
    if (dwScope > 3)
        return SCARD_E_INVALID_VALUE;
    LONG err = SCARD_E_NO_SERVICE;
    pthread_mutex_lock(&sLock);
    for (int i = 0; i < MAX_CONTEXTS; i++) {
        if (sContexts[i] == 0) {
            sContexts[i] = ++sNext;
            *phContext = sContexts[i];
            err = SCARD_S_SUCCESS;
            break;
        }
    }
    pthread_mutex_unlock(&sLock);
    return err;
}

LONG SCardReleaseContext(SCARDCONTEXT hContext)
{
    LONG err = SCARD_E_INVALID_HANDLE;
    pthread_mutex_lock(&sLock);
    int i = findContext(hContext);
    if (i >= 0) {
        sContexts[i] = 0;
        err = SCARD_S_SUCCESS;
    }
    pthread_mutex_unlock(&sLock);
    return err;
}

LONG SCardIsValidContext(SCARDCONTEXT hContext)
{
    pthread_mutex_lock(&sLock);
    LONG err = findContext(hContext) >= 0 ? SCARD_S_SUCCESS : SCARD_E_INVALID_HANDLE;
    pthread_mutex_unlock(&sLock);
    return err;
}

LONG SCardListReaders(SCARDCONTEXT hContext, LPCSTR mszGroups, LPSTR mszReaders, LPDWORD pcchReaders)
{
    LONG err = SCardIsValidContext(hContext);
    if (err != SCARD_S_SUCCESS)
        return err;
    if (pcchReaders == NULL)
        return SCARD_E_INVALID_PARAMETER;
    *pcchReaders = 0;
    return SCARD_E_NO_READERS_AVAILABLE;
}

// the default group only: with the readers it would hold, none
LONG SCardListReaderGroups(SCARDCONTEXT hContext, LPSTR mszGroups, LPDWORD pcchGroups)
{
    static const char groups[] = "SCard$DefaultReaders\0";
    LONG err = SCardIsValidContext(hContext);
    if (err != SCARD_S_SUCCESS)
        return err;
    if (pcchGroups == NULL)
        return SCARD_E_INVALID_PARAMETER;
    if (mszGroups != NULL && *pcchGroups >= sizeof(groups))
        memcpy(mszGroups, groups, sizeof(groups));
    *pcchGroups = sizeof(groups);
    return SCARD_S_SUCCESS;
}

LONG SCardFreeMemory(SCARDCONTEXT hContext, LPCVOID pvMem)
{
    return SCardIsValidContext(hContext);
}

LONG SCardConnect(SCARDCONTEXT hContext, LPCSTR szReader, DWORD dwShareMode, DWORD dwPreferredProtocols, LPSCARDHANDLE phCard,
                  LPDWORD pdwActiveProtocol)
{
    LONG err = SCardIsValidContext(hContext);
    return err != SCARD_S_SUCCESS ? err : SCARD_E_UNKNOWN_READER;
}

// no handle is ever handed out, so every call that takes one rejects it
LONG SCardReconnect(SCARDHANDLE hCard, DWORD dwShareMode, DWORD dwPreferredProtocols, DWORD dwInitialization,
                    LPDWORD pdwActiveProtocol)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardDisconnect(SCARDHANDLE hCard, DWORD dwDisposition)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardBeginTransaction(SCARDHANDLE hCard)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardEndTransaction(SCARDHANDLE hCard, DWORD dwDisposition)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardStatus(SCARDHANDLE hCard, LPSTR szReaderName, LPDWORD pcchReaderLen, LPDWORD pdwState, LPDWORD pdwProtocol, LPBYTE pbAtr,
                 LPDWORD pcbAtrLen)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardTransmit(SCARDHANDLE hCard, const SCARD_IO_REQUEST *pioSendPci, LPCBYTE pbSendBuffer, DWORD cbSendLength,
                   SCARD_IO_REQUEST *pioRecvPci, LPBYTE pbRecvBuffer, LPDWORD pcbRecvLength)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardControl(SCARDHANDLE hCard, DWORD dwControlCode, LPCVOID pbSendBuffer, DWORD cbSendLength, LPVOID pbRecvBuffer,
                  DWORD cbRecvLength, LPDWORD lpBytesReturned)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardGetAttrib(SCARDHANDLE hCard, DWORD dwAttrId, LPBYTE pbAttr, LPDWORD pcbAttrLen)
{
    return SCARD_E_INVALID_HANDLE;
}

LONG SCardSetAttrib(SCARDHANDLE hCard, DWORD dwAttrId, LPCBYTE pbAttr, DWORD cbAttrLen)
{
    return SCARD_E_INVALID_HANDLE;
}

// every named reader is unknown: it is flagged and the call fails, an empty list just times out
LONG SCardGetStatusChange(SCARDCONTEXT hContext, DWORD dwTimeout, SCARD_READERSTATE *rgReaderStates, DWORD cReaders)
{
    LONG err = SCardIsValidContext(hContext);
    if (err != SCARD_S_SUCCESS)
        return err;
    for (DWORD i = 0; i < cReaders; i++) {
        rgReaderStates[i].dwEventState = SCARD_STATE_UNKNOWN | SCARD_STATE_CHANGED;
        rgReaderStates[i].cbAtr = 0;
    }
    return cReaders ? SCARD_E_UNKNOWN_READER : SCARD_E_TIMEOUT;
}

LONG SCardCancel(SCARDCONTEXT hContext)
{
    return SCardIsValidContext(hContext);
}
