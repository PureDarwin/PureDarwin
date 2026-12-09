/*
 * SCNetworkReachability for plain addresses.
 *
 * Apple's SCNetworkReachability.c is built on libnetwork (nw_path evaluation),
 * which is closed source. The address-based half of the API does not need it:
 * "can I reach this address" is a routing question, and the kernel answers it
 * when a UDP socket is connected - connect(2) on SOCK_DGRAM performs the route
 * lookup and sends nothing.
 *
 * The consumer is _dns_resolver_set_reach_flags(), which stamps each resolver in
 * the DNS configuration with the reachability of its nameservers, and ranks
 * several nameservers against each other. Only kSCNetworkReachabilityFlagsReachable
 * and kSCNetworkReachabilityFlagsConnectionRequired affect that ranking
 * (__SCNetworkReachabilityRank), and a system with no on-demand VPN never sets
 * the latter.
 *
 * Name targets resolve on demand before the same route check.
 */

#include <CoreFoundation/CoreFoundation.h>
#include <SystemConfiguration/SCNetworkReachability.h>
#include <SystemConfiguration/SCPrivate.h>
#include <SystemConfiguration/SCValidation.h>

#include <errno.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <dispatch/dispatch.h>

/*
 * The target is a CFDictionary holding the validated options, so that CFRetain
 * and CFRelease work on it exactly as callers expect without registering a
 * CFRuntime class for something this small.
 */
#define PD_REACH_ADDRESS	CFSTR("pd-remote-address")
#define PD_REACH_IFINDEX	CFSTR("pd-interface-index")
#define PD_REACH_NODE	CFSTR("pd-node-name")

/* A nameserver address may carry port 0; connect(2) wants a usable port. */
#define PD_REACH_FALLBACK_PORT	53

static Boolean
pd_reach_copy_sockaddr(CFDictionaryRef options, struct sockaddr_storage *ss)
{
	CFDataRef	data;
	CFIndex		len;

	data = CFDictionaryGetValue(options, kSCNetworkReachabilityOptionRemoteAddress);
	if (!isA_CFData(data)) {
		return FALSE;
	}

	len = CFDataGetLength(data);
	if ((len < (CFIndex)sizeof(struct sockaddr)) ||
	    (len > (CFIndex)sizeof(struct sockaddr_storage))) {
		return FALSE;
	}

	memset(ss, 0, sizeof(*ss));
	memcpy(ss, CFDataGetBytePtr(data), (size_t)len);

	switch (ss->ss_family) {
		case AF_INET :
			if (len < (CFIndex)sizeof(struct sockaddr_in)) {
				return FALSE;
			}
			if (((struct sockaddr_in *)ss)->sin_port == 0) {
				((struct sockaddr_in *)ss)->sin_port = htons(PD_REACH_FALLBACK_PORT);
			}
			ss->ss_len = sizeof(struct sockaddr_in);
			break;
		case AF_INET6 :
			if (len < (CFIndex)sizeof(struct sockaddr_in6)) {
				return FALSE;
			}
			if (((struct sockaddr_in6 *)ss)->sin6_port == 0) {
				((struct sockaddr_in6 *)ss)->sin6_port = htons(PD_REACH_FALLBACK_PORT);
			}
			ss->ss_len = sizeof(struct sockaddr_in6);
			break;
		default :
			return FALSE;
	}

	return TRUE;
}

SCNetworkReachabilityRef
SCNetworkReachabilityCreateWithOptions(CFAllocatorRef allocator,
				       CFDictionaryRef options)
{
	CFMutableDictionaryRef	target;
	CFStringRef		interface;
	struct sockaddr_storage	ss;
	unsigned int		if_index	= 0;
	CFDataRef		addrData;

	if (!isA_CFDictionary(options)) {
		return NULL;
	}

	/* Only the address form is supported; a nodename needs a resolver. */
	if (CFDictionaryContainsKey(options, kSCNetworkReachabilityOptionNodeName) ||
	    CFDictionaryContainsKey(options, kSCNetworkReachabilityOptionPTRAddress)) {
		return NULL;
	}

	if (!pd_reach_copy_sockaddr(options, &ss)) {
		return NULL;
	}

	/*
	 * Failing on an unknown interface is load-bearing: the caller retries
	 * without the interface, and treats that second success as "the interface
	 * name is no longer valid" and marks the resolver unreachable.
	 */
	interface = CFDictionaryGetValue(options, kSCNetworkReachabilityOptionInterface);
	if (interface != NULL) {
		char	if_name[IFNAMSIZ];

		if (!isA_CFString(interface) ||
		    !CFStringGetCString(interface, if_name, sizeof(if_name), kCFStringEncodingASCII)) {
			return NULL;
		}
		if_index = if_nametoindex(if_name);
		if (if_index == 0) {
			return NULL;
		}
	}

	target = CFDictionaryCreateMutable(allocator, 0,
					   &kCFTypeDictionaryKeyCallBacks,
					   &kCFTypeDictionaryValueCallBacks);
	if (target == NULL) {
		return NULL;
	}

	addrData = CFDataCreate(allocator, (const UInt8 *)&ss, (CFIndex)ss.ss_len);
	if (addrData == NULL) {
		CFRelease(target);
		return NULL;
	}
	CFDictionarySetValue(target, PD_REACH_ADDRESS, addrData);
	CFRelease(addrData);

	if (if_index != 0) {
		CFNumberRef	num;

		num = CFNumberCreate(allocator, kCFNumberIntType, &(int){ (int)if_index });
		if (num != NULL) {
			CFDictionarySetValue(target, PD_REACH_IFINDEX, num);
			CFRelease(num);
		}
	}

	return (SCNetworkReachabilityRef)target;
}

