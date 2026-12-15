// PDQcomPDR.cpp - protection domain locator and notifier client for the adsp of the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The locator messages follow github.com/linux-msm/pd-mapper (BSD-3-Clause) and the x1e80100 observations.
// The map files are read with jsmn (jsmn.h, MIT).

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceTreeSupport.h>

extern "C" {
int IODTGetLoaderInfo(const char *key, void **infoAddr, int *infoSize);
void IODTFreeLoaderInfo(const char *key, void *infoAddr, int infoSize);
vm_offset_t ml_static_ptovirt(vm_offset_t paddr);
}

#include "PDQcomPDR.h"

#define super IOService
OSDefineMetaClassAndStructors(PDQcomPDR, IOService);

enum {
	kLocatorService = 64,
	kLocatorVersion = 1,
	kLocatorInstance = 1,
	kLocatorPort = 16387,
	kNotifierService = 66,

	kGetDomainList = 0x21,
	kPfr = 0x24,
	kRegisterListener = 0x20,
	kStateUpdated = 0x22,
	kSetAck = 0x23,

	kStateUp = 0x1fffffff,
	kFileLimit = 64 * 1024,
	kNotifierWaitMs = 60000,
	kRequestMs = 2000,
	kPollMs = 20,
};

static const char *const kMapFiles[] = { "adspr.jsn", "adsps.jsn", "adspua.jsn", "battmgr.jsn", "cdspr.jsn" };
static const char *const kWatched[] = { "msm/adsp/charger_pd", "msm/adsp/audio_pd" };

#define JSMN_STATIC
#include "jsmn.h"

enum { kMaxTokens = 128 };

// the index after token i and everything inside it
static int
skipToken(const jsmntok_t *t, int i)
{
	int next = i + 1;

	for (int left = t[i].size; left > 0; left--)
		next = skipToken(t, next);
	return next;
}

static bool
tokenIs(const char *json, const jsmntok_t *t, const char *s)
{
	size_t n = strlen(s);

	return t->type == JSMN_STRING && (size_t)(t->end - t->start) == n && memcmp(json + t->start, s, n) == 0;
}

// the value token of key in the object at obj, or -1
static int
objectValue(const char *json, const jsmntok_t *t, int obj, const char *key)
{
	int i = obj + 1;

	if (t[obj].type != JSMN_OBJECT)
		return -1;
	for (int k = 0; k < t[obj].size; k++) {
		if (tokenIs(json, &t[i], key))
			return i + 1;
		i = skipToken(t, i);
	}
	return -1;
}

static bool
stringValue(const char *json, const jsmntok_t *t, int obj, const char *key, char *out, size_t cap)
{
	int v = objectValue(json, t, obj, key);
	size_t n;

	if (v < 0 || t[v].type != JSMN_STRING)
		return false;
	n = (size_t)(t[v].end - t[v].start);
	if (n == 0 || n >= cap)
		return false;
	memcpy(out, json + t[v].start, n);
	out[n] = '\0';
	return true;
}

static bool
numberValue(const char *json, const jsmntok_t *t, int obj, const char *key, uint32_t *out)
{
	int v = objectValue(json, t, obj, key);
	uint32_t n = 0;

	if (v < 0 || t[v].type != JSMN_PRIMITIVE || t[v].start == t[v].end)
		return false;
	for (int i = t[v].start; i < t[v].end; i++) {
		if (json[i] < '0' || json[i] > '9')
			return false;
		n = n * 10 + (uint32_t)(json[i] - '0');
	}
	*out = n;
	return true;
}

static const char *
baseName(const char *path)
{
	const char *base = path;

	for (; *path != 0; path++) {
		if (*path == '/')
			base = path + 1;
	}
	return base;
}

