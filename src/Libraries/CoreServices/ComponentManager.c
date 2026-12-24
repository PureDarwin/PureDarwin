// ComponentManager.c - the Component Manager calls programs from before 10.6 open audio units with
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// The only components here are AudioToolbox's audio units. An AudioComponentDescription has the layout of a
// ComponentDescription and an instance is the same object, so the calls go straight there. AudioToolbox sits above
// CoreServices and is opened when the first call comes.

#include <MacTypes.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>

typedef struct ComponentRecord *Component;
typedef struct ComponentInstanceRecord *ComponentInstance;
typedef struct ComponentDescription {
    OSType componentType;
    OSType componentSubType;
    OSType componentManufacturer;
    UInt32 componentFlags;
    UInt32 componentFlagsMask;
} ComponentDescription;

enum { paramErr = -50, invalidComponentID = -3000 };

static struct {
    Component (*findNext)(Component, const ComponentDescription *);
    UInt32 (*count)(const ComponentDescription *);
    OSStatus (*open)(Component, ComponentInstance *);
    OSStatus (*close)(ComponentInstance);
} units;
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void load(void)
{
    void *toolbox = dlopen("/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox", RTLD_LAZY | RTLD_LOCAL);

    if (toolbox == NULL)
        return;
    units.findNext = dlsym(toolbox, "AudioComponentFindNext");
    units.count = dlsym(toolbox, "AudioComponentCount");
    units.open = dlsym(toolbox, "AudioComponentInstanceNew");
    units.close = dlsym(toolbox, "AudioComponentInstanceDispose");
}

Component FindNextComponent(Component after, ComponentDescription *looking)
{
    pthread_once(&once, load);
    return units.findNext != NULL && looking != NULL ? units.findNext(after, looking) : NULL;
}

long CountComponents(ComponentDescription *looking)
{
    pthread_once(&once, load);
    return units.count != NULL && looking != NULL ? (long)units.count(looking) : 0;
}

OSErr OpenAComponent(Component component, ComponentInstance *instance)
{
    pthread_once(&once, load);
    if (instance == NULL)
        return paramErr;
    *instance = NULL;
    if (units.open == NULL || component == NULL)
        return invalidComponentID;
    return (OSErr)units.open(component, instance);
}

ComponentInstance OpenComponent(Component component)
{
    ComponentInstance instance = NULL;

    return OpenAComponent(component, &instance) == noErr ? instance : NULL;
}

OSErr CloseComponent(ComponentInstance instance)
{
    pthread_once(&once, load);
    if (units.close == NULL || instance == NULL)
        return invalidComponentID;
    return (OSErr)units.close(instance);
}
