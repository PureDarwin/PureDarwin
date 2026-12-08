/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <sys/param.h>
#import <AppKit/NSDatePickerCell.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSStringDrawing.h>
#import <AppKit/NSParagraphStyle.h>
#import <AppKit/NSAttributedString.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSGraphicsStyle.h>
#import <Foundation/NSLocale.h>
#import <AppKit/NSInterfaceTheme.h>
#import <AppKit/PDControlDrawing.h>
#import <AppKit/NSAppearance.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSControl.h>
#import <Foundation/NSCalendar.h>
#import <Foundation/NSDateFormatter.h>

@implementation NSDatePickerCell

// a picker made in code shows today's date and time in a bezeled field
-init {
   [super initTextCell:@""];
   _elements=NSYearMonthDayDatePickerElementFlag|NSHourMinuteSecondDatePickerElementFlag;
   _backgroundColor=[[NSColor textBackgroundColor] copy];
   _textColor=[[NSColor textColor] copy];
   _calendar=[[NSCalendar currentCalendar] copy];
   [self setObjectValue:[NSDate date]];
   [self setBezeled:YES];
   [self setEnabled:YES];
   return self;
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if(![coder allowsKeyedCoding]){
    [NSException raise:NSInvalidArgumentException format:@"%@ can not initWithCoder:%@",[self class],[coder class]];
    return self;
   }

   _elements=[coder decodeIntegerForKey:@"NSDatePickerElements"];
   _minDate=[[coder decodeObjectForKey:@"NSMinDate"] copy];
   _backgroundColor=[[coder decodeObjectForKey:@"NSBackgroundColor"] copy];
   _textColor=[[coder decodeObjectForKey:@"NSTextColor"] copy];
   _timeInterval=[coder decodeDoubleForKey:@"NSTimeInterval"];
   _calendar=[[NSCalendar currentCalendar] copy];
   // NSDatePicker has an NSEnabled field,
   [self setEnabled:YES];

   return self;
}

-delegate {
   return _delegate;
}

-(NSDatePickerElementFlags)datePickerElements {
   return _elements;
}

-(NSDatePickerMode)datePickerMode {
   return _mode;
}

-(NSDatePickerStyle)datePickerStyle {
   return _style;
}

-(NSCalendar *)calendar {
   return _calendar;
}

-(NSLocale *)locale {
   return _locale;
}

-(NSDate *)minDate {
   return _minDate;
}

-(NSDate *)maxDate {
   return _maxDate;
}

-(NSDate *)dateValue {
   return [self objectValue];
}

-(NSTimeInterval)timeInterval {
   return 0;
}

-(NSTimeZone *)timeZone {
   return _timeZone;
}

-(BOOL)drawsBackground {
   return _drawsBackground;
}

-(NSColor *)backgroundColor {
   return _backgroundColor;
}

-(NSColor *)textColor {
   return _textColor;
}

-(void)setDelegate:delegate {
   _delegate=delegate;
}

-(void)setDatePickerElements:(NSDatePickerElementFlags)elements {
   _elements=elements;
}

-(void)setDatePickerMode:(NSDatePickerMode)mode {
   _mode=mode;
}

-(void)setDatePickerStyle:(NSDatePickerStyle)style {
   _style=style;
}

-(void)setCalendar:(NSCalendar *)calendar {
   calendar=[calendar copy];
   [_calendar release];
   _calendar=calendar;
}

-(void)setLocale:(NSLocale *)locale {
   locale=[locale copy];
   [_locale release];
   _locale=locale;
}

-(void)setMinDate:(NSDate *)date {
   date=[date copy];
   [_minDate release];
   _minDate=date;
}

-(void)setMaxDate:(NSDate *)date {
   date=[date copy];
   [_maxDate release];
   _maxDate=date;
}

-(void)setDateValue:(NSDate *)date {
   [self setObjectValue:date];
}

-(void)setTimeInterval:(NSTimeInterval)interval {
}

-(void)setTimeZone:(NSTimeZone *)timeZone {
   timeZone=[timeZone copy];
   [_timeZone release];
   _timeZone=timeZone;
}

