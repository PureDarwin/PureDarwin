/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/Foundation.h>
#import <AppKit/NSEvent.h>

@class NSMenu, NSUndoManager;

@class NSUserActivity;

NS_ASSUME_NONNULL_BEGIN


@interface NSResponder : NSObject {
    id _nextResponder;
    NSUserActivity *_userActivity;
}

- (nullable NSResponder *)nextResponder;

- (nullable NSMenu *)menu;
- (nullable NSUndoManager *)undoManager;

- (void)setNextResponder:(NSResponder *)responder;
- (void)setMenu:(NSMenu *)menu;
- (NSUserActivity *)userActivity;
- (void)setUserActivity:(NSUserActivity *)userActivity;

- validRequestorForSendType:(NSString *)sendType returnType:(NSString *)returnType;

- (void)interpretKeyEvents:(NSArray *)events;
- (BOOL)performKeyEquivalent:(NSEvent *)event;
- (BOOL)tryToPerform:(SEL)action with:(id)object;
- (id)supplementalTargetForAction:(SEL)action sender:(id)sender;
- (void)noResponderFor:(SEL)action;

- (BOOL)acceptsFirstResponder;
- (BOOL)becomeFirstResponder;
- (BOOL)resignFirstResponder;

- (void)flagsChanged:(NSEvent *)event;

- (NSError *)willPresentError:(NSError *)error;
- (BOOL)presentError:(NSError *)error;
- (void)presentError:(NSError *)error modalForWindow:(NSWindow *)window delegate:(id)delegate didPresentSelector:(SEL)selector contextInfo:(void *)info;

- (void)keyUp:(NSEvent *)event;
- (void)keyDown:(NSEvent *)event;

- (void)cursorUpdate:(NSEvent *)event;
- (void)scrollWheel:(NSEvent *)event;
- (void)magnifyWithEvent:(NSEvent *)event;
- (void)rotateWithEvent:(NSEvent *)event;
- (void)swipeWithEvent:(NSEvent *)event;
- (void)beginGestureWithEvent:(NSEvent *)event;
- (void)endGestureWithEvent:(NSEvent *)event;
- (void)smartMagnifyWithEvent:(NSEvent *)event;
- (void)pressureChangeWithEvent:(NSEvent *)event;
- (void)tabletPoint:(NSEvent *)event;
- (void)tabletProximity:(NSEvent *)event;
- (void)quickLookWithEvent:(NSEvent *)event;
- (void)touchesBeganWithEvent:(NSEvent *)event;
- (void)touchesMovedWithEvent:(NSEvent *)event;
- (void)touchesEndedWithEvent:(NSEvent *)event;
- (void)touchesCancelledWithEvent:(NSEvent *)event;

- (void)mouseUp:(NSEvent *)event;
- (void)mouseDown:(NSEvent *)event;
- (void)mouseMoved:(NSEvent *)event;
- (void)mouseEntered:(NSEvent *)event;
- (void)mouseExited:(NSEvent *)event;
- (void)mouseDragged:(NSEvent *)event;

- (void)rightMouseUp:(NSEvent *)event;
- (void)rightMouseDown:(NSEvent *)event;
- (void)rightMouseDragged:(NSEvent *)event;
- (void)otherMouseUp:(NSEvent *)event;
- (void)otherMouseDown:(NSEvent *)event;
- (void)otherMouseDragged:(NSEvent *)event;

@end

@interface NSResponder (NSResponder_keyBindings)

- (void)doCommandBySelector:(SEL)selector;

- (void)insertText:(NSString *)text;
- (void)insertNewline:(id)sender;
- (void)insertNewlineIgnoringFieldEditor:(id)sender;
- (void)insertTab:(id)sender;
- (void)insertTabIgnoringFieldEditor:(id)sender;
- (void)insertBacktab:(id)sender;
- (void)insertParagraphSeparator:(id)sender;

- (void)deleteForward:(id)sender;
- (void)deleteBackward:(id)sender;
- (void)deleteWordForward:(id)sender;
- (void)deleteWordBackward:(id)sender;
- (void)deleteToBeginningOfLine:(id)sender;
- (void)deleteToEndOfLine:(id)sender;
- (void)deleteToBeginningOfParagraph:(id)sender;
- (void)deleteToEndOfParagraph:(id)sender;

- (void)transpose:(id)sender;
- (void)transposeWords:(id)sender;

- (void)indent:(id)sender;
- (void)complete:(id)sender;
- (void)yank:(id)sender;

- (void)cancelOperation:(id)sender;
- (void)uppercaseWord:(id)sender;
- (void)lowercaseWord:(id)sender;
- (void)capitalizeWord:(id)sender;
- (void)changeCaseOfLetter:(id)sender;

- (void)setMark:(id)sender;
- (void)deleteToMark:(id)sender;
- (void)selectToMark:(id)sender;
- (void)swapWithMark:(id)sender;

- (void)selectWord:(id)sender;
- (void)selectLine:(id)sender;
- (void)selectParagraph:(id)sender;
- (void)selectAll:(id)sender;
- (void)centerSelectionInVisibleArea:(id)sender;

- (void)moveUpAndModifySelection:(id)sender;
- (void)moveDownAndModifySelection:(id)sender;

- (void)moveForwardAndModifySelection:(id)sender;
- (void)moveBackwardAndModifySelection:(id)sender;
- (void)moveRightAndModifySelection:(id)sender;
- (void)moveLeftAndModifySelection:(id)sender;

- (void)moveWordForwardAndModifySelection:(id)sender;
- (void)moveWordBackwardAndModifySelection:(id)sender;
- (void)moveWordRightAndModifySelection:(id)sender;
- (void)moveWordLeftAndModifySelection:(id)sender;

- (void)moveUp:(id)sender;
- (void)moveDown:(id)sender;
- (void)moveLeft:(id)sender;
- (void)moveRight:(id)sender;
- (void)moveForward:(id)sender;
- (void)moveBackward:(id)sender;

- (void)moveWordForward:(id)sender;
- (void)moveWordBackward:(id)sender;
- (void)moveWordRight:(id)sender;
- (void)moveWordLeft:(id)sender;

- (void)moveToBeginningOfLine:(id)sender;
- (void)moveToEndOfLine:(id)sender;

- (void)moveToBeginningOfParagraph:(id)sender;
- (void)moveToEndOfParagraph:(id)sender;

- (void)moveToBeginningOfDocument:(id)sender;
- (void)moveToEndOfDocument:(id)sender;

- (void)pageUp:(id)sender;
- (void)pageDown:(id)sender;

- (void)scrollPageUp:(id)sender;
- (void)scrollPageDown:(id)sender;
- (void)scrollLineUp:(id)sender;
- (void)scrollLineDown:(id)sender;

- (void)scrollToBeginningOfDocument:(id)sender;
- (void)scrollToEndOfDocument:(id)sender;

- (void)noop:(id)sender;

- (void)moveToEndOfDocumentAndModifySelection:(id)sender; // n.b.:
- (void)moveToBeginningOfDocumentAndModifySelection:(id)sender; // these aren't in OSX (can't hurt)

@end


NS_ASSUME_NONNULL_END