void
PDQcomPDR::parseMap(const char *text, uint32_t len, const char *file)
{
	jsmntok_t *t = (jsmntok_t *)IOMallocData(kMaxTokens * sizeof(jsmntok_t));
	jsmn_parser p;
	char soc[16], domain[16], sub[24], name[kNameMax];
	uint32_t instance;
	unsigned added = 0;
	int n, dom, svc;

	if (t == NULL)
		return;
	jsmn_init(&p);
	n = jsmn_parse(&p, text, len, t, kMaxTokens);
	dom = n > 0 ? objectValue(text, t, 0, "sr_domain") : -1;
	svc = n > 0 ? objectValue(text, t, 0, "sr_service") : -1;
	if (dom < 0 || svc < 0 || t[svc].type != JSMN_ARRAY || !stringValue(text, t, dom, "soc", soc, sizeof(soc)) ||
	    !stringValue(text, t, dom, "domain", domain, sizeof(domain)) ||
	    !stringValue(text, t, dom, "subdomain", sub, sizeof(sub)) ||
	    !numberValue(text, t, dom, "qmi_instance_id", &instance)) {
		IOLog("PDQcomPDR: %s has no usable sr_domain (json result %d)\n", file, n);
		IOFreeData(t, kMaxTokens * sizeof(jsmntok_t));
		return;
	}
	snprintf(name, sizeof(name), "%s/%s/%s", soc, domain, sub);

	for (int i = svc + 1, k = 0; k < t[svc].size; k++, i = skipToken(t, i)) {
		char provider[24], service[24];

		if (stringValue(text, t, i, "provider", provider, sizeof(provider)) &&
		    stringValue(text, t, i, "service", service, sizeof(service)) && fMapCount < kMaxMaps) {
			Map *m = &fMaps[fMapCount++];

			snprintf(m->service, sizeof(m->service), "%s/%s", provider, service);
			strlcpy(m->domain, name, sizeof(m->domain));
			m->instance = instance;
			added++;
		}
	}
	IOLog("PDQcomPDR: %s: domain \"%s\" instance %u, %u services\n", file, name, instance, added);
	IOFreeData(t, kMaxTokens * sizeof(jsmntok_t));
}

// The loader keeps each file in memory as Firmware-<file>. The copy is freed with the loader's pages.
bool
PDQcomPDR::loadMap(const char *file)
{
	char key[64];
	void *paddr = NULL;
	int len = 0;
	vm_offset_t va;
	char *buf;

	snprintf(key, sizeof(key), "Firmware-%s", baseName(file));
	if (IODTGetLoaderInfo(key, &paddr, &len) != 0)
		return false;
	va = (len > 0 && len <= kFileLimit) ? ml_static_ptovirt((vm_offset_t)paddr) : 0;
	buf = va != 0 ? (char *)IOMallocData((vm_size_t)len) : NULL;
	if (buf != NULL) {
		memcpy(buf, (const void *)va, (size_t)len);
		parseMap(buf, (uint32_t)len, file);
		IOFreeData(buf, (vm_size_t)len);
	} else {
		IOLog("PDQcomPDR: %s at %p size %d cannot be read\n", key, paddr, len);
	}
	IODTFreeLoaderInfo(key, paddr, len);
	return buf != NULL;
}

// The list holds every domain that offers the service. All of it fits one answer, so the offset is ignored.
void
PDQcomPDR::getDomainList(uint32_t node, uint32_t port, const PDQcomQMIMessage *m)
{
	uint8_t buf[1024], list[768];
	PDQcomQMIEncoder e;
	const uint8_t *name;
	uint32_t nameLen, n = 0, off = 1;

	e.init(buf, sizeof(buf));
	if (!m->find(1, &name, &nameLen)) {
		e.result(1, 2);
		PDQcomQMISend(fQrtr, fLocatorPort, node, port, &e, kPDQcomQMIResponse, m->txn, kGetDomainList);
		return;
	}
	e.result(0, 0);
	for (unsigned i = 0; i < fMapCount; i++) {
		size_t dl = strlen(fMaps[i].domain);

		if (strlen(fMaps[i].service) != nameLen || memcmp(fMaps[i].service, name, nameLen) != 0)
			continue;
		if (off + 1 + dl + 9 > sizeof(list))
			break;
		list[off++] = (uint8_t)dl;
		memcpy(list + off, fMaps[i].domain, dl);
		off += (uint32_t)dl;
		for (unsigned b = 0; b < 4; b++)
			list[off++] = (uint8_t)(fMaps[i].instance >> (8 * b));
		list[off++] = 0;
		for (unsigned b = 0; b < 4; b++)
			list[off++] = 0;
		n++;
	}
	list[0] = (uint8_t)n;
	e.u16(0x10, (uint16_t)n);
	e.u16(0x11, 1);
	if (n != 0)
		e.tlv(0x12, list, off);
	IOLog("PDQcomPDR: domain list for \"%.*s\" from node %u: %u domains\n", (int)nameLen, (const char *)name, node, n);
	PDQcomQMISend(fQrtr, fLocatorPort, node, port, &e, kPDQcomQMIResponse, m->txn, kGetDomainList);
}

