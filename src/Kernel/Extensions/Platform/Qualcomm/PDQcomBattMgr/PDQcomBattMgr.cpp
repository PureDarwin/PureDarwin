// PDQcomBattMgr.cpp - battery and power source over glink for the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The message layout follows openbsd sys/dev/fdt/qcpas.c (ISC) and the x1e80100 observations.

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>

#include "PDQcomBattMgr.h"
#include "PDQcomGlink.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomBattMgr, IOService);
OSDefineMetaClassAndStructors(PDQcomBattMgrSource, IOPMPowerSource);

enum {
	kOwnerBattery = 0x800a,
	kTypeRequest = 1,
	kTypeNotify = 2,
	kOpStatus = 0x1,
	kOpRegister = 0x4,
	kOpNotify = 0x7,
	kOpInfo = 0x9,

	kNotifyStatus = 0x80,
	kNotifyInfo = 0x81,
	kNotifyBatProperty = 0x30,
	kNotifyUsbProperty = 0x32,
	kNotifyWlsProperty = 0x34,

	kHeaderLen = 12,
	kRegisterWords = 4,
	kStatusLen = kHeaderLen + 7 * 4,

	// offsets in the info payload, after the header
	kInfoDesign = 4,
	kInfoFull = 8,
	kInfoTech = 12,
	kInfoLow = 20,
	kInfoWarn = 24,
	kInfoCycles = 28,
	kInfoModel = 68,
	kInfoSerial = 196,
	kInfoType = 324,
	kInfoOem = 452,
	kInfoChemistry = 580,
	kInfoDate = 716,
	kStringLen = 128,

	kStateDischarging = 1u << 0,
	kStateCharging = 1u << 1,
	kStateCritical = 1u << 2,
	kPowerExternal = 1u << 0,

	kPollMs = 30000,
	kRequestMs = 2000,
	kTimeoutsAbsent = 3,
	kTimeUnknown = 0xffff,
};

static const char kChannel[] = "PMIC_RTR_ADSP_APPS";

static bool
compatHas(OSData *compat, const char *want)
{
	const char *c = compat != NULL ? (const char *)compat->getBytesNoCopy() : NULL;

	for (size_t off = 0; c != NULL && off < compat->getLength(); off += strlen(c + off) + 1) {
		if (strcmp(c + off, want) == 0)
			return true;
	}
	return false;
}

static uint32_t
word(const uint8_t *p, uint32_t off)
{
	uint32_t v;

	memcpy(&v, p + off, sizeof(v));
	return v;
}

// A string field is text that ends with a zero byte. A leading length byte is skipped.
static bool
fieldString(const uint8_t *f, char *out, uint32_t cap)
{
	uint32_t start = 0, n = 0;

	if (f[0] != 0 && f[0] < 0x20 && f[0] < kStringLen)
		start = 1;
	while (start + n < kStringLen && f[start + n] != 0 && n + 1 < cap) {
		if (f[start + n] < 0x20 || f[start + n] > 0x7e)
			return false;
		out[n] = (char)f[start + n];
		n++;
	}
	out[n] = '\0';
	return n != 0;
}

// the text of a field for the log, or its first bytes in hex when it is not text
static void
fieldLog(const uint8_t *f, char *out, uint32_t cap)
{
	if (fieldString(f, out, cap))
		return;
	snprintf(out, cap, "hex");
	for (uint32_t i = 0; i < 8 && strlen(out) + 3 < cap; i++)
		snprintf(out + strlen(out), cap - strlen(out), " %02x", f[i]);
}

void
PDQcomBattMgrSource::setNumber(const char *key, uint64_t value)
{
	const OSSymbol *k = OSSymbol::withCString(key);
	OSNumber *n = OSNumber::withNumber(value, 64);

	if (k != NULL && n != NULL)
		setPSProperty(k, n);
	OSSafeReleaseNULL(n);
	OSSafeReleaseNULL(k);
}

void
PDQcomBattMgrSource::setBool(const char *key, bool value)
{
	const OSSymbol *k = OSSymbol::withCString(key);

	if (k != NULL)
		setPSProperty(k, value ? kOSBooleanTrue : kOSBooleanFalse);
	OSSafeReleaseNULL(k);
}

void
PDQcomBattMgrSource::setString(const char *key, const char *value)
{
	const OSSymbol *k = OSSymbol::withCString(key);
	OSSymbol *v = const_cast<OSSymbol *>(OSSymbol::withCString(value));

	if (k != NULL && v != NULL)
		setPSProperty(k, v);
	OSSafeReleaseNULL(v);
	OSSafeReleaseNULL(k);
}

