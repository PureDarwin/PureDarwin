// SpriteKit.m - nodes keep their tree and properties, actions finish at once and run their blocks, SKView draws nothing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "SpriteKit.h"

@implementation SKNode {
    NSMutableArray *_children;
    SKNode *_parent;
}
@synthesize position = _position, name = _name;
- (NSArray *)children { return _children ? [[_children copy] autorelease] : @[]; }
- (void)addChild:(SKNode *)node
{
    if (!_children)
        _children = [[NSMutableArray alloc] init];
    [node removeFromParent];
    node->_parent = self;
    [_children addObject:node];
}
- (void)removeFromParent
{
    SKNode *p = _parent;
    if (!p)
        return;
    _parent = nil;
    [p->_children removeObjectIdenticalTo:self];
}
- (void)runAction:(id)action
{
    if ([action respondsToSelector:@selector(_runOnNode:)])
        [action performSelector:@selector(_runOnNode:) withObject:self];
}
- (void)removeAllActions { }
- (void)dealloc
{
    for (SKNode *c in _children)
        c->_parent = nil;
    [_children release];
    [_name release];
    [super dealloc];
}
@end

@implementation SKScene
@synthesize size = _size, backgroundColor = _backgroundColor;
- (instancetype)initWithSize:(CGSize)size
{
    if ((self = [super init]))
        _size = size;
    return self;
}
- (void)dealloc
{
    [_backgroundColor release];
    [super dealloc];
}
@end

@implementation SKEmitterNode
@synthesize particleBirthRate = _particleBirthRate, particleTexture = _particleTexture, particleColorSequence = _particleColorSequence;
- (void)resetSimulation { }
- (void)dealloc
{
    [_particleTexture release];
    [_particleColorSequence release];
    [super dealloc];
}
@end

@implementation SKTexture {
    CGSize _size;
}
+ (instancetype)textureWithImage:(NSImage *)image
{
    SKTexture *t = [[[self alloc] init] autorelease];
    t->_size = image ? image.size : CGSizeMake(0, 0);
    return t;
}
+ (instancetype)textureWithImageNamed:(NSString *)name
{
    return [self textureWithImage:[NSImage imageNamed:name]];
}
- (CGSize)size { return _size; }
@end

@implementation SKKeyframeSequence
- (instancetype)initWithKeyframeValues:(NSArray *)values times:(NSArray *)times
{
    return [super init];
}
@end

// an action applies its end state to the node at once
@implementation SKAction {
    NSArray *_steps;
    dispatch_block_t _block;
    BOOL _removes;
}
@synthesize duration = _duration;
+ (SKAction *)waitForDuration:(NSTimeInterval)duration
{
    SKAction *a = [[[self alloc] init] autorelease];
    a.duration = duration;
    return a;
}
+ (SKAction *)sequence:(NSArray *)actions
{
    SKAction *a = [[[self alloc] init] autorelease];
    a->_steps = [actions copy];
    return a;
}
+ (SKAction *)fadeOutWithDuration:(NSTimeInterval)duration
{
    return [self waitForDuration:duration];
}
+ (SKAction *)removeFromParent
{
    SKAction *a = [[[self alloc] init] autorelease];
    a->_removes = YES;
    return a;
}
+ (SKAction *)runBlock:(dispatch_block_t)block
{
    SKAction *a = [[[self alloc] init] autorelease];
    a->_block = [block copy];
    return a;
}
- (void)_runOnNode:(SKNode *)node
{
    for (SKAction *s in _steps)
        [s _runOnNode:node];
    if (_block)
        _block();
    if (_removes)
        [node removeFromParent];
}
- (void)dealloc
{
    [_steps release];
    [_block release];
    [super dealloc];
}
@end

@implementation SKView
@synthesize scene = _scene, allowsTransparency = _allowsTransparency, paused = _paused;
- (void)presentScene:(SKScene *)scene
{
    [_scene autorelease];
    _scene = [scene retain];
}
- (void)dealloc
{
    [_scene release];
    [super dealloc];
}
@end