-(void)setDrawsBackground:(BOOL)flag {
   _drawsBackground=flag;
}

-(void)setBackgroundColor:(NSColor *)color {
   color=[color copy];
   [_backgroundColor release];
   _backgroundColor=color;
}

-(void)setTextColor:(NSColor *)color {
   color=[color copy];
   [_textColor release];
   _textColor=color;
}

static NSSize maxDigitSize(NSDictionary *attributes){
   NSString *digits[10]={
    @"0",@"1",@"2",@"3",@"4",@"5",@"6",@"7",@"8",@"9"
   };
   NSSize result={0};
   NSInteger i;

   for(i=0;i<10;i++){
    NSSize check=[digits[i] sizeWithAttributes:attributes];

    result.width=MAX(result.width,check.width);
    result.height=MAX(result.height,check.height);
   }

   return result;
}

static void drawRoundedSelection(NSRect rect){
   [(PDThemeColor(@"datePickerSelection",NO) ?: [NSColor lightGrayColor]) set];
   NSBezierPath *path=[NSBezierPath bezierPathWithRoundedRect:rect xRadius:3 yRadius:3];
   [path fill];
}

// AM and PM is its own element, a unit NSCalendar does not have
#define PDAmPmUnit ((NSUInteger)1 << 30)

-(NSArray *)_attributedStrings {
   NSMutableArray          *result=[NSMutableArray array];
   NSMutableParagraphStyle *style=[[[NSParagraphStyle defaultParagraphStyle] mutableCopy] autorelease];
   NSMutableDictionary     *attributes=[NSMutableDictionary dictionary];
   NSMutableDictionary     *separatorAttributes;

   [style setAlignment:NSRightTextAlignment];
   [attributes setObject:style forKey:NSParagraphStyleAttributeName];
   if([self font]!=nil)
    [attributes setObject:[self font] forKey:NSFontAttributeName];
   [attributes setObject:[self textColor] forKey:NSForegroundColorAttributeName];

   NSSize digitSize=maxDigitSize(attributes);
   CGFloat digitWidth=digitSize.width;

   separatorAttributes=[[attributes mutableCopy] autorelease];

   if((_elements&NSYearMonthDayDatePickerElementFlag)==NSYearMonthDayDatePickerElementFlag){
    NSUInteger        flags=NSYearCalendarUnit|NSMonthCalendarUnit|NSDayCalendarUnit;
    NSDateComponents *components=[_calendar components:flags fromDate:[self dateValue]];

    NSString *month=[NSString stringWithFormat:@"%d",[components month]];
    NSString *day=[NSString stringWithFormat:@"%d",[components day]];
    NSString *year=[NSString stringWithFormat:@"%d",[components year]];

    [attributes setObject:[NSNumber numberWithUnsignedInteger:[components month]] forKey:@"_value"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:1] forKey:@"_min"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:12] forKey:@"_max"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:NSMonthCalendarUnit] forKey:@"_unit"];
    // month, day and hour keep two digits of room with the number at the right, as macOS pads them
    [attributes setObject:[NSNumber numberWithFloat:digitWidth*2] forKey:@"_width"];
    [attributes setObject:@YES forKey:@"_right"];
    [result addObject:[[[NSAttributedString alloc] initWithString:month attributes:attributes] autorelease]];

    [result addObject:[[[NSAttributedString alloc] initWithString:@"/" attributes:separatorAttributes] autorelease]];

    [attributes setObject:[NSNumber numberWithUnsignedInteger:[components day]] forKey:@"_value"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:1] forKey:@"_min"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:31] forKey:@"_max"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:NSDayCalendarUnit] forKey:@"_unit"];
    [attributes setObject:[NSNumber numberWithFloat:digitWidth*2] forKey:@"_width"];
    [result addObject:[[[NSAttributedString alloc] initWithString:day attributes:attributes] autorelease]];

    [result addObject:[[[NSAttributedString alloc] initWithString:@"/" attributes:separatorAttributes] autorelease]];

    [attributes setObject:[NSNumber numberWithUnsignedInteger:[components year]] forKey:@"_value"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:0] forKey:@"_min"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:9999] forKey:@"_max"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:NSYearCalendarUnit] forKey:@"_unit"];
    // the year, minutes and seconds take the width of their text
    [attributes removeObjectForKey:@"_width"];
    [attributes removeObjectForKey:@"_right"];
    [result addObject:[[[NSAttributedString alloc] initWithString:year attributes:attributes] autorelease]];
   }

   // the time as macOS shows it, 12 hour with AM and PM, each part selectable
   if((_elements&NSHourMinuteDatePickerElementFlag)==NSHourMinuteDatePickerElementFlag){
    NSDateComponents *components=[_calendar components:NSHourCalendarUnit|NSMinuteCalendarUnit|NSSecondCalendarUnit fromDate:[self dateValue]];
    NSInteger hour=[components hour]%12;
    BOOL seconds=(_elements&NSHourMinuteSecondDatePickerElementFlag)==NSHourMinuteSecondDatePickerElementFlag;

    if(hour==0)
     hour=12;
    if([result count]>0)
     [result addObject:[[[NSAttributedString alloc] initWithString:@", " attributes:separatorAttributes] autorelease]];

    [attributes setObject:[NSNumber numberWithInteger:hour] forKey:@"_value"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:1] forKey:@"_min"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:12] forKey:@"_max"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:NSHourCalendarUnit] forKey:@"_unit"];
    [attributes setObject:[NSNumber numberWithFloat:digitWidth*2] forKey:@"_width"];
    [attributes setObject:@YES forKey:@"_right"];
    [result addObject:[[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"%ld",(long)hour] attributes:attributes] autorelease]];
    [result addObject:[[[NSAttributedString alloc] initWithString:@":" attributes:separatorAttributes] autorelease]];

    [attributes setObject:[NSNumber numberWithInteger:[components minute]] forKey:@"_value"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:0] forKey:@"_min"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:59] forKey:@"_max"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:NSMinuteCalendarUnit] forKey:@"_unit"];
    [attributes removeObjectForKey:@"_width"];
    [attributes removeObjectForKey:@"_right"];
    [result addObject:[[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"%02ld",(long)[components minute]] attributes:attributes] autorelease]];

    if(seconds){
     [result addObject:[[[NSAttributedString alloc] initWithString:@":" attributes:separatorAttributes] autorelease]];
     [attributes setObject:[NSNumber numberWithInteger:[components second]] forKey:@"_value"];
     [attributes setObject:[NSNumber numberWithUnsignedInteger:NSSecondCalendarUnit] forKey:@"_unit"];
     [result addObject:[[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"%02ld",(long)[components second]] attributes:attributes] autorelease]];
    }
    [result addObject:[[[NSAttributedString alloc] initWithString:@" " attributes:separatorAttributes] autorelease]];

    NSString *half=[components hour]>=12 ? @"PM" : @"AM";

    [attributes setObject:[NSNumber numberWithInteger:[components hour]>=12] forKey:@"_value"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:0] forKey:@"_min"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:1] forKey:@"_max"];
    [attributes setObject:[NSNumber numberWithUnsignedInteger:PDAmPmUnit] forKey:@"_unit"];
    [attributes removeObjectForKey:@"_right"];
    [attributes setObject:[NSNumber numberWithFloat:ceil([@"PM" sizeWithAttributes:attributes].width)+1] forKey:@"_width"];
    [result addObject:[[[NSAttributedString alloc] initWithString:half attributes:attributes] autorelease]];
   }

   return result;
}