// the all-zeros address asks whether there is a network at all, which is a default route
// that is judged by a route lookup to a TEST-NET-2 address (RFC 5737)
SCNetworkReachabilityRef
SCNetworkReachabilityCreateWithAddress(CFAllocatorRef allocator,
				       const struct sockaddr *address)
{
	struct sockaddr_in	probe;
	CFDataRef		data;
	CFStringRef		key;
	CFDictionaryRef		options;
	SCNetworkReachabilityRef target;

	if ((address == NULL) || (address->sa_len < sizeof(struct sockaddr)) ||
	    (address->sa_len > sizeof(struct sockaddr_storage))) {
		return NULL;
	}

	if ((address->sa_family == AF_INET) &&
	    (((const struct sockaddr_in *)address)->sin_addr.s_addr == INADDR_ANY)) {
		memset(&probe, 0, sizeof(probe));
		probe.sin_len = sizeof(probe);
		probe.sin_family = AF_INET;
		probe.sin_addr.s_addr = htonl(0xc6336401);	// 198.51.100.1
		address = (const struct sockaddr *)&probe;
	}

	data = CFDataCreate(allocator, (const UInt8 *)address, address->sa_len);
	if (data == NULL) {
		return NULL;
	}
	key = kSCNetworkReachabilityOptionRemoteAddress;
	options = CFDictionaryCreate(allocator, (const void **)&key,
				     (const void **)&data, 1,
				     &kCFTypeDictionaryKeyCallBacks,
				     &kCFTypeDictionaryValueCallBacks);
	CFRelease(data);
	if (options == NULL) {
		return NULL;
	}
	target = SCNetworkReachabilityCreateWithOptions(allocator, options);
	CFRelease(options);
	return target;
}

// a pair asks whether traffic from the local address reaches the remote one, which is
// the remote address's route, the local half is only a source and needs no target of its own
SCNetworkReachabilityRef
SCNetworkReachabilityCreateWithAddressPair(CFAllocatorRef allocator,
					   const struct sockaddr *localAddress,
					   const struct sockaddr *remoteAddress)
{
	if (remoteAddress != NULL) {
		return SCNetworkReachabilityCreateWithAddress(allocator, remoteAddress);
	}
	return SCNetworkReachabilityCreateWithAddress(allocator, localAddress);
}

