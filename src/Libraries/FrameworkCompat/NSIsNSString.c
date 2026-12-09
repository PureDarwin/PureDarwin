// NSIsNSString.c - whether an object is a string, the check plutil's Swift code makes through CoreFoundation
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <stdbool.h>
#include <stddef.h>

typedef struct objc_class *Class;
extern Class objc_getClass(const char *name);
extern Class object_getClass(void *obj);
extern Class class_getSuperclass(Class cls);

bool _NSIsNSString(void *obj) {
	static Class string;
	if (obj == NULL)
		return false;
	if (string == NULL)
		string = objc_getClass("NSString");
	for (Class c = object_getClass(obj); c != NULL; c = class_getSuperclass(c))
		if (c == string)
			return true;
	return false;
}