static void getRectsInFrameForAttributesStrings(NSRect *rects,NSRect frame,NSArray *array){
   NSInteger i,count=[array count];
   CGFloat   maxHeight=0;

   for(i=0;i<count;i++){
    NSAttributedString *check=[array objectAtIndex:i];
    NSSize              size=[check size];
    NSDictionary       *attributes=[check attributesAtIndex:0 effectiveRange:NULL];
    NSNumber           *width=[attributes objectForKey:@"_width"];

    if(width==nil)
     rects[i].size=size;
    else {
     rects[i].size.width=[width floatValue];
     rects[i].size.height=size.height;
    }
    maxHeight=MAX(maxHeight,rects[i].size.height);
   }

   NSPoint origin=frame.origin;

   origin.y+=floor((frame.size.height-maxHeight)/2);

   for(i=0;i<count;i++){
    rects[i].origin=origin;
    origin.x+=rects[i].size.width;
   }
}

-(NSRect)_stepperFrameForFrame:(NSRect)frame {
   NSRect stepper=frame;
   stepper.origin.x=NSMaxX(stepper)-15;
   stepper.size.width=15;
   stepper=NSInsetRect(stepper,0,3);
   return stepper;
}

-(NSRect)_bezelFrameForFrame:(NSRect)frame {
   NSRect stepper=[self _stepperFrameForFrame:frame];
   NSRect bezel=frame;

   // a small gap before the stepper, as on macOS
   bezel.size.width-=stepper.size.width+2;
   bezel=NSInsetRect(bezel,1,3);
   return bezel;
}

