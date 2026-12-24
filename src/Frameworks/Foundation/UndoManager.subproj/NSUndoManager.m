/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <Foundation/NSUndoManager.h>
#include <CoreFoundation/CFObjCMessage.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSString.h>
#import <Foundation/NSNumber.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/NSException.h>
#import <Foundation/NSInvocation.h>
#import <Foundation/NSNotification.h>
#import <Foundation/NSProxy.h>
#import <Foundation/NSRunLoop.h>
#include <objc/message.h>

NSString *const NSUndoManagerCheckpointNotification = @"NSUndoManagerCheckpointNotification";
NSString *const NSUndoManagerDidCloseUndoGroupNotification = @"NSUndoManagerDidCloseUndoGroupNotification";
NSString *const NSUndoManagerDidOpenUndoGroupNotification = @"NSUndoManagerDidOpenUndoGroupNotification";
NSString *const NSUndoManagerDidRedoChangeNotification = @"NSUndoManagerDidRedoChangeNotification";
NSString *const NSUndoManagerDidUndoChangeNotification = @"NSUndoManagerDidUndoChangeNotification";
NSString *const NSUndoManagerWillCloseUndoGroupNotification = @"NSUndoManagerWillCloseUndoGroupNotification";
NSString *const NSUndoManagerWillRedoChangeNotification = @"NSUndoManagerWillRedoChangeNotification";
NSString *const NSUndoManagerWillUndoChangeNotification = @"NSUndoManagerWillUndoChangeNotification";

// after what the event itself asked the run loop for, and before the windows are drawn
enum { PDCloseGroupOrder = 350000 };

/* One registered action. Target is held weakly, matching AppKit's contract
 * that a target is expected to outlive its registrations or call
 * -removeAllActionsWithTarget:. */
@interface NSUndoAction : NSObject {
@public
    id _target;
    SEL _selector;
    id _object;
    NSInvocation *_invocation;
    void (^_handler)(id target);
    BOOL _discardable;
}
@end

@implementation NSUndoAction

- (void)dealloc {
    [_object release];
    [_invocation release];
    [_handler release];
    [super dealloc];
}

- (void)perform {
    if (_handler != nil)
        _handler(_target);
    else if (_invocation != nil)
        [_invocation invoke];
    else
        CF_PERFORM1(_target, _selector, _object);
}

- (BOOL)isDiscardable {
    return _discardable;
}

@end

// what one undo reverts, its items are actions and closed groups inside it
@interface NSUndoGroup : NSObject {
@public
    NSMutableArray *_items;
    NSString *_name;
    BOOL _byEvent;
}
@end

@implementation NSUndoGroup

- (instancetype)init {
    if ((self = [super init]) != nil)
        _items = [[NSMutableArray alloc] init];
    return self;
}

- (void)dealloc {
    [_items release];
    [_name release];
    [super dealloc];
}

- (void)setName:(NSString *)name {
    name = [name copy];
    [_name release];
    _name = name;
}

// an action may remove others while it runs, so this goes over a copy
- (void)perform {
    for (id item in [[[_items copy] autorelease] reverseObjectEnumerator])
        [item perform];
}

- (BOOL)isDiscardable {
    for (id item in _items) {
        if (![item isDiscardable])
            return NO;
    }
    return [_items count] > 0;
}

- (NSUndoAction *)lastAction {
    id item = [_items lastObject];

    return [item isKindOfClass:[NSUndoGroup class]] ? [item lastAction] : item;
}

- (void)removeTarget:(id)target {
    for (NSUInteger i = [_items count]; i-- > 0;) {
        id item = [_items objectAtIndex:i];
        BOOL gone;

        if ([item isKindOfClass:[NSUndoGroup class]]) {
            [item removeTarget:target];
            gone = [((NSUndoGroup *)item)->_items count] == 0;
        } else {
            gone = ((NSUndoAction *)item)->_target == target;
        }
        if (gone)
            [_items removeObjectAtIndex:i];
    }
}

@end

@interface NSUndoManager (PureDarwinUndoProxy)
- (void)_registerUndoInvocation:(NSInvocation *)invocation target:(id)target;
@end

/* Returned by -prepareWithInvocationTarget:. It records the messages sent
 * to it and registers them as undo actions. An NSProxy, so that messages every
 * NSObject answers, such as setValue:forKey:, are recorded too. */
@interface NSUndoProxy : NSProxy {
@public
    NSUndoManager *_manager;
    id _target;
}
@end

@implementation NSUndoProxy

