// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// USB Attached SCSI (UAS) over SuperSpeed streams. Included at the end of RavynXHCIPort.cpp.
//
// Off unless the boot-arg pdxhci_uas=1 is set, then used when the drive offers it. pdxhci_uasq=N (1..32, default: all the drive offers) is the number of commands the drive may
// hold at once. Each command has a tag, which is also its stream id, and its own status, data-in and data-out
// ring, so commands complete in any order. A transport error (not a SCSI error) stops the pipes, resets the
// port and leaves the drive in bulk-only mode until the next boot: the caller's retry goes that way.
//
// USB Attached SCSI r1.0 (T10/2095), xHCI 1.2 4.12 (streams).

#define UAS_PROTOCOL            0x62
#define UAS_DESC_PIPE_USAGE     0x24
enum { kUASPipeCmd = 0, kUASPipeStatus, kUASPipeIn, kUASPipeOut, kUASPipes };
#define UAS_IU_COMMAND          0x01
#define UAS_IU_SENSE            0x03
#define kUASMaxTags             32
#define kUASStatusBytes         112     // sense IU header (16) and 96 bytes of sense
#define kUASStatusOffset        64      // in a tag's IU buffer, after the command IU
#define kUASTimeoutMs           30000

struct UASPipeDesc { UInt8 ep; UInt16 maxPkt; UInt8 burst; UInt8 streams; /* log2, 0 none */ };
struct UASDesc { bool found; UInt8 alt; UASPipeDesc pipe[kUASPipes]; };

struct UASRing {
    IOBufferMemoryDescriptor *mem;
    volatile XHCITRB         *trb;
    UInt32                    enqueue;
    UInt8                     cycle;
};

struct UASTag {
    bool                      busy;
    UASRing                   ring[kUASPipes];      // status, data in, data out (the command ring is the device's)
    volatile bool             done[kUASPipes];
    UInt8                     cc[kUASPipes];
    UInt32                    residual[kUASPipes];
    UInt64                    evTRB[kUASPipes];
    IOBufferMemoryDescriptor *iu;                   // command IU, then status IU
    IOBufferMemoryDescriptor *bounce;               // only for buffers that cannot be mapped
    IODMACommand             *dma;
    RavynXferSeg              seg[kMaxTDTRBs];
    PDXferTRBSpan             span[kMaxTDTRBs];
};

struct UASDevice {
    UInt32                    slotId, mscIndex, ntags, inflight;
    bool                      broken, dead;
    UInt8                     dci[kUASPipes], ep[kUASPipes];
    UASRing                   cmd;
    IOBufferMemoryDescriptor *streamCtx[kUASPipes]; // stream context arrays of the three streamed pipes
    UASTag                   *tag[kUASMaxTags + 1]; // by stream id, 0 unused
};

// the UAS alternate setting of the disk's interface, with its four pipes told apart by their usage descriptors
static void uasParse(const uint8_t *cfg, UInt32 total, UInt8 iface, UASDesc *out)
{
    bzero(out, sizeof(*out));
    bool in = false;
    UASPipeDesc cur = {};
    bool haveEp = false;
    for (UInt32 off = 0; off + 2 <= total; ) {
        UInt8 len = cfg[off], type = cfg[off + 1];
        if (len < 2 || off + len > total) break;
        if (type == 4 && len >= sizeof(USBInterfaceDescriptor)) {
            const USBInterfaceDescriptor *ifd = (const USBInterfaceDescriptor *)(cfg + off);
            in = ifd->bInterfaceNumber == iface && ifd->bInterfaceClass == USB_IF_CLASS_MASS_STORAGE &&
                 ifd->bInterfaceSubClass == USB_IF_SUBCLASS_SCSI && ifd->bInterfaceProtocol == UAS_PROTOCOL;
            if (in) out->alt = ifd->bAlternateSetting;
            haveEp = false;
        } else if (in && type == 5 && len >= sizeof(USBEndpointDescriptor)) {
            const USBEndpointDescriptor *epd = (const USBEndpointDescriptor *)(cfg + off);
            bzero(&cur, sizeof(cur));
            cur.ep = epd->bEndpointAddress;
            cur.maxPkt = epd->wMaxPacketSize;
            haveEp = true;
        } else if (in && haveEp && type == 0x30 && len >= 6) {
            cur.burst = cfg[off + 2] & 0xf;
            cur.streams = cfg[off + 3] & 0x1f;
        } else if (in && haveEp && type == UAS_DESC_PIPE_USAGE && len >= 4) {
            UInt8 id = cfg[off + 2];        // 1 command, 2 status, 3 data in, 4 data out
            bool wantIn = id == 2 || id == 3;
            if (id >= 1 && id <= 4 && !!(cur.ep & USB_EP_DIR_IN) == wantIn) out->pipe[id - 1] = cur;
            haveEp = false;
        }
        off += len;
    }
    out->found = true;
    for (int k = 0; k < kUASPipes; k++)
        if (!out->pipe[k].ep || (k != kUASPipeCmd && !out->pipe[k].streams)) out->found = false;
}

