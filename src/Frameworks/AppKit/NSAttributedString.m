/* Copyright (c) 2006-2009 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSAttributedString.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSParagraphStyle.h>
#import <AppKit/NSStringDrawer.h>
#import <AppKit/NSTextAttachment.h>
#import <AppKit/NSRichTextReader.h>
#import <AppKit/NSRichTextWriter.h>
#import <AppKit/NSRaise.h>

// in NSStockAppAdditions.m
extern NSString *const NSCharacterEncodingDocumentAttribute;
@interface NSMutableAttributedString (PDDocumentReading)
- (BOOL)readFromData:(NSData *)data options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error;
- (BOOL)readFromURL:(NSURL *)url options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error;
@end

NSString * const NSFontAttributeName=@"NSFontAttributeName"; 
NSString * const NSParagraphStyleAttributeName=@"NSParagraphStyleAttributeName";
NSString * const NSForegroundColorAttributeName=@"NSForegroundColorAttributeName";
NSString * const NSBackgroundColorAttributeName=@"NSBackgroundColorAttributeName";
NSString * const NSUnderlineStyleAttributeName=@"NSUnderlineStyleAttributeName";
NSString * const NSUnderlineColorAttributeName=@"NSUnderlineColorAttributeName";
NSString * const NSAttachmentAttributeName=@"NSAttachmentAttributeName";
NSString * const NSKernAttributeName=@"NSKernAttributeName";
NSString * const NSLigatureAttributeName=@"NSLigatureAttributeName";
NSString * const NSStrikethroughStyleAttributeName=@"NSStrikethroughStyleAttributeName";
NSString * const NSStrikethroughColorAttributeName=@"NSStrikethroughColorAttributeName";
NSString * const NSObliquenessAttributeName=@"NSObliquenessAttributeName";
NSString * const NSStrokeWidthAttributeName=@"NSStrokeWidthAttributeName";
NSString * const NSStrokeColorAttributeName=@"NSStrokeColorAttributeName";
NSString * const NSBaselineOffsetAttributeName=@"NSBaselineOffsetAttributeName";
NSString * const NSSuperscriptAttributeName=@"NSSuperscriptAttributeName";
NSString * const NSLinkAttributeName=@"NSLinkAttributeName";
NSString * const NSShadowAttributeName=@"NSShadowAttributeName";
NSString * const NSExpansionAttributeName=@"NSExpansionAttributeName";
NSString * const NSCursorAttributeName=@"NSCursorAttributeName";
NSString * const NSToolTipAttributeName=@"NSToolTipAttributeName";
NSString * const NSBackgroundColorDocumentAttribute=@"NSBackgroundColorDocumentAttribute";
NSString * const NSDocumentTypeDocumentAttribute=@"DocumentType";
NSAttributedStringDocumentType const NSPlainTextDocumentType=@"NSPlainText";
NSAttributedStringDocumentType const NSHTMLTextDocumentType=@"NSHTML";
NSAttributedStringDocumentType const NSRTFTextDocumentType=@"NSRTF";
NSAttributedStringDocumentType const NSRTFDTextDocumentType=@"NSRTFD";
NSAttributedStringDocumentReadingOptionKey const NSDocumentTypeDocumentOption=@"DocumentType";
NSAttributedStringDocumentReadingOptionKey const NSCharacterEncodingDocumentOption=@"CharacterEncoding";
NSString * const NSSpellingStateAttributeName=@"NSSpellingStateAttributeName"; // temporary attribute

@implementation NSAttributedString(NSAttributedString_AppKit)

#pragma mark -
#pragma mark Creating an NSAttributedString

+(NSAttributedString *)attributedStringWithAttachment:(NSTextAttachment *)attachment {
   unichar       unicode=NSAttachmentCharacter;
   NSString     *string=[NSString stringWithCharacters:&unicode length:1];
   NSDictionary *attributes=[NSDictionary dictionaryWithObject:attachment forKey:NSAttachmentAttributeName];
   
   return [[[self alloc] initWithString:string attributes:attributes] autorelease];
}

// the document readers are NSMutableAttributedString's, the result is copied into this one
-initWithData:(NSData *)data options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error {
   NSMutableAttributedString *text=[[[NSMutableAttributedString alloc] init] autorelease];

   if(![text readFromData:data options:options documentAttributes:attributes error:error]){
    [self release];
    return nil;
   }
   return [self initWithAttributedString:text];
}

-initWithDocFormat:(NSData *)werd documentAttributes:(NSDictionary **)attributes {
   NSUnimplementedMethod();
   return nil;
}

-initWithHTML:(NSData *)html baseURL:(NSURL *)url documentAttributes:(NSDictionary **)attributes {
   NSUnimplementedMethod();
   return nil;
}

-initWithHTML:(NSData *)html documentAttributes:(NSDictionary **)attributes {
   NSUnimplementedMethod();
   return nil;
}

-initWithHTML:(NSData *)html options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes {
   NSUnimplementedMethod();
   return nil;
}

-initWithPath:(NSString *)path documentAttributes:(NSDictionary **)attributes {
   NSAttributedString *string=[NSRichTextReader attributedStringWithContentsOfFile:path];
   if(string==nil){
    [self release];
    return nil;
   }
   return [self initWithAttributedString:string];
}

-initWithRTF:(NSData *)rtf documentAttributes:(NSDictionary **)attributes {
    NSAttributedString *string=[NSRichTextReader attributedStringWithData:rtf];
    if(string==nil){
        [self release];
        return nil;
    }
    return [self initWithAttributedString:string];
}

-initWithRTFD:(NSData *)rtfd documentAttributes:(NSDictionary **)attributes {
   NSUnimplementedMethod();
   return nil;
}

-initWithRTFDFileWrapper:(NSFileWrapper *)wrapper documentAttributes:(NSDictionary **)attributes {
   NSUnimplementedMethod();
   return nil;
}

-initWithURL:(NSURL *)url documentAttributes:(NSDictionary **)attributes {
   return [self initWithURL:url options:nil documentAttributes:attributes error:NULL];
}

-initWithURL:(NSURL *)url options:(NSDictionary *)options documentAttributes:(NSDictionary **)attributes error:(NSError **)error {
   NSMutableAttributedString *text=[[[NSMutableAttributedString alloc] init] autorelease];

   if(![text readFromURL:url options:options documentAttributes:attributes error:error]){
    [self release];
    return nil;
   }
   return [self initWithAttributedString:text];
}

#pragma mark -
#pragma mark Retrieving Font Attribute Information

-(BOOL)containsAttachments {
	NSUnimplementedMethod();
	return NO;
}

-(NSDictionary *)fontAttributesInRange:(NSRange)range {
	NSUnimplementedMethod();
	return nil;
}

-(NSDictionary *)rulerAttributesInRange:(NSRange)range {
	NSUnimplementedMethod();
	return nil;
}

#pragma mark -
#pragma mark Calculating Linguistic Units

-(NSRange)doubleClickAtIndex:(NSUInteger)location {
	NSRange   result=NSMakeRange(location,0);
	NSString *string=[self string];
	NSUInteger  length=[string length];
	unichar   character=[string characterAtIndex:location];
	NSCharacterSet *set;
	BOOL      expand=NO;
	
	set=[NSCharacterSet alphanumericCharacterSet];
	if([set characterIsMember:character])
		expand=YES;
	else {
		set=[NSCharacterSet whitespaceCharacterSet];
		if([set characterIsMember:character])
			expand=YES;
	}
	
	if(expand){
		for(;result.location!=0;result.location--,result.length++) {
			if(![set characterIsMember:[string characterAtIndex:result.location-1]])
				break;
		}
		
		for(;NSMaxRange(result)<length;result.length++){
			if(![set characterIsMember:[string characterAtIndex:NSMaxRange(result)]])
				break;
		}
	}
	else if(location<length)
		result.length=1;
	
	return result;
}

-(NSUInteger)lineBreakBeforeIndex:(NSUInteger)index withinRange:(NSRange)range {
	NSUnimplementedMethod();
	return 0;
}

-(NSUInteger)lineBreakByHyphenatingBeforeIndex:(NSUInteger)index withinRange:(NSRange)range {
	NSUnimplementedMethod();
	return 0;
}

/* as usual, the documentation says one thing and the system behaves differently, this is the way i think it should work... (dwy 5/11/2003) */
-(NSUInteger)nextWordFromIndex:(NSUInteger)location forward:(BOOL)forward {
    NSCharacterSet *alpha = [NSCharacterSet alphanumericCharacterSet];
    NSString *string = [self string];
    NSInteger i = location, length = [self length];
    enum {
        STATE_INIT,	// skipping all whitespace
        STATE_ALNUM,	// body of word
        STATE_SPACE	// word delimiter
    } state = STATE_ALNUM;
	
    if (location == 0 && forward == NO) {
		//        NSLog(@"sanity check: location == 0 && forward == NO");
        return location;
    }
    if (location >= [self length]) {
		//        NSLog(@"sanity check: location >= [self length] && forward == YES");
        if (forward == YES)
            return [self length];
        else
            location = [self length]-1;
    }
	
    if (forward) {
        if (![alpha characterIsMember:[string characterAtIndex:location]])
            state = STATE_INIT;
        
        for (; i < length; ++i) {
            unichar ch = [string characterAtIndex:i];
            switch (state) {
                case STATE_INIT:
                    if (![alpha characterIsMember:ch])
                        state = STATE_ALNUM;
                    break;
                case STATE_ALNUM:
                    if ([alpha characterIsMember:ch])
                        state = STATE_SPACE;
                    break;
                case STATE_SPACE:
                    if (![alpha characterIsMember:ch])
                        return i;
            }
        }
		
        return length;
    }
    else {
        i--;
        if (![alpha characterIsMember:[string characterAtIndex:location]])
            state = STATE_INIT;
		
        for (; i >= 0; i--) {
            unichar ch = [string characterAtIndex:i];
            switch (state) {
                case STATE_INIT:
                    if (![alpha characterIsMember:ch])
                        state = STATE_ALNUM;
                    break;
                case STATE_ALNUM:
                    if ([alpha characterIsMember:ch])
                        state = STATE_SPACE;
                    break;
                case STATE_SPACE:
                    if (![alpha characterIsMember:ch])
                        return i+1;
            }
        }
		
        return 0;
    }
	
    return NSNotFound;
}