- (void)forwardInvocation:(NSInvocation *)invocation {
    [invocation setTarget:_target];
    /* The arguments outlive this message, so the invocation has to own them. */
    [invocation retainArguments];
    [_manager _registerUndoInvocation:invocation target:_target];
}

- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector {
    return [_target methodSignatureForSelector:selector];
}

- (BOOL)respondsToSelector:(SEL)selector {
    return [_target respondsToSelector:selector];
}

@end

@implementation NSUndoManager

- (instancetype)init {
    self = [super init];
    if (self == nil) {
        return nil;
    }
    _undoStack = [[NSMutableArray alloc] init];
    _redoStack = [[NSMutableArray alloc] init];
    _openGroups = [[NSMutableArray alloc] init];
    _runLoopModes = [[NSArray alloc] initWithObjects:NSDefaultRunLoopMode, nil];
    _groupsByEvent = YES;
    return self;
}

- (void)dealloc {
    [_undoStack release];
    [_redoStack release];
    [_openGroups release];
    [_runLoopModes release];
    [_actionName release];
    [super dealloc];
}

- (void)_post:(NSString *)name {
    [[NSNotificationCenter defaultCenter] postNotificationName:name object:self];
}

- (void)_openGroupByEvent:(BOOL)byEvent {
    NSUndoGroup *group = [[NSUndoGroup alloc] init];

    group->_byEvent = byEvent;
    if ([_openGroups count] > 0)
        [self _post:NSUndoManagerCheckpointNotification];
    [_openGroups addObject:group];
    [group release];
    [self _post:NSUndoManagerDidOpenUndoGroupNotification];
}

// the group of this pass of the run loop, closed when the pass is over
- (void)_openEventGroup {
    if (!_groupsByEvent || [_openGroups count] > 0)
        return;
    [self _openGroupByEvent:YES];
    [[NSRunLoop currentRunLoop] cancelPerformSelector:@selector(_closeEventGroup) target:self argument:nil];
    [[NSRunLoop currentRunLoop] performSelector:@selector(_closeEventGroup) target:self argument:nil
                                          order:PDCloseGroupOrder modes:_runLoopModes];
}

- (void)_closeEventGroup {
    if ([_openGroups count] == 1 && ((NSUndoGroup *)[_openGroups lastObject])->_byEvent)
        [self endUndoGrouping];
}

- (void)_dropOldGroups {
    if (_levelsOfUndo == 0)
        return;
    while ([_undoStack count] > _levelsOfUndo)
        [_undoStack removeObjectAtIndex:0];
    while ([_redoStack count] > _levelsOfUndo)
        [_redoStack removeObjectAtIndex:0];
}

// AppKit's NSCellUndoManager calls this too, for the manager of the window behind a field editor
- (void)clearRedoStackIfStateIsNormal {
    if (!_isUndoing && !_isRedoing)
        [_redoStack removeAllObjects];
}

- (void)_addAction:(NSUndoAction *)action {
    [self _openEventGroup];
    if ([_openGroups count] == 0)
        [NSException raise:NSInternalInconsistencyException format:@"-[NSUndoManager registerUndo]: no undo group is open"];
    [((NSUndoGroup *)[_openGroups lastObject])->_items addObject:action];
    [self clearRedoStackIfStateIsNormal];
}

- (void)registerUndoWithTarget:(id)target selector:(SEL)selector object:(id)object {
    if (![self isUndoRegistrationEnabled]) {
        return;
    }

    NSUndoAction *action = [[[NSUndoAction alloc] init] autorelease];

    action->_target = target;
    action->_selector = selector;
    action->_object = [object retain];
    [self _addAction:action];
}

- (void)registerUndoWithTarget:(id)target handler:(void (^)(id target))handler {
    if (![self isUndoRegistrationEnabled]) {
        return;
    }

    NSUndoAction *action = [[[NSUndoAction alloc] init] autorelease];

    action->_target = target;
    action->_handler = [handler copy];
    [self _addAction:action];
}

- (void)_registerUndoInvocation:(NSInvocation *)invocation target:(id)target {
    if (![self isUndoRegistrationEnabled]) {
        return;
    }

    NSUndoAction *action = [[[NSUndoAction alloc] init] autorelease];

    action->_target = target;
    action->_selector = [invocation selector];
    action->_invocation = [invocation retain];
    [self _addAction:action];
}

- (id)prepareWithInvocationTarget:(id)target {
    NSUndoProxy *proxy = [NSUndoProxy alloc];

    proxy->_manager = self;
    proxy->_target = target;
    return [proxy autorelease];
}