Boolean
SCNetworkReachabilityGetFlags(SCNetworkReachabilityRef target,
			      SCNetworkReachabilityFlags *flags)
{
	CFDictionaryRef		dict	= (CFDictionaryRef)target;
	CFDataRef		addrData;
	CFNumberRef		num;
	struct sockaddr_storage	ss;
	int			sock;
	int			if_index = 0;
	Boolean			reachable;

	if (flags != NULL) {
		*flags = 0;
	}

	if ((dict == NULL) || (CFGetTypeID(dict) != CFDictionaryGetTypeID())) {
		return FALSE;
	}

	CFDataRef node = CFDictionaryGetValue(dict, PD_REACH_NODE);
	if (isA_CFData(node)) {
		CFIndex name_len = CFDataGetLength(node);
		const char *name = (const char *)CFDataGetBytePtr(node);
		if (name_len <= 1 || name[name_len - 1] != '\0')
			return FALSE;
		struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_DGRAM };
		struct addrinfo *addresses = NULL;
		int error = getaddrinfo(name, "53", &hints, &addresses);
		if (error != 0) {
			return error == EAI_NONAME || error == EAI_NODATA;
		}
		for (struct addrinfo *entry = addresses; entry != NULL; entry = entry->ai_next) {
			sock = socket(entry->ai_family, SOCK_DGRAM, 0);
			if (sock < 0)
				continue;
			reachable = connect(sock, entry->ai_addr, entry->ai_addrlen) == 0;
			close(sock);
			if (reachable) {
				if (flags != NULL)
					*flags = kSCNetworkReachabilityFlagsReachable;
				break;
			}
		}
		freeaddrinfo(addresses);
		return TRUE;
	}

	addrData = CFDictionaryGetValue(dict, PD_REACH_ADDRESS);
	if (!isA_CFData(addrData) ||
	    (CFDataGetLength(addrData) > (CFIndex)sizeof(ss))) {
		return FALSE;
	}
	memset(&ss, 0, sizeof(ss));
	memcpy(&ss, CFDataGetBytePtr(addrData), (size_t)CFDataGetLength(addrData));

	num = CFDictionaryGetValue(dict, PD_REACH_IFINDEX);
	if (isA_CFNumber(num)) {
		(void)CFNumberGetValue(num, kCFNumberIntType, &if_index);
	}

	sock = socket(ss.ss_family, SOCK_DGRAM, 0);
	if (sock < 0) {
		return FALSE;
	}

	/* Scoped resolvers must be judged on their own interface, not the default route. */
	if (if_index != 0) {
#if defined(IP_BOUND_IF) && defined(IPV6_BOUND_IF)
		int level = ss.ss_family == AF_INET ? IPPROTO_IP : IPPROTO_IPV6;
		int option = ss.ss_family == AF_INET ? IP_BOUND_IF : IPV6_BOUND_IF;

		if (setsockopt(sock, level, option, &if_index, sizeof(if_index)) != 0) {
			int error = errno;

			(void)close(sock);
			return error == ENXIO; // The interface disappeared after target creation.
		}
#else
		(void)close(sock);
		return FALSE;
#endif
	}

	/* connect(2) on a datagram socket resolves a route without sending anything. */
	reachable = (connect(sock, (struct sockaddr *)&ss, ss.ss_len) == 0);
	(void)close(sock);

	if (reachable && (flags != NULL)) {
		*flags = kSCNetworkReachabilityFlagsReachable;
	}

	return TRUE;
}

SCNetworkReachabilityRef
SCNetworkReachabilityCreateWithName(CFAllocatorRef allocator, const char *nodename)
{
	if (nodename == NULL || *nodename == '\0')
		return NULL;

	CFDataRef name = CFDataCreate(allocator, (const UInt8 *)nodename, strlen(nodename) + 1);
	if (name == NULL)
		return NULL;
	const void *key = PD_REACH_NODE;
	const void *value = name;
	CFDictionaryRef target = CFDictionaryCreate(allocator, &key, &value, 1,
						    &kCFTypeDictionaryKeyCallBacks,
						    &kCFTypeDictionaryValueCallBacks);
	CFRelease(name);
	return (SCNetworkReachabilityRef)target;
}

CFArrayRef
SCNetworkReachabilityCopyResolvedAddress(SCNetworkReachabilityRef target, int *error_num)
{
	(void)target;
	if (error_num != NULL) {
		*error_num = 0;
	}
	return NULL;
}

/*
 * No route-monitoring engine drives a callback, so none ever fires, but
 * registering and scheduling succeed as on macOS: monitors such as a browser's
 * network link service refuse to start when they fail.
 */
Boolean
SCNetworkReachabilitySetCallback(SCNetworkReachabilityRef target,
				 SCNetworkReachabilityCallBack callout,
				 SCNetworkReachabilityContext *context)
{
	(void)callout;
	(void)context;
	return (target != NULL);
}

Boolean
SCNetworkReachabilityScheduleWithRunLoop(SCNetworkReachabilityRef target,
					 CFRunLoopRef runLoop, CFStringRef runLoopMode)
{
	return (target != NULL && runLoop != NULL && runLoopMode != NULL);
}

Boolean
SCNetworkReachabilityUnscheduleFromRunLoop(SCNetworkReachabilityRef target,
					   CFRunLoopRef runLoop, CFStringRef runLoopMode)
{
	return (target != NULL && runLoop != NULL && runLoopMode != NULL);
}

Boolean
SCNetworkReachabilitySetDispatchQueue(SCNetworkReachabilityRef target,
				      dispatch_queue_t queue)
{
	(void)queue;
	return (target != NULL);
}
