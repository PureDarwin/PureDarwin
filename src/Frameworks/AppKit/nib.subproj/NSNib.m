/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#include <CoreFoundation/CFBundle.h>
#import <AppKit/NSNib.h>
#import <Foundation/NSURL.h>
#import <AppKit/NSRaise.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSNibLoading.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSTableCornerView.h>
#import "NSIBObjectData.h"
#import "NSNibHelpConnector.h"
#import "NSCustomObject.h"
#import "NSNibArchiveUnarchiver.h"


NSString * const NSNibOwner=@"NSOwner";
NSString * const NSNibTopLevelObjects=@"NSNibTopLevelObjects";

// a nib directory from Xcode 9 on holds keyedobjects-<OS>.nib copies, 101300 for 10.13 and 110000 for 11.0, and
// macOS takes the newest its version allows, the oldest when none does
static NSString *keyedObjectsInNibDirectory(NSString *path) {
   NSString *plain=[[path stringByAppendingPathComponent:@"keyedobjects"] stringByAppendingPathExtension:@"nib"];
   NSOperatingSystemVersion os=[[NSProcessInfo processInfo] operatingSystemVersion];
   NSInteger current=os.majorVersion*10000+os.minorVersion*100+os.patchVersion;
   NSInteger best=-1,lowest=-1;
   NSString *name;

   if([[NSFileManager defaultManager] fileExistsAtPath:plain])
    return plain;
   for(name in [[NSFileManager defaultManager] contentsOfDirectoryAtPath:path error:NULL]){
    NSInteger version;

    if(![name hasPrefix:@"keyedobjects-"] || ![[name pathExtension] isEqualToString:@"nib"])
     continue;
    version=[[[name stringByDeletingPathExtension] substringFromIndex:13] integerValue];
    if(version<=current && version>best)
     best=version;
    if(lowest<0 || version<lowest)
     lowest=version;
   }
   if(best<0)
    best=lowest;
   if(best<0)
    return plain;
   return [path stringByAppendingPathComponent:[NSString stringWithFormat:@"keyedobjects-%ld.nib",(long)best]];
}

// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
-(NSMenu *)submenu; // AppKit/NSMenu.subproj/NSMenuItem.m
@end

@implementation NSNib