bool RavynXHCIPort::uasAllocRing(UASRing *r)
{
    if (!allocRing(&r->mem, &r->trb, kRingTRBs)) return false;
    r->enqueue = 0;
    r->cycle = 1;
    r->trb[kRingTRBs - 1].param = r->mem->getPhysicalAddress();
    r->trb[kRingTRBs - 1].control = TRB_SET_TYPE(TRB_TYPE_LINK) | TRB_TC | TRB_CYCLE;
    dmaFlush(&r->trb[kRingTRBs - 1], sizeof(XHCITRB));
    return true;
}

void RavynXHCIPort::uasFree(UASDevice *u)
{
    if (!u) return;
    for (UInt32 t = 1; t <= kUASMaxTags; t++) {
        UASTag *g = u->tag[t];
        if (!g) continue;
        for (int k = 1; k < kUASPipes; k++)
            if (g->ring[k].mem) g->ring[k].mem->release();
        if (g->iu) g->iu->release();
        if (g->bounce) g->bounce->release();
        if (g->dma) g->dma->release();
        IOFree(g, sizeof(*g));
    }
    for (int k = 0; k < kUASPipes; k++)
        if (u->streamCtx[k]) u->streamCtx[k]->release();
    if (u->cmd.mem) u->cmd.mem->release();
    IOFree(u, sizeof(*u));
}

