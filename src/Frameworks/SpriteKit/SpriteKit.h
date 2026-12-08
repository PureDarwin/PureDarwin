// SpriteKit.h - the node tree and a view that does not render it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

@interface SKNode : NSResponder
@property CGPoint position;
@property (copy) NSString *name;
@property (readonly) NSArray *children;
- (void)addChild:(SKNode *)node;
- (void)removeFromParent;
- (void)runAction:(id)action;
- (void)removeAllActions;
@end

@interface SKScene : SKNode
- (instancetype)initWithSize:(CGSize)size;
@property CGSize size;
@property (retain) NSColor *backgroundColor;
@end

@interface SKEmitterNode : SKNode
@property CGFloat particleBirthRate;
@property (retain) id particleTexture;
@property (retain) id particleColorSequence;
- (void)resetSimulation;
@end

@interface SKTexture : NSObject
+ (instancetype)textureWithImage:(NSImage *)image;
+ (instancetype)textureWithImageNamed:(NSString *)name;
@property (readonly) CGSize size;
@end

@interface SKKeyframeSequence : NSObject
- (instancetype)initWithKeyframeValues:(NSArray *)values times:(NSArray *)times;
@end

@interface SKAction : NSObject
+ (SKAction *)waitForDuration:(NSTimeInterval)duration;
+ (SKAction *)sequence:(NSArray *)actions;
+ (SKAction *)fadeOutWithDuration:(NSTimeInterval)duration;
+ (SKAction *)removeFromParent;
+ (SKAction *)runBlock:(dispatch_block_t)block;
@property NSTimeInterval duration;
@end

@interface SKView : NSView
- (void)presentScene:(SKScene *)scene;
@property (readonly) SKScene *scene;
@property BOOL allowsTransparency;
@property BOOL paused;
@end