-(void)drawInteriorWithFrame:(NSRect)frame inView:(NSView *)view {
   NSArray  *array=[self _attributedStrings];
   NSInteger i,count=[array count];
   NSRect    rects[count];

   frame=[self _bezelFrameForFrame:[view bounds]];

   getRectsInFrameForAttributesStrings(rects,NSInsetRect(frame,2,0),array);

   for(i=0;i<count;i++){
    NSAttributedString *string=[array objectAtIndex:i];
    NSDictionary       *attributes=[string attributesAtIndex:0 effectiveRange:NULL];
    NSNumber           *unit=[attributes objectForKey:@"_unit"];

    if([unit unsignedIntegerValue]&_selectedUnit){
     drawRoundedSelection(rects[i]);
    }

    if([[attributes objectForKey:@"_right"] boolValue]){
     NSRect text=rects[i];
     CGFloat w=[string size].width;

     text.origin.x+=MAX(0,NSWidth(text)-w);
     text.size.width=MIN(NSWidth(text),w);
     [string drawInRect:text];
    }
    else
     [string drawInRect:rects[i]];
   }
}

-(void)_multiplyCurrentUnitBy:(NSInteger)multiply add:(NSInteger)addValue {
   NSArray          *array=[self _attributedStrings];
   NSInteger         i,count=[array count];
   NSDate           *current=[self dateValue] ?: [NSDate date];
   NSDateComponents *components=[_calendar components:NSYearCalendarUnit|NSMonthCalendarUnit|NSDayCalendarUnit|NSHourCalendarUnit|NSMinuteCalendarUnit|NSSecondCalendarUnit fromDate:current];
   BOOL              pm=[components hour]>=12;
   NSInteger         hour12=-1;

   for(i=0;i<count;i++){
    NSAttributedString *string=[array objectAtIndex:i];
    NSDictionary       *attributes=[string attributesAtIndex:0 effectiveRange:NULL];
    NSUInteger          unit=[[attributes objectForKey:@"_unit"] unsignedIntegerValue];

    if(unit==0)
     continue;

    NSInteger value=[[attributes objectForKey:@"_value"] integerValue];
    NSInteger min=[[attributes objectForKey:@"_min"] integerValue];
    NSInteger max=[[attributes objectForKey:@"_max"] integerValue];

    if(unit==_selectedUnit){
     // the stepper wraps round, typed digits start again when they overflow
     if(multiply==1){
      value+=addValue;
      if(value>max)
       value=min;
      if(value<min)
       value=max;
     }
     else {
      value=value*multiply+addValue;
      if(value>max)
       value=addValue;
      if(value<min)
       value=min;
     }
    }

    switch(unit){
     case NSYearCalendarUnit:
      [components setYear:value];
      break;

     case NSMonthCalendarUnit:
      [components setMonth:value];
      break;

     case NSDayCalendarUnit:
      [components setDay:value];
      break;

     case NSHourCalendarUnit:
      hour12=value;
      break;

     case NSMinuteCalendarUnit:
      [components setMinute:value];
      break;

     case NSSecondCalendarUnit:
      [components setSecond:value];
      break;

     case PDAmPmUnit:
      pm=(value!=0);
      break;
    }
   }
   if(hour12>=0)
    [components setHour:(hour12%12)+(pm ? 12 : 0)];

   NSDate *date=[_calendar dateFromComponents:components];

   [self setDateValue:date];
}