// Switch the interface to its UAS setting and set up the four endpoints. false leaves the drive for bulk-only
bool RavynXHCIPort::uasStart(UInt32 slotId, UInt8 iface, const uint8_t *cfg, UInt32 total, UInt32 speed)
{
    UInt32 on = 0;
    PE_parse_boot_argn("pdxhci_uas", &on, sizeof(on));
    if (!on) return false;
    UASDesc d;
    uasParse(cfg, total, iface, &d);
    UInt32 maxPSA = (capRead32(XHCI_HCCPARAMS1) >> 12) & 0xf;
    if (!d.found || speed < 4 || !maxPSA || !fUASLock) {
        XHCI_Log("uas: slot %u not used (setting %d, speed %u, controller streams %u)", slotId, d.found, speed, maxPSA);
        return false;
    }

    UInt32 tags = kUASMaxTags;
    PE_parse_boot_argn("pdxhci_uasq", &tags, sizeof(tags));
    if (tags < 1) tags = 1;
    if (tags > kUASMaxTags) tags = kUASMaxTags;
    for (int k = 1; k < kUASPipes; k++) {
        // two stream ids stay unused, as Linux does: a drive with 32 streams gets 30 commands
        UInt32 have = d.pipe[k].streams >= 5 ? kUASMaxTags : (1U << d.pipe[k].streams);
        have = have > 2 ? have - 2 : 1;
        if (tags > have) tags = have;
    }
    // the stream context array holds 2^(p+1) entries, entry 0 reserved
    UInt32 p = 1;
    while ((1U << (p + 1)) <= tags && p < 5) p++;
    if (p > maxPSA) p = maxPSA;
    if (tags > (1U << (p + 1)) - 1) tags = (1U << (p + 1)) - 1;

    UASDevice *u = (UASDevice *)IOMalloc(sizeof(UASDevice));
    if (!u) return false;
    bzero(u, sizeof(*u));
    u->slotId = slotId;
    u->ntags = tags;
    for (int k = 0; k < kUASPipes; k++) {
        u->ep[k] = d.pipe[k].ep & USB_EP_ADDR_MASK;
        u->dci[k] = (UInt8)(u->ep[k] * 2 + ((d.pipe[k].ep & USB_EP_DIR_IN) ? 1 : 0));
    }

    bool ok = uasAllocRing(&u->cmd);
    for (UInt32 t = 1; ok && t <= tags; t++) {
        UASTag *g = (UASTag *)IOMalloc(sizeof(UASTag));
        if (!g) { ok = false; break; }
        bzero(g, sizeof(*g));
        u->tag[t] = g;
        for (int k = 1; ok && k < kUASPipes; k++) ok = uasAllocRing(&g->ring[k]);
        g->iu = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
            kUASStatusOffset + kUASStatusBytes, fDMAMask);
        ok = ok && g->iu;
    }
    for (int k = 1; ok && k < kUASPipes; k++) {
        UInt32 bytes = (1U << (p + 1)) * 16;
        u->streamCtx[k] = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut, bytes < 4096 ? 4096 : bytes, fDMAMask);
        if (!u->streamCtx[k]) { ok = false; break; }
        UInt64 *sc = (UInt64 *)u->streamCtx[k]->getBytesNoCopy();
        bzero(sc, u->streamCtx[k]->getLength());
        // stream context type 1 (primary ring) and the ring's cycle state in the low bits
        for (UInt32 t = 1; t <= tags; t++)
            sc[t * 2] = u->tag[t]->ring[k].mem->getPhysicalAddress() | (1U << 1) | 1;
        dmaFlush(sc, u->streamCtx[k]->getLength());
    }
    if (!ok) {
        uasFree(u);
        return false;
    }

    USBSetupPacket setIf = { 0x01, 0x0B /* SET_INTERFACE */, d.alt, iface, 0 };
    if (!controlTransfer(slotId, setIf, NULL, 0, false)) {
        XHCI_Log("uas: slot %u SET_INTERFACE %u failed", slotId, d.alt);
        uasFree(u);
        return false;
    }

    SlotResources &sr = fSlots[slotId];
    void *ic = sr.inputCtxMem->getBytesNoCopy();
    bzero(ic, inputCtxBytes());
    inputCtl(ic)->addFlags = 1U;
    UInt32 maxDCI = 1;
    for (int k = 0; k < kUASPipes; k++) {
        inputCtl(ic)->addFlags |= 1U << u->dci[k];
        if (u->dci[k] > maxDCI) maxDCI = u->dci[k];
    }
    void *dc = sr.deviceCtxMem->getBytesNoCopy();
    *inputSlot(ic) = *deviceSlot(dc);
    inputSlot(ic)->dword0 = (inputSlot(ic)->dword0 & ~((UInt32)0x1F << SLOT_CTX_ENTRIES_SHIFT)) |
                            (maxDCI << SLOT_CTX_ENTRIES_SHIFT);
    for (int k = 0; k < kUASPipes; k++) {
        UInt32 type = (d.pipe[k].ep & USB_EP_DIR_IN) ? EP_TYPE_BULK_IN : EP_TYPE_BULK_OUT;
        XHCIEndpointContext *e = inputEp(ic, u->dci[k]);
        e->dword1 = EP_CTX_CERR(3) | (type << EP_CTX_TYPE_SHIFT) | ((UInt32)d.pipe[k].burst << 8) |
                    ((UInt32)d.pipe[k].maxPkt << EP_CTX_MAXPKT_SHIFT);
        e->avgTrbLen_maxEsitLo = 3072;
        if (k == kUASPipeCmd) {
            e->trDequeuePtr = u->cmd.mem->getPhysicalAddress() | 1;
        } else {
            e->dword0 = (p << 10) /* MaxPStreams */ | (1U << 15) /* linear stream array */;
            e->trDequeuePtr = u->streamCtx[k]->getPhysicalAddress();
        }
    }
    UInt8 cc = 0;
    UInt32 slotOut = 0;
    if (!doCommand(sr.inputCtxMem->getPhysicalAddress(), 0,
                   TRB_SET_TYPE(TRB_TYPE_CONFIGURE_EP) | TRB_SET_SLOT(slotId), &cc, &slotOut, 1000) ||
        cc != TRB_CC_SUCCESS) {
        XHCI_Log("uas: slot %u Configure Endpoint failed cc=%u, using bulk-only", slotId, cc);
        USBSetupPacket back = { 0x01, 0x0B, 0, iface, 0 };
        controlTransfer(slotId, back, NULL, 0, false);
        uasFree(u);
        return false;
    }

    IOLockLock(fEventLock);
    fUAS[slotId] = u;
    IOLockUnlock(fEventLock);
    XHCI_Log("uas: slot %u in use, setting %u, %u command(s) at once", slotId, d.alt, tags);
    return true;
}