void
PDQcomBattMgrSource::setPresent(bool present)
{
	setBatteryInstalled(present);
}

void
PDQcomBattMgrSource::publishInfo(const PDBattInfo *info)
{
	setPresent(true);
	setCycleCount(info->cycles);
	// the adsp gives energy in mWh and no pack voltage, so these stay in mWh
	setNumber("DesignCapacityMWh", info->design);
	setNumber("LastFullCapacityMWh", info->full);
	if (info->model[0] != '\0') {
		OSSymbol *s = const_cast<OSSymbol *>(OSSymbol::withCString(info->model));

		setModel(s);
		OSSafeReleaseNULL(s);
		setString(kIOPMDeviceNameKey, info->model);
	}
	if (info->serial[0] != '\0') {
		OSSymbol *s = const_cast<OSSymbol *>(OSSymbol::withCString(info->serial));

		setSerial(s);
		OSSafeReleaseNULL(s);
	}
	if (info->manufacturer[0] != '\0') {
		OSSymbol *s = const_cast<OSSymbol *>(OSSymbol::withCString(info->manufacturer));

		setManufacturer(s);
		OSSafeReleaseNULL(s);
	}
	// packed as in the smart battery specification: years since 1980, month, day
	uint32_t year = info->date >> 16, month = (info->date >> 8) & 0xff, day = info->date & 0xff;
	if (year >= 1980 && year < 2108 && month >= 1 && month <= 12 && day >= 1 && day <= 31)
		setNumber(kIOPMPSManufactureDateKey, ((year - 1980) << 9) | (month << 5) | day);
}

// CurrentCapacity is a percent of the last full energy and MaxCapacity is 100, as on Apple silicon.
void
PDQcomBattMgrSource::publishStatus(const PDBattInfo *info, const PDBattStatus *st)
{
	uint64_t pct = (uint64_t)st->energy * 100 / info->full;
	bool external = (st->power & kPowerExternal) != 0;
	bool charging = (st->state & kStateCharging) != 0;
	bool discharging = (st->state & kStateDischarging) != 0;
	uint32_t absRate = st->rate < 0 ? (uint32_t)-st->rate : (uint32_t)st->rate;
	int time = kTimeUnknown;

	if (pct > 100)
		pct = 100;
	setPresent(true);
	setExternalConnected(external);
	setIsCharging(charging);
	setAtCriticalLevel((st->state & kStateCritical) != 0);
	setBool(kIOPMFullyChargedKey, external && !charging && !discharging && st->energy >= info->full);
	setCurrentCapacity((unsigned)pct);
	setMaxCapacity(100);
	setVoltage(st->mv);
	// mA is mW * 1000 / mV, and the sign follows the energy flow
	setAmperage(st->mv != 0 ? (int)((int64_t)st->rate * 1000 / (int64_t)st->mv) : 0);
	setNumber(kIOPMPSBatteryTemperatureKey, st->temp);
	setNumber("CurrentCapacityMWh", st->energy);
	if (absRate != 0 && discharging)
		time = (int)((uint64_t)st->energy * 60 / absRate);
	else if (absRate != 0 && charging)
		time = (int)((uint64_t)(st->energy < info->full ? info->full - st->energy : 0) * 60 / absRate);
	else if (external && !charging && !discharging)
		time = 0;
	setTimeRemaining(time);
}

void
PDQcomBattMgrSource::commit(void)
{
	updateStatus();
}

static void
workerEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomBattMgr *>(arg)->worker();
}