// the open groups stay, whoever opened them will close them
- (void)removeAllActions {
    [_undoStack removeAllObjects];
    [_redoStack removeAllObjects];
    for (NSUndoGroup *group in _openGroups)
        [group->_items removeAllObjects];
    _disableCount = 0;
}

- (void)removeAllActionsWithTarget:(id)target {
    NSMutableArray *stacks[2] = { _undoStack, _redoStack };

    for (int s = 0; s < 2; s++) {
        for (NSUInteger i = [stacks[s] count]; i-- > 0;) {
            NSUndoGroup *group = [stacks[s] objectAtIndex:i];

            [group removeTarget:target];
            if ([group->_items count] == 0)
                [stacks[s] removeObjectAtIndex:i];
        }
    }
    for (NSUndoGroup *group in _openGroups)
        [group removeTarget:target];
}

- (void)beginUndoGrouping {
    // a group an app opens lies inside the one of the event
    if (!_isUndoing && !_isRedoing)
        [self _openEventGroup];
    [self _openGroupByEvent:NO];
}

- (void)endUndoGrouping {
    NSUndoGroup *group = [[[_openGroups lastObject] retain] autorelease];

    if (group == nil)
        [NSException raise:NSInternalInconsistencyException format:@"-[NSUndoManager endUndoGrouping]: no undo group is open"];
    // nobody asked for the group of an event, so nobody is told when it stays empty
    if (group->_byEvent && [group->_items count] == 0) {
        [_openGroups removeLastObject];
        return;
    }
    [self _post:NSUndoManagerCheckpointNotification];
    [self _post:NSUndoManagerWillCloseUndoGroupNotification];
    [_openGroups removeLastObject];
    if ([group->_items count] > 0) {
        if ([_openGroups count] > 0) {
            [((NSUndoGroup *)[_openGroups lastObject])->_items addObject:group];
        } else {
            [_isUndoing ? _redoStack : _undoStack addObject:group];
            [self _dropOldGroups];
        }
    }
    [self _post:NSUndoManagerDidCloseUndoGroupNotification];
}

- (NSInteger)groupingLevel {
    return (NSInteger)[_openGroups count];
}

- (BOOL)groupsByEvent {
    return _groupsByEvent;
}

- (void)setGroupsByEvent:(BOOL)groupsByEvent {
    _groupsByEvent = groupsByEvent;
}

- (void)disableUndoRegistration {
    _disableCount++;
}

- (void)enableUndoRegistration {
    if (_disableCount == 0)
        [NSException raise:NSInternalInconsistencyException format:@"-[NSUndoManager enableUndoRegistration]: registration is not disabled"];
    _disableCount--;
}

- (BOOL)isUndoRegistrationEnabled {
    return _disableCount == 0;
}

- (BOOL)canUndo {
    if ([_undoStack count] > 0)
        return YES;
    if (_isUndoing)
        return NO;
    for (NSUndoGroup *group in _openGroups) {
        if ([group->_items count] > 0)
            return YES;
    }
    return NO;
}

- (BOOL)canRedo {
    // clients register what they still hold back, and that clears the redo stack
    [self _post:NSUndoManagerCheckpointNotification];
    return [_redoStack count] > 0;
}

- (BOOL)isUndoing {
    return _isUndoing;
}

- (BOOL)isRedoing {
    return _isRedoing;
}

// performs a group, what is registered meanwhile becomes one group that does the opposite
- (void)_perform:(NSUndoGroup *)group flag:(BOOL *)flag will:(NSString *)will did:(NSString *)did {
    NSArray *open = [[_openGroups copy] autorelease];
    NSUndoGroup *opposite = nil;

    [self _post:NSUndoManagerCheckpointNotification];
    [self _post:will];
    *flag = YES;
    @try {
        [_openGroups removeAllObjects];
        [self _openGroupByEvent:NO];
        opposite = [_openGroups lastObject];
        [opposite setName:group->_name];
        [group perform];
        while ([_openGroups count] > 0)
            [self endUndoGrouping];
    } @finally {
        *flag = NO;
        [_openGroups setArray:open];
    }
    [self _post:did];
}