// called by serviceEventRing with fEventLock held
void RavynXHCIPort::uasEvent(UInt32 slot, UInt32 dci, UInt64 trb, UInt32 status)
{
    UASDevice *u = fUAS[slot];
    UInt32 cc = TRB_CC(status);
    int k = 0;
    while (k < kUASPipes && u->dci[k] != dci) k++;
    if (k == kUASPipes) return;
    if (k == kUASPipeCmd) {
        if (cc != TRB_CC_SUCCESS) {
            XHCI_Log("uas: command pipe cc=%u", cc);
            u->broken = true;
        }
        return;
    }
    for (UInt32 t = 1; t <= u->ntags; t++) {
        UASTag *g = u->tag[t];
        UInt64 base = g->ring[k].mem->getPhysicalAddress();
        if (trb < base || trb >= base + kRingTRBs * sizeof(XHCITRB)) continue;
        // a short packet in the middle of a TD reports once more for its last TRB: the first one counts
        if (!g->done[k]) {
            g->cc[k] = (UInt8)cc;
            g->residual[k] = status & 0xffffff;
            g->evTRB[k] = trb;
            g->done[k] = true;
        }
        return;
    }
    // Stopped events after a Stop Endpoint carry no ring of ours
}

// one TD over the runs in g->seg, its TRBs noted in g->span. returns the number of TRBs
UInt32 RavynXHCIPort::uasQueueTD(UASRing *r, UInt32 nseg, UInt32 len, UInt32 maxPkt, bool in,
                                 const RavynXferSeg *segs, PDXferTRBSpan *span)
{
    UInt32 packets = maxPkt ? (len + maxPkt - 1) / maxPkt : 0;
    UInt32 offset = 0, i = 0, inSeg = 0, n = 0;
    while (offset < len && i < nseg) {
        UInt64 addr = segs[i].addr + inSeg;
        UInt32 chunk = segs[i].len - inSeg;
        UInt32 boundary = kMaxTRBTransferBytes - (UInt32)(addr & (kMaxTRBTransferBytes - 1));
        if (chunk > boundary) chunk = boundary;
        if (chunk > len - offset) chunk = len - offset;
        inSeg += chunk;
        if (inSeg == segs[i].len) { i++; inSeg = 0; }
        bool last = offset + chunk >= len;
        UInt32 left = (!last && maxPkt) ? packets - (offset + chunk) / maxPkt : 0;
        if (span) { span[n].idx = r->enqueue; span[n].off = offset; span[n].len = chunk; }
        n++;
        pushTRB(r->trb, r->enqueue, r->cycle, kRingTRBs, addr, chunk | TRB_TD_SIZE(left > 31 ? 31 : left),
                TRB_SET_TYPE(TRB_TYPE_NORMAL) | (last ? TRB_IOC : TRB_CH) | (in ? TRB_ISP : 0));
        offset += chunk;
    }
    return n;
}

// stop all four pipes, so the controller no longer touches any buffer. false: it may still
bool RavynXHCIPort::uasStopPipes(UASDevice *u)
{
    bool ok = true;
    for (int k = 0; k < kUASPipes; k++) {
        UInt8 cc = 0;
        UInt32 slotOut = 0;
        if (!doCommand(0, 0, TRB_SET_TYPE(TRB_TYPE_STOP_EP) | TRB_SET_SLOT(u->slotId) | TRB_SET_EP(u->dci[k]),
                       &cc, &slotOut, 1000) ||
            // 11 slot not enabled, 12 endpoint not enabled: an unplugged drive's slot, no DMA is left
            (cc != TRB_CC_SUCCESS && cc != TRB_CC_CONTEXT_STATE && cc != 11 && cc != 12))
            ok = false;
    }
    return ok;
}