void
PDQcomPDR::locatorReceive(uint32_t node, uint32_t port, const uint8_t *data, uint32_t len)
{
	PDQcomQMIMessage m;

	if (!PDQcomQMIMessage::parse(data, len, &m) || m.type != kPDQcomQMIRequest)
		return;
	if (m.msgId == kGetDomainList)
		getDomainList(node, port, &m);
	else if (m.msgId == kPfr)
		IOLog("PDQcomPDR: pfr from node %u port %u\n", node, port);
	else
		IOLog("PDQcomPDR: locator message 0x%x from node %u ignored\n", m.msgId, node);
}

static void
locatorEntry(void *ctx, uint32_t node, uint32_t port, const uint8_t *data, uint32_t len)
{
	static_cast<PDQcomPDR *>(ctx)->locatorReceive(node, port, data, len);
}

// Runs on the glink poll thread, so it only stores the state for the worker.
static void
indicationEntry(void *ctx, const PDQcomQMIMessage *m)
{
	PDQcomPDR::Domain *d = static_cast<PDQcomPDR::Domain *>(ctx);
	uint32_t state;
	uint16_t txn = 0;

	if (m->msgId != kStateUpdated || !m->getU32(1, &state))
		return;
	m->getU16(3, &txn);
	d->pdr->indication(d, state, txn);
}

void
PDQcomPDR::indication(Domain *d, uint32_t state, uint16_t txn)
{
	IOLockLock(fLock);
	d->pending = true;
	d->state = state;
	d->txn = txn;
	IOLockUnlock(fLock);
}

void
PDQcomPDR::handleState(Domain *d, uint32_t state, uint16_t txn, bool ack)
{
	IOLog("PDQcomPDR: %s state 0x%x%s transaction %u\n", d->name, state, state == kStateUp ? " (up)" : "", txn);
	if (state == kStateUp && !d->published) {
		d->published = true;
		IOService::publishResource(d->resource);
		IOLog("PDQcomPDR: published %s\n", d->resource);
	}
	if (ack) {
		uint8_t buf[128];
		PDQcomQMIEncoder e;
		PDQcomQMIMessage resp;
		IOReturn ret;

		e.init(buf, sizeof(buf));
		e.string(1, d->name);
		e.u16(2, txn);
		ret = d->client->request(kSetAck, &e, kRequestMs, &resp);
		if (ret != kIOReturnSuccess || !resp.succeeded(NULL))
			IOLog("PDQcomPDR: %s ack of transaction %u failed (0x%x)\n", d->name, txn, ret);
	}
}

bool
PDQcomPDR::registerDomain(Domain *d)
{
	uint8_t buf[128];
	PDQcomQMIEncoder e;
	PDQcomQMIMessage resp;
	uint32_t state;
	uint16_t error = 0;
	IOReturn ret;

	d->client = PDQcomQMIClient::withService(fQrtr, kNotifierService, kPDQcomQRTRAny, d->instance, kNotifierWaitMs);
	if (d->client == NULL) {
		IOLog("PDQcomPDR: no notifier service for instance %u, %s is not watched\n", d->instance, d->name);
		return false;
	}
	d->client->setIndicationHandler(indicationEntry, d);
	IOLog("PDQcomPDR: notifier at node %u port %u, registering %s\n", d->client->server()->node,
	    d->client->server()->port, d->name);
	e.init(buf, sizeof(buf));
	e.u8(1, 1);
	e.string(2, d->name);
	ret = d->client->request(kRegisterListener, &e, kRequestMs, &resp);
	if (ret != kIOReturnSuccess) {
		IOLog("PDQcomPDR: no answer to the registration of %s (0x%x)\n", d->name, ret);
		return false;
	}
	if (!resp.succeeded(&error)) {
		IOLog("PDQcomPDR: registration of %s failed, error %u\n", d->name, error);
		return false;
	}
	if (resp.getU32(0x10, &state))
		handleState(d, state, 0, false);
	else
		IOLog("PDQcomPDR: %s registered, no state in the answer\n", d->name);
	return true;
}