- (void)undoNestedGroup {
    NSMutableArray *from = _undoStack;

    if (_isUndoing || _isRedoing)
        [NSException raise:NSInternalInconsistencyException format:@"-[NSUndoManager undoNestedGroup]: an undo or redo is running"];
    if ([_openGroups count] > 0) {
        // inside an open group only a closed one at its end can be undone, not single actions
        from = ((NSUndoGroup *)[_openGroups lastObject])->_items;
        if (![[from lastObject] isKindOfClass:[NSUndoGroup class]])
            [NSException raise:NSInternalInconsistencyException format:@"-[NSUndoManager undoNestedGroup]: the last undo group is still open"];
    }

    NSUndoGroup *group = [[[from lastObject] retain] autorelease];

    if (group == nil)
        return;
    [from removeLastObject];
    [self _perform:group flag:&_isUndoing will:NSUndoManagerWillUndoChangeNotification did:NSUndoManagerDidUndoChangeNotification];
}

- (void)undo {
    if ([_openGroups count] == 1 && !_isUndoing && !_isRedoing)
        [self endUndoGrouping];
    if ([_openGroups count] > 0)
        [NSException raise:NSInternalInconsistencyException format:@"-[NSUndoManager undo]: more than one undo group is open"];
    [self undoNestedGroup];
}

- (void)redo {
    if (_isUndoing || _isRedoing)
        [NSException raise:NSInternalInconsistencyException format:@"-[NSUndoManager redo]: an undo or redo is running"];
    [self _closeEventGroup];

    NSUndoGroup *group = [[[_redoStack lastObject] retain] autorelease];

    if (group == nil)
        return;
    [_redoStack removeLastObject];
    [self _perform:group flag:&_isRedoing will:NSUndoManagerWillRedoChangeNotification did:NSUndoManagerDidRedoChangeNotification];
}

- (NSUInteger)levelsOfUndo {
    return _levelsOfUndo;
}

- (void)setLevelsOfUndo:(NSUInteger)levels {
    _levelsOfUndo = levels;
    [self _dropOldGroups];
}

- (NSArray *)runLoopModes {
    return _runLoopModes;
}

- (void)setRunLoopModes:(NSArray *)modes {
    modes = [modes copy];
    [_runLoopModes release];
    _runLoopModes = modes;
}

// the name belongs to the whole of what one undo reverts, often it comes before the first action
- (void)setActionName:(NSString *)name {
    [self _openEventGroup];
    [[_openGroups count] > 0 ? [_openGroups objectAtIndex:0] : [_undoStack lastObject] setName:name];
}

// the group the next undo reverts, an open one counts when something is in it
- (NSUndoGroup *)_nextUndoGroup {
    NSUndoGroup *open = !_isUndoing && !_isRedoing && [_openGroups count] > 0 ? [_openGroups objectAtIndex:0] : nil;

    return open != nil && [self canUndo] && [open->_items count] > 0 ? open : [_undoStack lastObject];
}

- (NSString *)undoActionName {
    NSUndoGroup *group = [self _nextUndoGroup];

    return group != nil && group->_name != nil ? group->_name : @"";
}

- (NSString *)redoActionName {
    NSUndoGroup *group = [_redoStack lastObject];

    return group != nil && group->_name != nil ? group->_name : @"";
}

- (void)setActionIsDiscardable:(BOOL)discardable {
    NSUndoGroup *group = [_openGroups count] > 0 ? [_openGroups lastObject] : [_undoStack lastObject];
    NSUndoAction *action = [group lastAction];

    if (action != nil)
        action->_discardable = discardable;
}

- (BOOL)undoActionIsDiscardable {
    return [[self _nextUndoGroup] isDiscardable];
}

- (BOOL)redoActionIsDiscardable {
    return [[_redoStack lastObject] isDiscardable];
}

- (NSString *)undoMenuTitleForUndoActionName:(NSString *)name {
    return [name length] > 0 ? [@"Undo " stringByAppendingString:name] : @"Undo";
}

- (NSString *)redoMenuTitleForUndoActionName:(NSString *)name {
    return [name length] > 0 ? [@"Redo " stringByAppendingString:name] : @"Redo";
}

// nil when there is nothing to undo, as documented
- (NSString *)undoMenuItemTitle {
    if (![self canUndo])
        return nil;
    return [self undoMenuTitleForUndoActionName:[self undoActionName]];
}

- (NSString *)redoMenuItemTitle {
    if (![self canRedo])
        return nil;
    return [self redoMenuTitleForUndoActionName:[self redoActionName]];
}

- (NSUndoManager *)nextUndoManager {
    return _chainedUndoManager;
}

- (void)setNextUndoManager:(NSUndoManager *)undoManager {
    _chainedUndoManager = undoManager;
}

@end