#pragma mark -
#pragma mark Calculating Ranges

-(NSInteger)itemNumberInTextList:(NSTextList *)list atIndex:(NSUInteger)index {
   NSUnimplementedMethod();
   return 0;
}

-(NSRange)rangeOfTextBlock:(NSTextBlock *)block atIndex:(NSUInteger)index {
   NSUnimplementedMethod();
   return NSMakeRange(0,0);
}

-(NSRange)rangeOfTextList:(NSTextList *)list atIndex:(NSUInteger)index {
   NSUnimplementedMethod();
   return NSMakeRange(0,0);
}

-(NSRange)rangeOfTextTable:(NSTextTable *)table atIndex:(NSUInteger)index {
   NSUnimplementedMethod();
   return NSMakeRange(0,0);
}

#pragma mark -
#pragma mark Generating Data

-(NSFileWrapper *)RTFDFileWrapperFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
   NSUnimplementedMethod();
   return nil;
}

-(NSData *)RTFDFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
    return [NSRichTextWriter dataWithAttributedString: self range:range];
}

-(NSData *)RTFFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
    return [NSRichTextWriter dataWithAttributedString: self range:range];
}


// RTF through the RTF writer, plain text in the encoding the attributes name (UTF-8 by default)
-(NSData *)dataFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes error:(NSError **)error {
   NSString *type=[attributes objectForKey:NSDocumentTypeDocumentAttribute];
   NSData   *data=nil;

   if(type==nil || [type isEqualToString:NSRTFTextDocumentType])
    data=[self RTFFromRange:range documentAttributes:attributes];
   else if([type isEqualToString:NSPlainTextDocumentType]){
    NSNumber *encoding=[attributes objectForKey:NSCharacterEncodingDocumentAttribute];

    data=[[[self string] substringWithRange:range] dataUsingEncoding:encoding?[encoding unsignedIntegerValue]:NSUTF8StringEncoding];
   }
   if(data==nil && error!=NULL)
    *error=[NSError errorWithDomain:NSCocoaErrorDomain code:66062 userInfo:nil];
   return data;
}