bool
PDQcomBattMgr::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	// the platform expert can replace the root compatible, the board's own list stays in pd,board-compatible
	bool x1e = root != NULL && (compatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    compatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	fLock = IOLockAlloc();
	fSource = OSTypeAlloc(PDQcomBattMgrSource);
	if (fLock == NULL || fSource == NULL || !fSource->init())
		return false;
	if (kernel_thread_start(workerEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomBattMgr::free(void)
{
	if (fLock != NULL)
		IOLockFree(fLock);
	OSSafeReleaseNULL(fSource);
	super::free();
}

// Runs on the glink poll thread, so it only copies and sets flags.
void
PDQcomBattMgr::receive(const uint8_t *data, uint32_t len)
{
	uint32_t owner, type, op;

	if (len < kHeaderLen)
		return;
	owner = word(data, 0);
	type = word(data, 4);
	op = word(data, 8);
	if (owner != kOwnerBattery)
		return;

	IOLockLock(fLock);
	if (type == kTypeRequest && fExpecting && op == fExpectOp && len <= kRespMax) {
		memcpy(fResp, data, len);
		fRespLen = len;
		fRespReady = true;
		fExpecting = false;
	} else if (type == kTypeNotify && op == kOpNotify && len >= kHeaderLen + 4) {
		switch (word(data, kHeaderLen) & 0xff) {
		case kNotifyInfo:
			fWantInfo = true;
			fWantStatus = true;
			break;
		case kNotifyStatus:
		case kNotifyBatProperty:
		case kNotifyUsbProperty:
		case kNotifyWlsProperty:
			fWantStatus = true;
			break;
		default:
			break;
		}
	}
	IOLockUnlock(fLock);
}

static void
receiveEntry(void *ctx, const uint8_t *data, uint32_t len)
{
	static_cast<PDQcomBattMgr *>(ctx)->receive(data, len);
}

// One request at a time. The response is the one with the same owner, type and opcode.
bool
PDQcomBattMgr::request(uint32_t type, uint32_t op, const void *payload, uint32_t plen, uint32_t timeoutMs)
{
	uint8_t msg[kHeaderLen + 16];
	uint32_t hdr[3] = { kOwnerBattery, type, op };
	bool ok = false;

	if (plen > 16)
		return false;
	memcpy(msg, hdr, sizeof(hdr));
	memcpy(msg + kHeaderLen, payload, plen);

	IOLockLock(fLock);
	fRespReady = false;
	fExpecting = true;
	fExpectOp = op;
	IOLockUnlock(fLock);

	if (fGlink->send(fHandle, msg, kHeaderLen + plen) != kIOReturnSuccess) {
		IOLockLock(fLock);
		fExpecting = false;
		IOLockUnlock(fLock);
		return false;
	}
	for (uint32_t waited = 0; waited < timeoutMs && !ok; waited += 5) {
		IOSleep(5);
		IOLockLock(fLock);
		ok = fRespReady;
		IOLockUnlock(fLock);
	}
	IOLockLock(fLock);
	fExpecting = false;
	IOLockUnlock(fLock);
	return ok;
}

bool
PDQcomBattMgr::readInfo(void)
{
	uint32_t batteryId = 0;
	uint8_t *p;
	PDBattInfo info;
	char oem[48], type[48], chem[48];

	if (!request(kTypeRequest, kOpInfo, &batteryId, sizeof(batteryId), kRequestMs))
		return false;
	IOLockLock(fLock);
	p = fResp + kHeaderLen;
	if (fRespLen < kHeaderLen + kInfoSerial + kStringLen) {
		IOLog("PDQcomBattMgr: static info is %u bytes, too short\n", fRespLen);
		IOLockUnlock(fLock);
		return false;
	}
	bzero(&info, sizeof(info));
	info.design = word(p, kInfoDesign);
	info.full = word(p, kInfoFull);
	info.cycles = word(p, kInfoCycles);
	if (!fieldString(p + kInfoModel, info.model, sizeof(info.model)))
		info.model[0] = '\0';
	if (!fieldString(p + kInfoSerial, info.serial, sizeof(info.serial)))
		info.serial[0] = '\0';
	if (fRespLen < kHeaderLen + kInfoOem + kStringLen || !fieldString(p + kInfoOem, info.manufacturer, sizeof(info.manufacturer)))
		info.manufacturer[0] = '\0';
	IOLog("PDQcomBattMgr: battery model \"%s\" serial \"%s\" design %u mWh last full %u mWh cycles %u\n", info.model,
	    info.serial, info.design, info.full, info.cycles);
	IOLog("PDQcomBattMgr: static info raw: technology %u low %u warning %u\n", word(p, kInfoTech), word(p, kInfoLow),
	    word(p, kInfoWarn));
	if (fRespLen >= kHeaderLen + kInfoDate + 4) {
		info.date = word(p, kInfoDate);
		fieldLog(p + kInfoType, type, sizeof(type));
		fieldLog(p + kInfoOem, oem, sizeof(oem));
		fieldLog(p + kInfoChemistry, chem, sizeof(chem));
		IOLog("PDQcomBattMgr: static info raw: type \"%s\" oem \"%s\" chemistry \"%s\" date word 0x%x\n", type, oem,
		    chem, word(p, kInfoDate));
	}
	IOLockUnlock(fLock);

	if (info.design == 0 || info.full == 0) {
		IOLog("PDQcomBattMgr: static info has no capacity, the battery is not used\n");
		return false;
	}
	fInfo = info;
	fHaveInfo = true;
	return true;
}

void
PDQcomBattMgr::logStatus(const PDBattStatus *st)
{
	const char *state = (st->state & kStateCharging) ? "charging" : (st->state & kStateDischarging) ? "discharging" : "idle";
	int32_t rate = st->rate;

	IOLog("PDQcomBattMgr: %s%s, %u of %u mWh, %d mW, %u mV, %u.%02u C, external %u source %u\n", state,
	    (st->state & kStateCritical) ? " critical" : "", st->energy, fInfo.full, (int)rate, st->mv, st->temp / 100,
	    st->temp % 100, (st->power & kPowerExternal) ? 1 : 0, st->source);
}

bool
PDQcomBattMgr::readStatus(void)
{
	uint32_t batteryId = 0;
	PDBattStatus st;
	bool changed;

	if (!request(kTypeRequest, kOpStatus, &batteryId, sizeof(batteryId), kRequestMs))
		return false;
	IOLockLock(fLock);
	if (fRespLen != kStatusLen) {
		IOLog("PDQcomBattMgr: status is %u bytes, expected %u\n", fRespLen, (unsigned)kStatusLen);
		IOLockUnlock(fLock);
		return false;
	}
	st.state = word(fResp, kHeaderLen);
	st.energy = word(fResp, kHeaderLen + 4);
	st.rate = (int32_t)word(fResp, kHeaderLen + 8);
	st.mv = word(fResp, kHeaderLen + 12);
	st.power = word(fResp, kHeaderLen + 16);
	st.source = word(fResp, kHeaderLen + 20);
	st.temp = word(fResp, kHeaderLen + 24);
	IOLockUnlock(fLock);

	if (!fHaveInfo || st.mv == 0)
		return true;
	changed = !fHaveLast || st.state != fLast.state || st.energy != fLast.energy || st.power != fLast.power ||
	    st.source != fLast.source || st.temp / 100 != fLast.temp / 100;
	if (changed)
		logStatus(&st);
	fLast = st;
	fHaveLast = true;

	fSource->publishInfo(&fInfo);
	fSource->publishStatus(&fInfo, &st);
	fSource->commit();
	if (!fPublished) {
		fPublished = true;
		fSource->attach(this);
		fSource->registerService();
		IOLog("PDQcomBattMgr: power source published\n");
	}
	return true;
}

void
PDQcomBattMgr::worker(void)
{
	uint32_t zeros[kRegisterWords] = { 0, 0, 0, 0 };
	uint32_t slept;

	fGlink = PDQcomGlink::copy(120ULL * NSEC_PER_SEC);
	if (fGlink == NULL) {
		IOLog("PDQcomBattMgr: PDQcomGlink did not appear, stopping\n");
		thread_terminate(current_thread());
		return;
	}
	IOLog("PDQcomBattMgr: opening %s\n", kChannel);
	if (fGlink->open(kChannel, receiveEntry, this, &fHandle) != kIOReturnSuccess) {
		IOLog("PDQcomBattMgr: cannot open %s, stopping\n", kChannel);
		thread_terminate(current_thread());
		return;
	}
	while (!fGlink->isReady(fHandle))
		IOSleep(200);

	// the same two requests Linux sends before it polls
	if (!request(kTypeNotify, kOpRegister, zeros, sizeof(zeros), kRequestMs))
		IOLog("PDQcomBattMgr: no answer to the notification request\n");
	for (unsigned tries = 0; tries < 5 && !readInfo(); tries++)
		IOSleep(2000);

	for (;;) {
		IOLockLock(fLock);
		bool wantInfo = fWantInfo;
		fWantInfo = false;
		fWantStatus = false;
		IOLockUnlock(fLock);

		if (wantInfo || !fHaveInfo)
			readInfo();
		if (readStatus()) {
			fTimeouts = 0;
		} else if (++fTimeouts == kTimeoutsAbsent) {
			IOLog("PDQcomBattMgr: no status from the adsp, the battery is reported as not installed\n");
			if (fPublished) {
				fSource->setPresent(false);
				fSource->commit();
			}
		}

		// a notification or the poll interval ends the wait
		for (slept = 0; slept < kPollMs; slept += 50) {
			bool wake;

			IOSleep(50);
			IOLockLock(fLock);
			wake = fWantStatus || fWantInfo;
			IOLockUnlock(fLock);
			if (wake)
				break;
		}
	}
}