-(NSRect)_upArrowFrameForStepperFrame:(NSRect)frame {
    int half = frame.size.height/2;
    if (![_controlView isFlipped])
        frame.origin.y += half;
    frame.size.height = half;
    return frame;
}

-(NSRect)_downArrowFrameForStepperFrame:(NSRect)frame {
    int half = frame.size.height/2;
    frame.size.height = half;
    if ([_controlView isFlipped])
        frame.origin.y += half;
    return frame;
}


// the graphical style, a month grid with the header and arrows of macOS 14
#define CAL_HEAD 22.0
#define CAL_DAYS 16.0
#define CAL_ROW  18.0

static NSRect calRow(NSRect frame, BOOL flipped, CGFloat top, CGFloat h) {
   return NSMakeRect(NSMinX(frame), flipped ? NSMinY(frame) + top : NSMaxY(frame) - top - h, NSWidth(frame), h);
}

-(NSDate *)_calendarFirstShownDay {
   NSCalendar *cal=_calendar ?: [NSCalendar currentCalendar];
   NSDateComponents *parts=[cal components:NSCalendarUnitYear|NSCalendarUnitMonth fromDate:[self dateValue] ?: [NSDate date]];
   NSDate *first;
   NSInteger weekday;

   [parts setDay:1];
   first=[cal dateFromComponents:parts];
   weekday=[cal component:NSCalendarUnitWeekday fromDate:first];
   return [cal dateByAddingUnit:NSCalendarUnitDay value:-((weekday-[cal firstWeekday]+7)%7) toDate:first options:0];
}