// the unplugged or torn down device: wait for its commands to leave, then free it
void RavynXHCIPort::uasTeardown(UInt32 slotId)
{
    if (!fUASLock) return;
    IOLockLock(fUASLock);
    UASDevice *u = fUAS[slotId];
    if (!u) {
        IOLockUnlock(fUASLock);
        return;
    }
    u->dead = u->broken = true;
    while (u->inflight) {
        IOLockUnlock(fUASLock);
        IOSleep(2);
        IOLockLock(fUASLock);
    }
    IOLockLock(fEventLock);
    fUAS[slotId] = NULL;
    IOLockUnlock(fEventLock);
    IOLockUnlock(fUASLock);
    uasFree(u);
}

// The last command out of a broken device: reset the port, which puts the drive back in bulk-only mode
void RavynXHCIPort::uasRecover(UASDevice *u)
{
    XHCI_Log("uas: slot %u transport error, resetting the port, bulk-only until the next boot", u->slotId);
    while (!u->dead && !IOLockTryLock(fMSCLock))
        IOSleep(1);
    if (!u->dead) {
        // a drive without a bulk-only setting has nothing to fall back to
        if (fMSC[u->mscIndex].bulkInEp && !botPortReset(u->mscIndex))
            XHCI_Log("uas: slot %u port reset failed", u->slotId);
        IOLockUnlock(fMSCLock);
    }
    IOLockLock(fUASLock);
    u->inflight--;
    bool mine = !u->dead;       // a teardown that started meanwhile frees it
    if (mine) {
        IOLockLock(fEventLock);
        fUAS[u->slotId] = NULL;
        IOLockUnlock(fEventLock);
    }
    IOLockUnlock(fUASLock);
    if (mine) uasFree(u);
}