-initWithContentsOfFile:(NSString *)path {

    NIBDEBUG(@"initWithContentsOfFile: %@", path);
    
   NSString *keyedobjects=path;
   BOOL      isDirectory=NO;

	if([[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&isDirectory] && isDirectory)
    keyedobjects=keyedObjectsInNibDirectory(path);
   
   if(!keyedobjects && !isDirectory)
      keyedobjects=path; // assume new-style compiled xib
   
   if((_data=[[NSData alloc] initWithContentsOfFile:keyedobjects])==nil){
    [self release];
    return nil;
   }

   _allObjects=[NSMutableArray new];
   
   return self;
}

-initWithContentsOfURL:(NSURL *)url {

    NIBDEBUG(@"initWithContentsOfURL: %@", url);

    if(![url isFileURL]){
    [self release];
    return nil;
   }
   
   return [self initWithContentsOfFile:[url path]];
}

-initWithNibData:(NSData *)nibData bundle:(NSBundle *)bundle {
   if((self=[super init])==nil)
    return nil;
   _data=[nibData retain];
   _allObjects=[NSMutableArray new];
   return self;
}

// a table keeps the nibs of its cell views inside its own
-initWithCoder:(NSCoder *)coder {
   return [self initWithNibData:[coder decodeObjectForKey:@"NSNibFileData"] bundle:nil];
}

-(void)encodeWithCoder:(NSCoder *)coder {
   [coder encodeObject:_data forKey:@"NSNibFileData"];
}

-initWithNibNamed:(NSString *)name bundle:(NSBundle *)bundle {

    NIBDEBUG(@"initWithNibNamed: %@ bundle: %@", name, bundle);

    if(bundle==nil)
    bundle = [NSBundle mainBundle];
    
   NSString *path=[bundle pathForResource:name ofType:@"nib"];
   
   if(path==nil){
    NSLog(@"%s: unable to init nib with name '%@'", __PRETTY_FUNCTION__, name);
    [self release];
    return nil;
   }
   
   return [self initWithContentsOfFile:path];
}

-(void)dealloc {
   [_data release];
   [_allObjects release];
   [super dealloc];
}

-unarchiver:(NSKeyedUnarchiver *)unarchiver didDecodeObject:object {
   if(object!=nil)
    [_allObjects addObject:object];
   return object;
}

-(void)unarchiver:(NSKeyedUnarchiver *)unarchiver willReplaceObject:object withObject:replacement {
   if(object!=nil && replacement!=nil){
    NSUInteger index=[_allObjects indexOfObjectIdenticalTo:object];
    // an object that replaces itself while it is decoded is not in the list yet
    if(index!=NSNotFound)
     [_allObjects replaceObjectAtIndex:index withObject:replacement];
   }
}

-(NSDictionary *)externalNameTable {
   return _nameTable;
}

-(BOOL)instantiateNibWithExternalNameTable:(NSDictionary *)nameTable {
    
    NIBDEBUG(@"instantiateNibWithExternalNameTable: %@", nameTable);
    
   NSAutoreleasePool *pool=[NSAutoreleasePool new];
   _nameTable=[nameTable retain];
   // the objects of an earlier instance have been woken
   [_allObjects removeAllObjects];
    // ibtool's binary nibs (NIBArchive: compiled xibs and storyboards) or keyed archives
    NSKeyedUnarchiver *unarchiver=[NSNibArchiveUnarchiver isNibArchiveData:_data] ?
        (NSKeyedUnarchiver *)[[[NSNibArchiveUnarchiver alloc] initForReadingWithData:_data] autorelease] :
        [[[NSKeyedUnarchiver alloc] initForReadingWithData:_data] autorelease];
    NSIBObjectData    *objectData;
    NSInteger                i,count;
    NSMenu            *menu;
    NSArray           *topLevelObjects;
    
    [unarchiver setDelegate:self];
    
    /*
    TO DO:
     - utf8 in the multinational panel
     - misaligned objects in boxes everywhere
    */
    [unarchiver setClass:[NSTableCornerView class] forClassName:@"_NSCornerView"];
    [unarchiver setClass:[NSNibHelpConnector class] forClassName:@"NSIBHelpConnector"];
    
    objectData=[unarchiver decodeObjectForKey:@"IB.objectdata"];
    [objectData buildConnectionsWithNameTable:_nameTable];
	if((menu=[objectData mainMenu])!=nil) {
		// Rename the first item to have the application name.
		if ([menu numberOfItems] > 0) {
			NSMenuItem *firstItem = [menu itemAtIndex: 0];
			NSString *appName = [NSString stringWithFormat:@"!%@", [[[NSBundle mainBundle] localizedInfoDictionary] objectForKey:(NSString *)kCFBundleNameKey]];
			[firstItem setTitle: appName];
			[[firstItem submenu] setValue:@"NSAppleMenu" forKey:@"name"];
		}
		[NSApp setMainMenu:menu];
	}
	
    topLevelObjects = [objectData topLevelObjects];

    // Top-level objects are always retained - this echoes observed Cocoa behaviour
	[topLevelObjects makeObjectsPerformSelector:@selector(retain)];

    // if external table contains a mutable array for key NSNibTopLevelObjects,
	// then this array also retains all top-level objects,
    if([_nameTable objectForKey:NSNibTopLevelObjects]) {
        [[_nameTable objectForKey:NSNibTopLevelObjects] setArray:topLevelObjects];
	}
    
    // We do not need to add the objects from nameTable to allObjects as they get put into the uid->object table already
    // Do we send awakeFromNib to objects in the nameTable *not* present in the nib ?

    count=[_allObjects count];

    for(i=0;i<count;i++){
     id object=[_allObjects objectAtIndex:i];
     
     if([object respondsToSelector:@selector(awakeFromNib)])
      [object awakeFromNib];
    }

    for(i=0;i<count;i++){
     id object=[_allObjects objectAtIndex:i];

     if([object respondsToSelector:@selector(postAwakeFromNib)])
      [object performSelector:@selector(postAwakeFromNib)];
    }

    [[objectData visibleWindows] makeObjectsPerformSelector:@selector(makeKeyAndOrderFront:) withObject:nil];
    
    [_nameTable release];
    _nameTable=nil;

    [pool release];

    return (objectData!=nil);
}

// the 10.8 name, Electron's menus load through it
-(BOOL)instantiateWithOwner:owner topLevelObjects:(NSArray **)objects {
    return [self instantiateNibWithOwner:owner topLevelObjects:objects];
}

-(BOOL)instantiateNibWithOwner:owner topLevelObjects:(NSArray **)objects {

    NIBDEBUG(@"instantiateNibWithOwner: %@ topLevelObjects: ", owner);

    NSMutableArray   *topLevelObjects = (objects != NULL ? [[NSMutableArray alloc] init] : nil);
   NSDictionary     *nameTable=[NSDictionary dictionaryWithObjectsAndKeys:owner, NSNibOwner, topLevelObjects, NSNibTopLevelObjects, nil];
   BOOL             result = [self instantiateNibWithExternalNameTable:nameTable];
   
   if(objects != NULL){
       if(result)
           *objects = [NSArray arrayWithArray:topLevelObjects];
       [topLevelObjects release];
   }
   
   return result;
}

@end