-(void)_drawCalendarWithFrame:(NSRect)frame inView:(NSView *)view {
   BOOL flipped=[view isFlipped], dark=[[NSAppearance currentDrawingAppearance] _isDark];
   NSCalendar *cal=_calendar ?: [NSCalendar currentCalendar];
   NSDate *value=[self dateValue] ?: [NSDate date];
   NSColor *ink=[NSColor controlTextColor], *dim=[NSColor tertiaryLabelColor];
   NSDateFormatter *fmt=[[[NSDateFormatter alloc] init] autorelease];
   NSRect head=calRow(frame,flipped,0,CAL_HEAD);
   CGFloat colW=NSWidth(frame)/7;
   NSMutableParagraphStyle *centre=[[[NSMutableParagraphStyle alloc] init] autorelease];

   [centre setAlignment:NSCenterTextAlignment];
   PDDrawTextFieldBezel(PDCurrentDrawContext(view),frame,[NSColor textBackgroundColor],0);
   [fmt setLocale:_locale ?: [NSLocale currentLocale]];
   [fmt setDateFormat:@"MMM yyyy"];
   [[fmt stringFromDate:value] drawAtPoint:NSMakePoint(NSMinX(head)+5,NSMinY(head)+3)
     withAttributes:@{ NSFontAttributeName:[NSFont boldSystemFontOfSize:13], NSForegroundColorAttributeName:ink }];

   // back, today and forward, as small marks at the right
   NSRect marks=NSMakeRect(NSMaxX(head)-42,NSMinY(head),36,NSHeight(head));
   CGFloat my=NSMidY(marks);
   NSBezierPath *tri=[NSBezierPath bezierPath];

   [tri moveToPoint:NSMakePoint(NSMinX(marks)+2,my)];
   [tri lineToPoint:NSMakePoint(NSMinX(marks)+7,my+3.5)];
   [tri lineToPoint:NSMakePoint(NSMinX(marks)+7,my-3.5)];
   [tri closePath];
   [tri moveToPoint:NSMakePoint(NSMaxX(marks)-2,my)];
   [tri lineToPoint:NSMakePoint(NSMaxX(marks)-7,my+3.5)];
   [tri lineToPoint:NSMakePoint(NSMaxX(marks)-7,my-3.5)];
   [tri closePath];
   [tri appendBezierPathWithOvalInRect:NSMakeRect(NSMidX(marks)-3.5,my-3.5,7,7)];
   [[NSColor secondaryLabelColor] setFill];
   [tri fill];

   // weekday initials, two letters as macOS shows them
   NSArray *names=[fmt shortWeekdaySymbols];

   if([names count]<7)
    names=@[ @"Sun",@"Mon",@"Tue",@"Wed",@"Thu",@"Fri",@"Sat" ];
   NSRect days=calRow(frame,flipped,CAL_HEAD,CAL_DAYS);
   NSDictionary *small=@{ NSFontAttributeName:[NSFont boldSystemFontOfSize:10], NSForegroundColorAttributeName:[NSColor secondaryLabelColor], NSParagraphStyleAttributeName:centre };

   for(NSInteger i=0;i<7;i++){
    NSString *name=[names objectAtIndex:([cal firstWeekday]-1+i)%7];

    [[name substringToIndex:MIN((NSUInteger)2,[name length])] drawInRect:NSMakeRect(NSMinX(frame)+i*colW,NSMinY(days)+1,colW,NSHeight(days)) withAttributes:small];
   }
   // a path fill blends, NSRectFill would copy the translucent grey as black
   [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:0.1] setFill];
   [NSBezierPath fillRect:NSInsetRect(calRow(frame,flipped,CAL_HEAD+CAL_DAYS,1),4,0)];

   NSDate *day=[self _calendarFirstShownDay];
   NSInteger month=[cal component:NSCalendarUnitMonth fromDate:value];

   for(NSInteger row=0;row<6;row++){
    NSRect line=calRow(frame,flipped,CAL_HEAD+CAL_DAYS+2+row*CAL_ROW,CAL_ROW);

    for(NSInteger col=0;col<7;col++){
     NSRect cell=NSMakeRect(NSMinX(frame)+col*colW,NSMinY(line),colW,CAL_ROW);
     BOOL inMonth=[cal component:NSCalendarUnitMonth fromDate:day]==month;
     BOOL chosen=[cal isDate:day inSameDayAsDate:value];
     BOOL today=[cal isDateInToday:day];
     NSColor *color=today ? [NSColor controlAccentColor] : (inMonth ? ink : dim);

     if(chosen){
      [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:0.12] setFill];
      [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(cell,1,1) xRadius:3 yRadius:3] fill];
     }
     [[NSString stringWithFormat:@"%ld",(long)[cal component:NSCalendarUnitDay fromDate:day]]
      drawInRect:NSMakeRect(NSMinX(cell),NSMinY(cell)+2,colW,CAL_ROW-2)
      withAttributes:@{ NSFontAttributeName:[NSFont systemFontOfSize:11], NSForegroundColorAttributeName:color, NSParagraphStyleAttributeName:centre }];
     day=[cal dateByAddingUnit:NSCalendarUnitDay value:1 toDate:day options:0];
    }
   }
}

// a click picks a day, or moves a month back or forward, or back to today
-(void)_trackCalendarAt:(NSPoint)point inView:(NSView *)view {
   NSRect frame=[view bounds];
   BOOL flipped=[view isFlipped];
   NSCalendar *cal=_calendar ?: [NSCalendar currentCalendar];
   NSDate *value=[self dateValue] ?: [NSDate date], *picked=nil;
   NSRect head=calRow(frame,flipped,0,CAL_HEAD);
   CGFloat colW=NSWidth(frame)/7;

   if(NSPointInRect(point,head)){
    CGFloat x=point.x-(NSMaxX(head)-42);

    if(x>=0 && x<12)
     picked=[cal dateByAddingUnit:NSCalendarUnitMonth value:-1 toDate:value options:0];
    else if(x>=12 && x<24)
     picked=[NSDate date];
    else if(x>=24 && x<40)
     picked=[cal dateByAddingUnit:NSCalendarUnitMonth value:1 toDate:value options:0];
   }
   else {
    CGFloat top=flipped ? point.y-NSMinY(frame) : NSMaxY(frame)-point.y;
    NSInteger row=floor((top-CAL_HEAD-CAL_DAYS-2)/CAL_ROW), col=floor((point.x-NSMinX(frame))/colW);

    if(row>=0 && row<6 && col>=0 && col<7){
     NSDateComponents *time=[cal components:NSCalendarUnitHour|NSCalendarUnitMinute|NSCalendarUnitSecond fromDate:value];
     NSDate *day=[cal dateByAddingUnit:NSCalendarUnitDay value:row*7+col toDate:[self _calendarFirstShownDay] options:0];

     picked=[cal dateBySettingHour:[time hour] minute:[time minute] second:[time second] ofDate:day options:0];
    }
   }
   if(picked!=nil){
    [self setDateValue:picked];
    [(NSControl *)view sendAction:[self action] to:[self target]];
    [view setNeedsDisplay:YES];
   }
}