void
PDQcomPDR::worker(void)
{
	unsigned loaded = 0;

	fQrtr = PDQcomQRTR::copy(150ULL * NSEC_PER_SEC);
	if (fQrtr == NULL) {
		IOLog("PDQcomPDR: PDQcomQRTR did not appear, stopping\n");
		goto done;
	}
	for (unsigned i = 0; i < sizeof(kMapFiles) / sizeof(kMapFiles[0]); i++)
		loaded += loadMap(kMapFiles[i]) ? 1 : 0;
	IOLog("PDQcomPDR: %u map files loaded, %u services in the map\n", loaded, fMapCount);
	if (fMapCount == 0) {
		IOLog("PDQcomPDR: no protection domain map from the loader, stopping\n");
		goto done;
	}

	if (fQrtr->openPort(kLocatorPort, locatorEntry, this, &fLocatorPort) != kIOReturnSuccess ||
	    fQrtr->publish(kLocatorService, kLocatorVersion, kLocatorInstance, fLocatorPort) != kIOReturnSuccess) {
		IOLog("PDQcomPDR: cannot publish the locator, stopping\n");
		goto done;
	}

	for (unsigned i = 0; i < kMaxDomains; i++) {
		Domain *d = &fDomains[i];
		const char *last = baseName(kWatched[i]);

		d->pdr = this;
		d->name = kWatched[i];
		snprintf(d->resource, sizeof(d->resource), "PDQcomPD-%s", last);
		for (unsigned k = 0; k < fMapCount; k++) {
			if (strcmp(fMaps[k].domain, d->name) == 0)
				d->instance = fMaps[k].instance;
		}
		if (d->instance == 0) {
			IOLog("PDQcomPDR: %s is not in the map\n", d->name);
			continue;
		}
		if (!registerDomain(d))
			d->instance = 0;
	}

	for (;;) {
		for (unsigned i = 0; i < kMaxDomains; i++) {
			Domain *d = &fDomains[i];
			uint32_t state = 0;
			uint16_t txn = 0;
			bool pending;

			IOLockLock(fLock);
			pending = d->pending;
			if (pending) {
				state = d->state;
				txn = d->txn;
				d->pending = false;
			}
			IOLockUnlock(fLock);
			if (pending && d->client != NULL)
				handleState(d, state, txn, true);
		}
		IOSleep(kPollMs);
	}
done:
	thread_terminate(current_thread());
}

static void
workerEntry(void *arg, wait_result_t)
{
	static_cast<PDQcomPDR *>(arg)->worker();
}

bool
PDQcomPDR::start(IOService *provider)
{
	IORegistryEntry *root = IORegistryEntry::fromPath("/", gIODTPlane);
	bool x1e = root != NULL && (PDQcomCompatHas(OSDynamicCast(OSData, root->getProperty("compatible")), "qcom,x1e80100") ||
	    PDQcomCompatHas(OSDynamicCast(OSData, root->getProperty("pd,board-compatible")), "qcom,x1e80100"));
	thread_t th;

	OSSafeReleaseNULL(root);
	if (!x1e || !super::start(provider))
		return false;
	fLock = IOLockAlloc();
	if (fLock == NULL || kernel_thread_start(workerEntry, this, &th) != KERN_SUCCESS)
		return false;
	thread_deallocate(th);
	return true;
}

void
PDQcomPDR::free(void)
{
	if (fLock != NULL)
		IOLockFree(fLock);
	super::free();
}