// Runs one SCSI command over UAS. false: the slot is not (or no longer) a UAS device, use bulk-only
bool RavynXHCIPort::uasTransfer(UInt32 slotId, const void *cdb, UInt8 cdbLen, UInt32 dataLen, bool dataIn,
                                IOMemoryDescriptor *buffer, UInt64 bufOff, bool allowShort, IOReturn *result)
{
    if (!fUASLock || slotId >= 64 || !fUAS[slotId]) return false;

    // take a tag
    UASDevice *u;
    UInt32 t = 0;
    IOLockLock(fUASLock);
    for (;;) {
        u = fUAS[slotId];
        if (!u) {
            IOLockUnlock(fUASLock);
            return false;
        }
        if (!u->broken) {
            for (t = 1; t <= u->ntags && u->tag[t]->busy; t++) {}
            if (t <= u->ntags) break;
        }
        // no tag free, or the port is being reset
        IOLockUnlock(fUASLock);
        IOSleep(u->broken ? 5 : 1);
        IOLockLock(fUASLock);
    }
    UASTag *g = u->tag[t];
    g->busy = true;
    u->inflight++;
    for (int i = 0; i < 16; i++)
        if (fMSC[i].valid && fMSC[i].slotId == slotId) u->mscIndex = i;
    IOLockUnlock(fUASLock);

    const int dp = dataIn ? kUASPipeIn : kUASPipeOut;
    IOReturn ret = kIOReturnSuccess;
    bool transportError = false, mapped = false, leaked = false;
    UInt32 nseg = 0, nspan = 0;

    if (dataLen) {
        mapped = buffer && mapClientSegs(g->dma, buffer, bufOff, dataLen, dataIn, g->seg, &nseg);
        if (!mapped) {
            if (g->bounce && g->bounce->getLength() < dataLen) { g->bounce->release(); g->bounce = NULL; }
            if (!g->bounce)
                g->bounce = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
                    kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
                    dataLen < 4096 ? 4096 : dataLen, fDMAMask);
            if (!g->bounce) ret = kIOReturnNoMemory;
            else {
                if (!dataIn && buffer) buffer->readBytes(bufOff, g->bounce->getBytesNoCopy(), dataLen);
                dmaFlush(g->bounce->getBytesNoCopy(), dataLen);
                g->seg[0].addr = g->bounce->getPhysicalAddress();
                g->seg[0].len = dataLen;
                nseg = 1;
            }
        }
    }

    if (ret == kIOReturnSuccess) {
        uint8_t *iu = (uint8_t *)g->iu->getBytesNoCopy();
        bzero(iu, kUASStatusOffset + kUASStatusBytes);
        iu[0] = UAS_IU_COMMAND;
        iu[2] = (uint8_t)(t >> 8);
        iu[3] = (uint8_t)t;
        memcpy(iu + 16, cdb, cdbLen > 16 ? 16 : cdbLen);
        dmaFlush(iu, kUASStatusOffset + kUASStatusBytes);
        for (int k = 0; k < kUASPipes; k++) g->done[k] = false;

        // status and data are queued before the command, the drive may answer at once
        RavynXferSeg s = { g->iu->getPhysicalAddress() + kUASStatusOffset, kUASStatusBytes };
        uasQueueTD(&g->ring[kUASPipeStatus], 1, kUASStatusBytes, 1024, true, &s, NULL);
        ringDoorbell(slotId, u->dci[kUASPipeStatus] | (t << 16));
        if (dataLen) {
            void *dc = fSlots[slotId].deviceCtxMem->getBytesNoCopy();
            dmaFlush(deviceEp(dc, u->dci[dp]), sizeof(XHCIEndpointContext));
            UInt32 maxPkt = (deviceEp(dc, u->dci[dp])->dword1 >> EP_CTX_MAXPKT_SHIFT) & 0xffff;
            nspan = uasQueueTD(&g->ring[dp], nseg, dataLen, maxPkt, dataIn, g->seg, g->span);
            ringDoorbell(slotId, u->dci[dp] | (t << 16));
        }
        s.addr = g->iu->getPhysicalAddress();
        s.len = 32;
        IOLockLock(fUASLock);
        uasQueueTD(&u->cmd, 1, 32, 1024, false, &s, NULL);
        ringDoorbell(slotId, u->dci[kUASPipeCmd]);
        IOLockUnlock(fUASLock);

        // the status IU ends the command, the data TD's event may come before or after it
        uint64_t since = mach_absolute_time(), deadline, rering, reringAfter;
        clock_interval_to_deadline(kUASTimeoutMs, kMillisecondScale, &deadline);
        nanoseconds_to_absolutetime(50 * NSEC_PER_MSEC, &reringAfter);
        rering = since + reringAfter;
        for (;;) {
            UInt32 generation = eventGeneration();
            serviceEventRing();
            if (u->broken) { transportError = true; break; }
            if (g->done[kUASPipeStatus]) {
                if (g->cc[kUASPipeStatus] != TRB_CC_SUCCESS && g->cc[kUASPipeStatus] != TRB_CC_SHORT_PACKET) {
                    transportError = true;
                    break;
                }
                dmaFlush(iu + kUASStatusOffset, kUASStatusBytes);
                if (!dataLen || g->done[dp] || iu[kUASStatusOffset + 6] != 0) break;
            }
            uint64_t now = mach_absolute_time();
            if (now >= deadline) {
                XHCI_Log("uas: tag %u op %02x timed out (status %d data %d)", t, iu[16],
                         g->done[kUASPipeStatus], dataLen ? g->done[dp] : -1);
                transportError = true;
                break;
            }
            if (now >= rering) {
                if (!g->done[kUASPipeStatus]) ringDoorbell(slotId, u->dci[kUASPipeStatus] | (t << 16));
                if (dataLen && !g->done[dp]) ringDoorbell(slotId, u->dci[dp] | (t << 16));
                rering = now + reringAfter;
            }
            sleepForEvent(generation, deadline < rering ? deadline : rering, since);
        }

        if (!transportError) {
            const uint8_t *st = iu + kUASStatusOffset;
            if (st[0] != UAS_IU_SENSE || st[2] != (uint8_t)(t >> 8) || st[3] != (uint8_t)t) {
                XHCI_Log("uas: tag %u answered with IU %02x for tag %u", t, st[0], (st[2] << 8) | st[3]);
                transportError = true;
            } else if (dataLen && g->done[dp] && g->cc[dp] != TRB_CC_SUCCESS && g->cc[dp] != TRB_CC_SHORT_PACKET) {
                XHCI_Log("uas: tag %u data cc=%u", t, g->cc[dp]);
                transportError = true;
            } else if (st[6] != 0) {
                // a SCSI error. A data TD the drive never used is still queued on this stream: a reset is the
                // one way to take it back that is safe with other commands running
                XHCI_Log("uas: op %02x status %02x sense key %x asc %02x/%02x", iu[16], st[6], st[18] & 0xf,
                         st[28], st[29]);
                // BUSY and TASK SET FULL are not errors: the caller sends the command again
                ret = st[6] == 0x08 || st[6] == 0x28 ? kIOReturnBusy : kIOReturnIOError;
                if (dataLen && !g->done[dp]) {
                    if (!uasStopPipes(u)) leaked = true;
                    else {
                        // move this stream past the abandoned TD, then let every other stream run again
                        UInt64 deq = g->ring[dp].mem->getPhysicalAddress() +
                                     (UInt64)g->ring[dp].enqueue * sizeof(XHCITRB);
                        UInt8 cc = 0;
                        UInt32 slotOut = 0;
                        if (!doCommand(deq | (1U << 1) | g->ring[dp].cycle, t << 16,
                                       TRB_SET_TYPE(TRB_TYPE_SET_TR_DEQUEUE) | TRB_SET_SLOT(slotId) |
                                       TRB_SET_EP(u->dci[dp]), &cc, &slotOut, 1000) || cc != TRB_CC_SUCCESS)
                            transportError = true;
                        ringDoorbell(slotId, u->dci[kUASPipeCmd]);
                        for (UInt32 o = 1; o <= u->ntags; o++)
                            if (u->tag[o]->busy)
                                for (int k = 1; k < kUASPipes; k++)
                                    ringDoorbell(slotId, u->dci[k] | (o << 16));
                    }
                }
            } else if (dataLen) {
                UInt32 actual = dataLen;
                UInt64 base = g->ring[dp].mem->getPhysicalAddress();
                UInt32 idx = (UInt32)((g->evTRB[dp] - base) / sizeof(XHCITRB));
                for (UInt32 i = 0; i < nspan; i++)
                    if (g->span[i].idx == idx) {
                        actual = g->span[i].off +
                                 (g->residual[dp] < g->span[i].len ? g->span[i].len - g->residual[dp] : 0);
                        break;
                    }
                if (actual != dataLen && !allowShort) {
                    XHCI_Log("uas: op %02x moved %u of %u bytes", iu[16], actual, dataLen);
                    ret = kIOReturnUnderrun;
                }
                if (!mapped && dataIn && buffer) {
                    dmaFlush(g->bounce->getBytesNoCopy(), dataLen);
                    buffer->writeBytes(bufOff, g->bounce->getBytesNoCopy(), actual);
                }
            }
        }
    }

    if (transportError) {
        ret = kIOReturnIOError;
        IOLockLock(fUASLock);
        u->broken = true;
        IOLockUnlock(fUASLock);
        if (!uasStopPipes(u)) leaked = true;
    }
    // the mapping is always closed: the caller completes its buffer next, which panics on an open one. Pages the
    // controller may still write are wired once more and never given back
    if (mapped) {
        g->dma->clearMemoryDescriptor(true);
        if (leaked) {
            buffer->retain();
            buffer->prepare();
        }
    } else if (leaked) {
        g->bounce = NULL;
    }

    *result = ret;
    IOLockLock(fUASLock);
    g->busy = false;
    bool recover = u->broken && !u->dead && u->inflight == 1;
    if (!recover) u->inflight--;
    IOLockUnlock(fUASLock);
    if (recover) uasRecover(u);
    return true;
}

UInt32 RavynXHCIPort::diskDepth(UInt32 slotId)
{
    UInt32 n = 1;
    if (fUASLock && slotId < 64) {
        IOLockLock(fUASLock);
        if (fUAS[slotId]) n = fUAS[slotId]->ntags;
        IOLockUnlock(fUASLock);
    }
    return n;
}