-(NSData *)docFormatFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes {
   NSUnimplementedMethod();
   return 0;
}

// RTFD is a directory holding TXT.rtf, every other type a single file
-(NSFileWrapper *)fileWrapperFromRange:(NSRange)range documentAttributes:(NSDictionary *)attributes error:(NSError **)error {
   NSString *type=[attributes objectForKey:NSDocumentTypeDocumentAttribute];
   NSData   *data;

   if([type isEqualToString:NSRTFDTextDocumentType]){
    NSFileWrapper *rtf=[[[NSFileWrapper alloc] initRegularFileWithContents:[self RTFFromRange:range documentAttributes:attributes]] autorelease];

    [rtf setPreferredFilename:@"TXT.rtf"];
    return [[[NSFileWrapper alloc] initDirectoryWithFileWrappers:[NSDictionary dictionaryWithObject:rtf forKey:@"TXT.rtf"]] autorelease];
   }
   if((data=[self dataFromRange:range documentAttributes:attributes error:error])==nil)
    return nil;
   return [[[NSFileWrapper alloc] initRegularFileWithContents:data] autorelease];
}

#pragma mark -
#pragma mark Drawing the string

- (void)drawAtPoint:(NSPoint)point
{
	NSStringDrawer* drawer = [NSStringDrawer sharedStringDrawer];
	[drawer drawAttributedString: self atPoint: point inSize: NSZeroSize];
}