-(void)drawWithFrame:(NSRect)frame inView:(NSView *)view {
   if(_style==NSClockAndCalendarDatePickerStyle){
    [self _drawCalendarWithFrame:frame inView:view];
    return;
   }
   NSRect stepper=[self _stepperFrameForFrame:frame];
   NSRect bezel=[self _bezelFrameForFrame:frame];

   if(!PDThemeDrawPart(@"datePicker",[self isEnabled] ? nil : @"disabled",bezel,[view isFlipped],NO))
    PDDrawTextFieldBezel(PDCurrentDrawContext(view),bezel,[NSColor textBackgroundColor],0);

   [self drawInteriorWithFrame:frame inView:view];

   // the same stepper NSStepper draws, so a theme's stepper art shows here too
   PDDrawStepper(PDCurrentDrawContext(view),stepper,[self isEnabled],_isUpHighlighted,_isDownHighlighted);
}

-(void)selectComponentUnderPoint:(NSPoint)point inView:(NSView *)view {
   NSArray  *array=[self _attributedStrings];
   NSInteger i,count=[array count];
   NSRect    rects[count];
   NSRect    frame=[self _bezelFrameForFrame:[view bounds]];

   getRectsInFrameForAttributesStrings(rects,NSInsetRect(frame,2,0),array);

   for(i=0;i<count;i++){

    if(NSMouseInRect(point,rects[i],[view isFlipped])){
     NSAttributedString *string=[array objectAtIndex:i];
     NSDictionary       *attributes=[string attributesAtIndex:0 effectiveRange:NULL];
     NSUInteger          unit=[[attributes objectForKey:@"_unit"] unsignedIntegerValue];

     if(unit!=0){
      _selectedUnit=unit;
      break;
     }
    }
   }
}

-(void)incrementStepperUnderPoint:(NSPoint)point inView:(NSView *)view {
   NSRect stepper=[self _stepperFrameForFrame:[view bounds]];
   NSRect checkUp=[self _upArrowFrameForStepperFrame:stepper];
   NSRect checkDown=[self _downArrowFrameForStepperFrame:stepper];

   if(NSMouseInRect(point,checkUp,[view isFlipped]))
    [self _multiplyCurrentUnitBy:1 add:1];

   if(NSMouseInRect(point,checkDown,[view isFlipped]))
    [self _multiplyCurrentUnitBy:1 add:-1];
}

-(BOOL)startTrackingAt:(NSPoint)startPoint inView:(NSView *)view {
   startPoint=[view convertPoint:startPoint fromView:nil];
   if(_style==NSClockAndCalendarDatePickerStyle){
    [self _trackCalendarAt:startPoint inView:view];
    return NO;
   }
   [self selectComponentUnderPoint:startPoint inView:view];
   [self incrementStepperUnderPoint:startPoint inView:view];
   return YES;
}

-(BOOL)continueTracking:(NSPoint)lastPoint at:(NSPoint)currentPoint inView:(NSView *)view {
   if(_style==NSClockAndCalendarDatePickerStyle)
    return NO;
   currentPoint=[view convertPoint:currentPoint fromView:nil];
   [self selectComponentUnderPoint:currentPoint inView:view];
   return YES;
}

-(void)insertText:(NSString *)text {
   NSInteger i,length=[text length];
   unichar   buffer[length];

   [text getCharacters:buffer];

   for(i=0;i<length;i++){
    unichar check=buffer[i];

    if(check>='0' && check<='9')
     [self _multiplyCurrentUnitBy:10 add:check-'0'];
   }
}

@end