- (void)drawInRect:(NSRect)rect
{
	NSStringDrawer* drawer = [NSStringDrawer sharedStringDrawer];
	[drawer drawAttributedString: self inRect: rect];
}

- (void)drawWithRect:(NSRect)rect options:(NSStringDrawingOptions)options
{
	NSStringDrawer* drawer = [NSStringDrawer sharedStringDrawer];
	[drawer drawAttributedString: self inRect: rect];
}

- (NSSize)size
{
	NSStringDrawer* drawer = [NSStringDrawer sharedStringDrawer];
	NSSize size = [drawer sizeOfAttributedString: self inSize:NSZeroSize];
	return size;
}

#pragma mark -
#pragma mark Getting the Bounding Rectangle of Rendered Strings

// laid out in a container of size, a zero dimension being unbounded, as macOS treats it
-(NSRect)boundingRectWithSize:(NSSize)size options:(NSStringDrawingOptions)options {
	extern const float NSStringDrawerLargeDimension;
	NSSize box = NSMakeSize(size.width > 0 ? size.width : NSStringDrawerLargeDimension,
	                        size.height > 0 ? size.height : NSStringDrawerLargeDimension);
	NSSize used = [[NSStringDrawer sharedStringDrawer] sizeOfAttributedString:self inSize:box];
	return NSMakeRect(0, 0, used.width, used.height);
}

#pragma mark -
#pragma mark Testing String Data Sources

+ (NSArray*)textTypes
{
	NSUnimplementedMethod();
	return nil;
}

+ (NSArray*)textUnfilteredTypes
{
	NSUnimplementedMethod();
	return nil;
}

#pragma mark -
#pragma mark Deprecated in 10.5

+(NSArray *)textFileTypes {
	NSUnimplementedMethod();
	return nil;
}

+(NSArray *)textPasteboardTypes {
	NSUnimplementedMethod();
	return nil;
}

+(NSArray *)textUnfilteredFileTypes {
	NSUnimplementedMethod();
	return nil;
}

+(NSArray *)textUnfilteredPasteboardTypes {
	NSUnimplementedMethod();
	return nil;
}


@end

#pragma mark -
#pragma mark Private

NSFont *NSFontAttributeInDictionary(NSDictionary *dictionary) {
   NSFont *font=[dictionary objectForKey:NSFontAttributeName];

   // a CTFont stands in for an NSFont on macOS (toll-free bridged), Qt puts them in its attributes: the NSFont of the same
   // face and size takes its place, as the text system only knows NSFont
   if(font!=nil && ![font isKindOfClass:[NSFont class]] && [font respondsToSelector:@selector(copyName)] &&
      [font respondsToSelector:@selector(pointSize)]){
    NSString *name=[(id)font performSelector:@selector(copyName)];
    CGFloat   size=[(NSFont *)font pointSize];

    font=[NSFont fontWithName:name size:size];
    [name release];
   }
   if(font==nil)
    font=[NSFont fontWithName:@"Inter-Regular" size:12.0];

   return font;
}

NSColor *NSForegroundColorAttributeInDictionary(NSDictionary *dictionary) {
   NSColor *color=[dictionary objectForKey:NSForegroundColorAttributeName];

   if(color==nil)
    color=[NSColor blackColor];

   return color;
}

NSParagraphStyle *NSParagraphStyleAttributeInDictionary(NSDictionary *dictionary) {
   NSParagraphStyle  *style=[dictionary objectForKey:NSParagraphStyleAttributeName];

   if(style==nil)
    style=[NSParagraphStyle defaultParagraphStyle];

   return style;
}

NSString * const NSMarkedClauseSegmentAttributeName=@"NSMarkedClauseSegment";
NSString * const NSTextInputReplacementRangeAttributeName=@"NSTextInputReplacementRangeAttributeName";
NSString * const NSVerticalGlyphFormAttributeName=@"NSVerticalGlyphForm";
