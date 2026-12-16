// macOS child view inside Media Explorer. REAPER keeps ownership of its browser.
// Cocoa handles drawing, menus and accessibility; Lua owns all audition state.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CATransaction.h>
namespace amoverlay { void registerPanel(NSWindow *window); }
#include <algorithm>
#include <deque>
#include <string>
#include <cmath>
#include <cstring>
#include "contract.h"
#include "platform.h"
#import "channel_panel.h"
#import "settings_panel.h"

static void flushPresetPaint(NSWindow *window) {
  [window displayIfNeeded];
  [CATransaction flush];
}

#import "editor_panel.h"

// Render Unicode with Cocoa rather than SWELL's low-contrast glyph cache.
// The bounded cache avoids shaping each label again on playhead updates.
extern "C" int AMWavePixelScale(void* view) {
  return std::clamp((int)std::lround([(__bridge NSView*)view window].backingScaleFactor),1,2);
}
extern "C" bool AMDrawWaveLabel(void* bitmap,const char* text,int x,int y,int width,int height,unsigned int foreground,unsigned int background,int scale,void*(*lookup)(const char*)) {
  auto bits=reinterpret_cast<unsigned int*(*)(void*)>(lookup("LICE__GetBits"));
  auto stride=reinterpret_cast<int(*)(void*)>(lookup("LICE__GetRowSpan"));
  auto bitmapHeight=reinterpret_cast<int(*)(void*)>(lookup("LICE__GetHeight"));
  auto flipped=reinterpret_cast<bool(*)(void*)>(lookup("LICE__IsFlipped"));
  if(!bits || !stride || !bitmapHeight || !flipped || width<1 || height<1)return false;
  @autoreleasepool {
    NSString* label=[NSString stringWithUTF8String:text];if(!label)return false;
    auto color=[](unsigned int pixel){return [NSColor colorWithDeviceRed:((pixel>>16)&255)/255.0 green:((pixel>>8)&255)/255.0 blue:(pixel&255)/255.0 alpha:1];};
    NSDictionary* attributes=@{NSFontAttributeName:[NSFont systemFontOfSize:11*scale],NSForegroundColorAttributeName:color(foreground)};
    width=std::min(width,(int)std::ceil([label sizeWithAttributes:attributes].width)+2);
    NSString* key=[NSString stringWithFormat:@"%d:%d:%d:%08x:%08x:%@",width,height,scale,foreground,background,label];
    static NSMutableDictionary<NSString*,NSData*>* cache=[NSMutableDictionary dictionary];static NSUInteger bytes=0;
    NSData* raster=cache[key];
    if(!raster) {
      NSBitmapImageRep* rep=[[NSBitmapImageRep alloc]initWithBitmapDataPlanes:nil pixelsWide:width pixelsHigh:height bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:width*4 bitsPerPixel:32];
      if(!rep)return false;
      [NSGraphicsContext saveGraphicsState];[NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
      [color(background)setFill];NSRectFill(NSMakeRect(0,0,width,height));
      [label drawAtPoint:NSMakePoint(0,0) withAttributes:attributes];[NSGraphicsContext restoreGraphicsState];
      raster=[NSData dataWithBytes:rep.bitmapData length:width*height*4];
      if(cache.count>=128 || bytes+raster.length>8*1024*1024){[cache removeAllObjects];bytes=0;}
      cache[key]=raster;bytes+=raster.length;
    }
    auto dest=bits(bitmap);const int pitch=stride(bitmap),bh=bitmapHeight(bitmap);const bool flip=flipped(bitmap);
    if(!dest || pitch<x+width || y+height>bh)return false;
    auto src=static_cast<const unsigned char*>(raster.bytes);
    for(int row=0;row<height;++row)for(int col=0;col<width;++col) {
      auto p=src+(row*width+col)*4;
      dest[(flip?bh-1-y-row:y+row)*pitch+x+col]=0xff000000u|(p[0]<<16)|(p[1]<<8)|p[2];
    }
    return true;
  }
}

@interface AMWaveOverlayPanel : NSPanel
@end
@implementation AMWaveOverlayPanel
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

// LICE owns the pixels until cursor.cpp unlinks the bitmap on the UI thread.
// Give Quartz an owned snapshot of each dirty strip before returning to REAPER.
@interface AMWaveOverlayView : NSView {
@public
  void *bitmap;
  const uint32_t *topRow;
  int rowStep, sourceWidth, sourceHeight, destX, destWidth;
}
@end

@implementation AMWaveOverlayView
- (void)drawRect:(NSRect)dirty {
  CGContextRef painter=NSGraphicsContext.currentContext.CGContext;
  if(!bitmap){CGContextClearRect(painter,dirty);return;}
  const NSRect destination=NSMakeRect(destX,0,destWidth,NSHeight(self.bounds));
  const CGFloat pixelWidth=destination.size.width/sourceWidth;
  const NSRect *rects=nullptr;
  NSInteger count=0;
  [self getRectsBeingDrawn:&rects count:&count];
  if(!count){rects=&dirty;count=1;}
  for(NSInteger i=0;i<count;++i) {
    CGContextClearRect(painter,rects[i]);
    NSRect strip=NSIntersectionRect(rects[i],destination);
    if(NSIsEmptyRect(strip))continue;
    const int left=std::max(0,(int)std::floor((NSMinX(strip)-destX)/pixelWidth));
    const int right=std::min(sourceWidth,(int)std::ceil((NSMaxX(strip)-destX)/pixelWidth));
    const int columns=right-left;
    if(columns<=0)continue;
    CGContextRef copy=CGBitmapContextCreate(nullptr,columns,sourceHeight,8,0,
        NSColorSpace.sRGBColorSpace.CGColorSpace,kCGBitmapByteOrder32Little | (CGBitmapInfo)kCGImageAlphaPremultipliedFirst);
    if(!copy)continue;
    auto *out=static_cast<unsigned char*>(CGBitmapContextGetData(copy));
    const size_t bytesPerRow=CGBitmapContextGetBytesPerRow(copy);
    for(int row=0;row<sourceHeight;++row)
      std::memcpy(out+row*bytesPerRow,topRow+row*rowStep+left,columns*sizeof(*topRow));
    CGImageRef image=CGBitmapContextCreateImage(copy);
    CGContextRelease(copy);
    if(image) {
      CGContextSetInterpolationQuality(painter,kCGInterpolationNone);
      CGContextDrawImage(painter,NSMakeRect(destX+left*pixelWidth,0,columns*pixelWidth,destination.size.height),image);
      CGImageRelease(image);
    }
  }
}
@end

namespace amoverlay {
static NSPanel *panel;
static AMWaveOverlayView *view;
static __weak NSWindow *host;
static uint32_t* (*bits)(void*);
static int (*stride)(void*);
static bool (*flipped)(void*);

bool create(void* wave,void* cursor_bitmap,void*(*lookup)(const char*)) {
  bits=reinterpret_cast<decltype(bits)>(lookup("LICE__GetBits"));
  stride=reinterpret_cast<decltype(stride)>(lookup("LICE__GetRowSpan"));
  flipped=reinterpret_cast<decltype(flipped)>(lookup("LICE__IsFlipped"));
  if(!bits || !stride || !flipped || !bits(cursor_bitmap) || stride(cursor_bitmap)<1)return false;
  if(![(__bridge id)wave isKindOfClass:NSView.class])return false;
  NSPanel *window=[[AMWaveOverlayPanel alloc] initWithContentRect:NSMakeRect(0,0,1,1)
      styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
      backing:NSBackingStoreBuffered defer:NO];
  AMWaveOverlayView *content=[[AMWaveOverlayView alloc] initWithFrame:NSZeroRect];
  if(!window.contentView || !content)return false;
  window.releasedWhenClosed=NO;
  window.opaque=NO;
  window.backgroundColor=NSColor.clearColor;
  window.hasShadow=NO;
  window.ignoresMouseEvents=YES;
  window.hidesOnDeactivate=YES;
  window.animationBehavior=NSWindowAnimationBehaviorNone;
  window.collectionBehavior=NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorIgnoresCycle;
  [window.contentView addSubview:content];
  panel=window;
  view=content;
  return true;
}

static NSHashTable<NSWindow*> *panelWindows;
void registerPanel(NSWindow *window) {
  if(!window)return;
  if(!panelWindows)panelWindows=[NSHashTable weakObjectsHashTable];
  [panelWindows addObject:window];
}

static void show() {
  bool reattach=panel.parentWindow!=host;
  if(reattach)[panel.parentWindow removeChildWindow:panel];
  if(panel.level!=host.level)panel.level=host.level;
  if(reattach)[host addChildWindow:panel ordered:NSWindowAbove];
  if(reattach || !panel.visible){
    [panel orderWindow:NSWindowAbove relativeTo:host.windowNumber];
    // Ordering the overlay in promotes it to the front of the host's child
    // windows, and AppKit does not honour orderWindow between sibling child
    // windows — so put any open SoundPrep panels back above the overlay by
    // re-adding them as children of the host, backmost first.
    if(panelWindows){
      NSMutableArray<NSWindow*> *open=[NSMutableArray array];
      for(NSWindow *window in NSApp.windows)
        if(window.visible && window.parentWindow==host && [panelWindows containsObject:window])[open addObject:window];
      for(NSWindow *window in [open reverseObjectEnumerator]){
        [host removeChildWindow:window];
        [host addChildWindow:window ordered:NSWindowAbove];
      }
    }
  }
}

bool track(void* wave,int width,int waveform_height) {
  if(!NSApp.active || width<=0 || waveform_height<=0)return false;
  id target=(__bridge id)wave;
  if(![target isKindOfClass:NSView.class])return !panel; // JS already checked visibility.
  NSView *control=target;
  NSWindow *parent=control.window;
  if(!parent.visible || parent.miniaturized || control.hiddenOrHasHiddenAncestor)return false;
  NSRect bounds=control.bounds;
  CGFloat y=control.isFlipped?NSMinY(bounds):NSMaxY(bounds)-waveform_height;
  NSRect client=NSMakeRect(NSMinX(bounds),y,width,waveform_height);
  NSRect visible=NSIntersectionRect(client,control.visibleRect);
  if(NSIsEmptyRect(visible))return false;
  if(!panel)return true;

  NSRect frame=[parent convertRectToScreen:[control convertRect:visible toView:nil]];
  NSRect full=[parent convertRectToScreen:[control convertRect:client toView:nil]];
  NSRect content=NSOffsetRect(full,-NSMinX(frame),-NSMinY(frame));
  host=parent;
  if(!NSEqualRects(panel.frame,frame))[panel setFrame:frame display:NO];
  if(!NSEqualRects(view.frame,content))view.frame=content;
  NSSize clientSize=NSMakeSize(width,waveform_height);
  if(!NSEqualSizes(view.bounds.size,clientSize))[view setBoundsSize:clientSize];
  if(view->bitmap)show();
  return true;
}

bool present(void* bitmap,int x,int width,int source_width,int source_height) {
  auto *pixels=bits(bitmap);
  const int pitch=stride(bitmap);
  if(!pixels || pitch<source_width){unlink(bitmap);return false;}
  const bool flip=flipped(bitmap);
  if(view->bitmap!=bitmap)view.needsDisplay=YES;
  view->bitmap=bitmap;
  view->topRow=pixels+(flip?(source_height-1)*pitch:0);
  view->rowStep=flip?-pitch:pitch;
  view->sourceWidth=source_width;
  view->sourceHeight=source_height;
  view->destX=x;
  view->destWidth=width;
  show();
  return true;
}
void damage(int left,int right) {
  [view setNeedsDisplayInRect:NSMakeRect(left,0,right-left,NSHeight(view.bounds))];
}
void unlink(void* bitmap) {
  if(view->bitmap!=bitmap)return;
  view->bitmap=nullptr;
  view->topRow=nullptr;
  [panel.parentWindow removeChildWindow:panel];
  [panel orderOut:nil];
}
void destroy() {
  [panel.parentWindow removeChildWindow:panel];
  [panel close];
  panel=nil;view=nil;host=nil;
}
}

struct AMCocoaValue {
  id value;
  amcontract::Kind kind() const {
    if(!value)return amcontract::Kind::missing;
    if([value isKindOfClass:[NSDictionary class]])return amcontract::Kind::object;
    if([value isKindOfClass:[NSArray class]])return amcontract::Kind::array;
    if([value isKindOfClass:[NSString class]])return amcontract::Kind::string;
    if([value isKindOfClass:[NSNumber class]]) {
      if(CFGetTypeID((__bridge CFTypeRef)value)==CFBooleanGetTypeID())return amcontract::Kind::boolean;
      if(std::isfinite([value doubleValue]))return amcontract::Kind::number;
    }
    return amcontract::Kind::null_value;
  }
  AMCocoaValue child(const char* name) const { return {[(NSDictionary *)value objectForKey:[NSString stringWithUTF8String:name]]}; }
  std::size_t size() const { return [(NSArray *)value count]; }
  double number() const { return [(NSNumber *)value doubleValue]; }
  AMCocoaValue at(std::size_t index) const { return {[(NSArray *)value objectAtIndex:index]}; }
};

static std::deque<std::string> events;
static void enqueue(NSString *value) {
  if (!value) return;
  if (events.size() == 64) events.pop_front();
  events.emplace_back(value.UTF8String ?: "");
}

static BOOL presetIsActive(NSDictionary *preset) {
  return [preset[@"id"] isEqual:@"raw"] || !preset[@"active"] || [preset[@"active"] boolValue];
}

static void setPresetTitleActive(NSButton *button, BOOL active) {
  NSMutableAttributedString *title=[button.attributedTitle mutableCopy];
  NSRange range=NSMakeRange(0,title.length);
  if (active) [title removeAttribute:NSForegroundColorAttributeName range:range];
  else [title addAttribute:NSForegroundColorAttributeName value:NSColor.secondaryLabelColor range:range];
  button.attributedTitle=title;
}

static void setManagerRowActive(NSButton *button, BOOL active) {
  // A push-on/push-off regular-square button fills with the accent colour when
  // on and swallows its label, so the rows are momentary and styled by hand:
  // accent fill with a white label for active, plain and dimmed for inactive.
  NSMutableAttributedString *title=[button.attributedTitle mutableCopy];
  NSRange range=NSMakeRange(0,title.length);
  [title addAttribute:NSForegroundColorAttributeName value:active?NSColor.whiteColor:NSColor.secondaryLabelColor range:range];
  button.attributedTitle=title;
  button.bezelColor=active?NSColor.controlAccentColor:nil;
  button.state=active?NSControlStateValueOn:NSControlStateValueOff;
}

static constexpr CGFloat managerWidth=340, managerInset=12, managerRowTop=56, managerRowHeight=30;

@interface AMPresetManagerPanel : NSViewController <NSPopoverDelegate>
@property(nonatomic, strong) NSPopover *popover;
@property(nonatomic, strong) NSTextField *countLabel,*notice,*page;
@property(nonatomic, strong) NSArray<NSButton *> *rows;
@property(nonatomic, strong) NSButton *previous,*next,*done;
@property(nonatomic) NSUInteger activeCount;
@property(nonatomic) BOOL suppressClose;
@property(nonatomic) void(*send)(NSString *);
- (instancetype)initWithSender:(void(*)(NSString *))sender;
- (void)update:(NSDictionary *)state anchor:(NSView *)anchor paused:(BOOL)paused;
- (void)detach;
@end

@implementation AMPresetManagerPanel
- (instancetype)initWithSender:(void(*)(NSString *))sender {
  if ((self=[super init])) self.send=sender;
  return self;
}
- (NSTextField *)label:(NSRect)frame {
  NSTextField *label=[NSTextField labelWithString:@""];
  label.frame=frame; label.font=[NSFont systemFontOfSize:11];
  label.lineBreakMode=NSLineBreakByTruncatingTail;
  [self.view addSubview:label]; return label;
}
- (NSButton *)button:(NSString *)title action:(SEL)action frame:(NSRect)frame {
  NSButton *button=[NSButton buttonWithTitle:title target:self action:action];
  button.frame=frame; button.bezelStyle=NSBezelStyleRounded; button.font=[NSFont systemFontOfSize:11];
  button.cell.lineBreakMode=NSLineBreakByTruncatingTail;
  [self.view addSubview:button]; return button;
}
- (void)create {
  CGFloat innerWidth=managerWidth-2*managerInset;
  self.view=[[AMChannelContent alloc]initWithFrame:NSMakeRect(0,0,managerWidth,100)];
  self.view.accessibilityLabel=@"Preset Manager";
  self.countLabel=[self label:NSMakeRect(managerInset,10,innerWidth,18)];
  self.notice=[self label:NSMakeRect(managerInset,32,innerWidth,18)];
  NSMutableArray<NSButton *> *rows=[NSMutableArray array];
  for (int i=0;i<amcontract::manager_page_size;++i) {
    NSButton *row=[self button:@"" action:@selector(toggle:) frame:NSMakeRect(managerInset,managerRowTop+i*managerRowHeight,innerWidth,26)];
    row.bezelStyle=NSBezelStyleRegularSquare; row.buttonType=NSButtonTypeMomentaryPushIn;
    [rows addObject:row];
  }
  self.rows=rows;
  self.previous=[self button:@"Prev" action:@selector(changePage:) frame:NSZeroRect]; self.previous.identifier=@"prev";
  self.page=[self label:NSZeroRect]; self.page.alignment=NSTextAlignmentCenter;
  self.next=[self button:@"Next" action:@selector(changePage:) frame:NSZeroRect]; self.next.identifier=@"next";
  self.done=[self button:@"Done" action:@selector(done:) frame:NSZeroRect];
  self.popover=[NSPopover new]; self.popover.contentViewController=self;
  self.popover.behavior=NSPopoverBehaviorTransient; self.popover.animates=NO; self.popover.delegate=self;
}
- (void)event:(NSDictionary *)event {
  NSData *data=[NSJSONSerialization dataWithJSONObject:event options:0 error:nil];
  self.send([@"manager@" stringByAppendingString:[[NSString alloc]initWithData:data encoding:NSUTF8StringEncoding]]);
}
- (void)toggle:(NSButton *)sender {
  if (!self.popover.shown) return;
  // The momentary button's bezel keeps its active style throughout click tracking.
  BOOL active=sender.bezelColor!=nil;
  if (active || self.activeCount<amcontract::max_macros) {
    setManagerRowActive(sender,!active);
    self.notice.stringValue=[NSString stringWithFormat:@"%@ %@…",active?@"Unloading":@"Loading",sender.title];
    self.notice.toolTip=self.notice.stringValue;
    flushPresetPaint(sender.window);
  } else sender.state=NSControlStateValueOff;
  [self event:@{@"op":@"toggle",@"id":sender.identifier}];
}
- (void)changePage:(NSButton *)sender { [self event:@{@"op":@"page",@"value":sender.identifier}]; }
- (void)done:(NSButton *)sender { [self.popover performClose:sender]; }
- (void)popoverDidClose:(NSNotification *)note {
  (void)note;
  if (!self.suppressClose) [self event:@{@"op":@"close"}];
}
- (void)hide {
  self.suppressClose=YES; [self.popover close]; self.suppressClose=NO;
}
- (void)update:(NSDictionary *)state anchor:(NSView *)anchor paused:(BOOL)paused {
  if (![state[@"open"] boolValue] || paused || !anchor.window || anchor.hiddenOrHasHiddenAncestor) {
    [self hide]; return;
  }
  if (!self.popover) [self create];
  self.activeCount=[state[@"active_count"] unsignedIntegerValue];
  self.countLabel.stringValue=[NSString stringWithFormat:@"Active: %lu / %zu",(unsigned long)self.activeCount,amcontract::max_macros];
  self.notice.stringValue=state[@"notice"]; self.notice.toolTip=self.notice.stringValue;
  self.page.stringValue=state[@"page"];
  self.previous.enabled=[state[@"previous"] boolValue]; self.next.enabled=[state[@"next"] boolValue];
  NSArray *items=state[@"items"];
  for (NSUInteger i=0;i<self.rows.count;++i) {
    NSButton *row=self.rows[i]; row.hidden=i>=items.count;
    if (row.hidden) continue;
    NSDictionary *item=items[i]; BOOL active=[item[@"active"] boolValue];
    row.identifier=item[@"id"]; row.title=item[@"label"];
    row.toolTip=row.title; row.accessibilityLabel=row.title;
    setManagerRowActive(row,active);
  }
  CGFloat footer=managerRowTop+items.count*managerRowHeight+6;
  self.previous.frame=NSMakeRect(managerInset,footer,62,26);
  self.page.frame=NSMakeRect(78,footer+5,106,18);
  self.next.frame=NSMakeRect(188,footer,62,26);
  self.done.frame=NSMakeRect(managerWidth-managerInset-64,footer,64,26);
  NSSize size=NSMakeSize(managerWidth,footer+38);
  if (!NSEqualSizes(self.popover.contentSize,size)) self.popover.contentSize=size;
  if (!self.popover.shown) {
    [self.popover showRelativeToRect:anchor.bounds ofView:anchor preferredEdge:NSMaxYEdge];
    // A popover shown from the editor does not become key by itself, and
    // macOS desaturates the accent colour in inactive windows: active rows
    // would open as white text on grey until the first click.
    [self.view.window makeKeyWindow];
  }
}
- (void)detach {
  [self hide]; self.popover.contentViewController=nil;
}
@end

@interface AMBarEditorPanel : AMEditorPanel
@property(nonatomic, strong) NSButton *barButtons;
@end

@implementation AMBarEditorPanel
- (void)create:(NSView *)anchor {
  [super create:anchor];
  NSRect frame=NSOffsetRect(self.fx.frame,NSWidth(self.fx.frame)+10,0);
  frame.size.width=110;
  self.barButtons=[self button:@"Show on bar…" op:@"manager" parent:self.fx.superview frame:frame];
  self.barButtons.toolTip=@"Choose which presets are active and appear as buttons on the bar.";
}
- (void)layoutPresets {
  [super layoutPresets];
  NSArray *choices=self.state[@"presets"];
  for (NSUInteger i=0;i<choices.count;i++) setPresetTitleActive(self.presets[i],presetIsActive(choices[i]));
}
- (void)update:(NSDictionary *)state anchor:(NSView *)anchor paused:(BOOL)paused {
  [super update:state anchor:anchor paused:paused];
  if (!self.window || ![state[@"open"] boolValue]) return;
  self.barButtons.enabled=!paused;
  NSArray *choices=state[@"presets"];
  // Raw occupies one selector in addition to the user presets.
  BOOL hasRoom=choices.count<amcontract::max_presets+1;
  for (NSButton *button in self.actions) {
    if ([button.identifier isEqual:@"new"]) button.enabled=hasRoom && !paused;
    else if ([button.identifier isEqual:@"duplicate"]) button.enabled=hasRoom && self.fx.enabled;
  }
}
@end

@interface AMAuditionBar : NSView
@property(nonatomic, weak) NSView *list;
@property(nonatomic, weak) NSView *host;
@property(nonatomic) NSRect baseFrame;
@property(nonatomic) NSRect appliedFrame;
@property(nonatomic) BOOL adjusting;
@property(nonatomic) BOOL restoring;
@property(nonatomic) BOOL wasPosting;
@property(nonatomic) BOOL paused;
@property(nonatomic, strong) NSArray<NSControl *> *controls;
@property(nonatomic, strong) NSArray<NSButton *> *presets;
@property(nonatomic, strong) NSButton *raw;
@property(nonatomic, weak) NSButton *selectedPreset;
@property(nonatomic, strong) NSButton *normalize;
@property(nonatomic, strong) NSButton *downmix;
@property(nonatomic, strong) NSButton *ambisonics;
@property(nonatomic, strong) NSPopUpButton *targets;
@property(nonatomic, strong) NSPopUpButton *monitor;
@property(nonatomic, strong) NSTextField *status;
@property(nonatomic, strong) NSDictionary *state;
@property(nonatomic, strong) AMChannelPanel *channelPanel;
@property(nonatomic, strong) AMPresetManagerPanel *managerPanel;
@property(nonatomic, strong) AMSettingsPanel *settingsPanel;
@property(nonatomic, strong) AMBarEditorPanel *editorPanel;
@property(nonatomic, weak) NSView *returnFocus;
@property(nonatomic) NSRange returnSelection;
@property(nonatomic) BOOL returnHasSelection;
@property(nonatomic, strong) id mouseMonitor;
- (instancetype)initWithHost:(NSView *)host list:(NSView *)list;
- (void)restore;
- (void)reflow;
- (void)update:(NSDictionary *)state;
- (void)rememberFocus;
@end

@implementation AMAuditionBar
- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return NO; }
- (NSButton *)button:(NSString *)title command:(NSString *)command toggle:(BOOL)toggle {
  NSButton *b=[NSButton buttonWithTitle:title target:self action:@selector(pressed:)];
  b.bezelStyle=NSBezelStyleRounded;
  b.buttonType=toggle ? NSButtonTypePushOnPushOff : NSButtonTypeMomentaryPushIn;
  b.identifier=command; b.font=[NSFont systemFontOfSize:11]; b.toolTip=title;
  b.controlSize=NSControlSizeSmall;
  b.cell.lineBreakMode=NSLineBreakByTruncatingTail;
  return b;
}
- (NSPopUpButton *)popup:(NSString *)command {
  NSPopUpButton *b=[[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
  b.target=self; b.action=@selector(picked:); b.identifier=command;
  b.font=[NSFont systemFontOfSize:11]; b.controlSize=NSControlSizeSmall; return b;
}
- (instancetype)initWithHost:(NSView *)host list:(NSView *)list {
  if (!(self=[super initWithFrame:NSZeroRect])) return nil;
  self.host=host; self.list=list; self.baseFrame=list.frame; self.appliedFrame=list.frame;
  NSMutableArray<NSControl *> *controls=[NSMutableArray array];
  for (const auto &spec:amcontract::controls) {
    NSString *title=[NSString stringWithUTF8String:spec.title];
    NSString *command=[NSString stringWithUTF8String:spec.command];
    NSControl *control=spec.kind==amcontract::ControlKind::popup ? [self popup:command] :
      [self button:title command:command toggle:spec.kind==amcontract::ControlKind::toggle];
    control.toolTip=[NSString stringWithUTF8String:spec.tooltip]; control.accessibilityLabel=title;
    [controls addObject:control]; [self addSubview:control];
  }
  self.controls=controls;
  self.raw=(NSButton *)controls[amcontract::raw];
  self.normalize=(NSButton *)controls[amcontract::normalize];
  self.downmix=(NSButton *)controls[amcontract::downmix];
  self.ambisonics=(NSButton *)controls[amcontract::ambisonics];
  self.targets=(NSPopUpButton *)controls[amcontract::target];
  self.monitor=(NSPopUpButton *)controls[amcontract::monitor];
  NSMutableArray<NSButton *> *presets=[NSMutableArray array];
  for (NSUInteger i=0;i<amcontract::max_macros;i++) {
    NSButton *button=[self button:@"" command:@"macro:" toggle:YES];
    button.hidden=YES; [presets addObject:button]; [self addSubview:button];
  }
  self.presets=presets;
  self.channelPanel=[[AMChannelPanel alloc]initWithSender:enqueue];
  self.managerPanel=[[AMPresetManagerPanel alloc]initWithSender:enqueue];
  self.settingsPanel=[[AMSettingsPanel alloc]initWithSender:enqueue];
  self.editorPanel=[[AMBarEditorPanel alloc]initWithSender:enqueue];
  self.status=[NSTextField labelWithString:@""]; self.status.font=[NSFont systemFontOfSize:10];
  self.status.textColor=[NSColor secondaryLabelColor]; self.status.lineBreakMode=NSLineBreakByTruncatingTail;
  [self addSubview:self.status]; [host addSubview:self];
  self.wasPosting=list.postsFrameChangedNotifications; list.postsFrameChangedNotifications=YES;
  [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(frameChanged:)
    name:NSViewFrameDidChangeNotification object:list];
  __weak AMAuditionBar *weakSelf=self;
  self.mouseMonitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown handler:^NSEvent *(NSEvent *event) {
    AMAuditionBar *owner=weakSelf;
    if (owner && event.window==owner.window) [owner rememberFocus];
    return event;
  }];
  [self rememberFocus];
  [self reflow]; return self;
}
- (void)frameChanged:(NSNotification *)note {
  (void)note;
  if (self.adjusting || self.restoring || !self.list) return;
  NSRect frame=self.list.frame;
  if (NSEqualRects(frame,self.appliedFrame)) return;
  self.baseFrame=frame; [self reflow];
}
- (void)reflow {
  if (!self.list || !self.host || self.restoring) return;
  self.adjusting=YES;
  NSRect base=self.baseFrame;
  // Match Windows: presets share the top row; audition controls wrap below.
  BOOL compact=base.size.width<amcontract::compact_width || base.size.height<amcontract::compact_height;
  BOOL minimal=base.size.height<amcontract::minimal_height;
  auto unavailable=[self](NSUInteger i) {
    return (i==amcontract::downmix && ![self.state[@"multichannel"] boolValue]) ||
      (i==amcontract::ambisonics && ![self.state[@"ambisonics_available"] boolValue]);
  };
  NSUInteger rows=1; CGFloat x=3;
  for (NSUInteger i=1;i<self.controls.count;i++) {
    if (unavailable(i)) continue;
    CGFloat width=compact ? amcontract::controls[i].compact_width : amcontract::controls[i].width;
    if (!width) continue;
    if (x+width>base.size.width-3) { rows++; x=3; }
    x+=width+3;
  }
  CGFloat height=minimal ? 30 : 28+rows*26+(compact ? 0 : 18);
  if (base.size.height<height+amcontract::min_list_height || base.size.width<amcontract::min_width) {
    self.hidden=YES; self.list.frame=base; self.appliedFrame=base; self.adjusting=NO; return;
  }
  self.hidden=NO;
  NSRect strip=base, files=base;
  strip.size.height=height; files.size.height-=height;
  if (self.host.isFlipped) files.origin.y+=height;
  else strip.origin.y+=base.size.height-height;
  self.frame=strip; self.list.frame=files; self.appliedFrame=files;
  NSArray *macros=self.state[@"macros"] ?: @[];
  NSUInteger count=1+macros.count;
  CGFloat available=base.size.width-(minimal ? 84 : 6);
  CGFloat width=std::floor(MIN(156,(available-(count-1)*3)/count));
  self.raw.hidden=NO; self.raw.frame=NSMakeRect(3,2,width,24);
  for (NSUInteger i=0;i<self.presets.count;i++) {
    NSButton *b=self.presets[i]; b.hidden=i>=macros.count;
    if (b.hidden) continue;
    NSString *label=macros[i][@"label"];
    if (width<64) {
      __block NSUInteger end=0,characters=0;
      [label enumerateSubstringsInRange:NSMakeRange(0,label.length) options:NSStringEnumerationByComposedCharacterSequences
        usingBlock:^(NSString *text,NSRange range,NSRange enclosing,BOOL *stop) {
          (void)text; (void)enclosing; end=NSMaxRange(range); *stop=++characters==3;
        }];
      label=[label substringToIndex:end];
    }
    b.title=label; b.frame=NSMakeRect(3+(i+1)*(width+3),2,width,24);
  }
  for (NSUInteger i=1;i<self.controls.count;i++) if(amcontract::controls[i].kind!=amcontract::ControlKind::popup)
    ((NSButton *)self.controls[i]).title=[NSString stringWithUTF8String:compact ? amcontract::controls[i].compact_title : amcontract::controls[i].title];
  x=minimal ? base.size.width-78 : 3; CGFloat y=minimal ? 2 : 28;
  for (NSUInteger i=1;i<self.controls.count;i++) {
    NSControl *c=self.controls[i];
    c.hidden=unavailable(i) ||
      (minimal ? !amcontract::controls[i].minimal : (compact && amcontract::controls[i].compact_width==0));
    if (c.hidden) continue;
    CGFloat toolWidth=compact ? amcontract::controls[i].compact_width : amcontract::controls[i].width;
    if (!minimal && x+toolWidth>base.size.width-3) { x=3; y+=26; }
    c.frame=NSMakeRect(x,y,toolWidth,24); x+=toolWidth+3;
  }
  self.status.hidden=compact;
  self.status.frame=NSMakeRect(6,height-18,MAX(0,base.size.width-12),16);
  self.adjusting=NO;
}
- (void)rememberFocus {
  NSResponder *responder=self.window.firstResponder;
  NSRange selection=NSMakeRange(0,0); BOOL hasSelection=NO;
  if ([responder isKindOfClass:[NSTextView class]] && [(NSTextView *)responder isFieldEditor]) {
    NSTextView *editor=(NSTextView *)responder;
    selection=editor.selectedRange; hasSelection=YES;
    if ([editor.delegate isKindOfClass:[NSView class]]) responder=(NSResponder *)editor.delegate;
  }
  if (![responder isKindOfClass:[NSView class]]) return;
  NSView *view=(NSView *)responder;
  if (view==self || [view isDescendantOf:self] || ![view isDescendantOf:self.host]) return;
  self.returnFocus=view; self.returnSelection=selection; self.returnHasSelection=hasSelection;
}
- (void)focusBrowser {
  NSView *previous=self.returnFocus;
  if (previous && previous.window==self.window && !previous.hiddenOrHasHiddenAncestor &&
      [previous isDescendantOf:self.host] && [self.window makeFirstResponder:previous]) {
    if (self.returnHasSelection && [previous isKindOfClass:[NSControl class]]) {
      NSText *editor=[(NSControl *)previous currentEditor];
      if (editor && NSMaxRange(self.returnSelection)<=editor.string.length) editor.selectedRange=self.returnSelection;
    }
    return;
  }
  NSView *list=self.list;
  NSView *focus=[list isKindOfClass:[NSScrollView class]] ? [(NSScrollView *)list documentView] : list;
  if (focus) [self.window makeFirstResponder:focus];
}
- (void)pressed:(NSButton *)sender {
  [self rememberFocus]; // Accessibility actions need not generate mouse events.
  if (self.paused && ![sender.identifier isEqualToString:@"quit"]) return;
  if (sender==self.raw || [sender.identifier hasPrefix:@"macro:"]) {
    if (sender!=self.selectedPreset) {
      self.selectedPreset.state=NSControlStateValueOff; self.selectedPreset=sender;
      self.status.stringValue=sender==self.raw?(self.state[@"status"] ?: @""):[NSString stringWithFormat:@"Loading %@…",sender.toolTip];
      self.status.toolTip=self.status.stringValue;
    }
    sender.state=NSControlStateValueOn;
    flushPresetPaint(sender.window);
  }
  enqueue(sender.identifier); [self focusBrowser];
}
- (void)picked:(NSPopUpButton *)sender {
  [self rememberFocus];
  if (self.paused) return;
  NSString *value=sender.selectedItem.representedObject;
  if (value) enqueue([NSString stringWithFormat:@"%@:%@",sender.identifier,value]);
  if (sender==self.targets && [value isEqual:@"custom"]) {
    NSString *target=[NSString stringWithFormat:@"%.1f",[self.state[@"target"] doubleValue]];
    for (NSMenuItem *item in sender.itemArray)
      if ([item.representedObject isEqual:target]) [sender selectItem:item];
  }
  [self focusBrowser];
}
- (void)fill:(NSPopUpButton *)popup values:(NSArray<NSDictionary *> *)values selected:(NSString *)selected {
  [popup removeAllItems];
  for (NSDictionary *v in values) {
    [popup addItemWithTitle:v[@"label"] ?: @""];
    popup.lastItem.representedObject=v[@"id"];
    if ([v[@"id"] isEqual:selected]) [popup selectItem:popup.lastItem];
  }
}
- (void)update:(NSDictionary *)state {
  if (![state isKindOfClass:[NSDictionary class]]) return;
  [self rememberFocus];
  NSDictionary *previous=self.state;
  self.state=state; self.paused=[state[@"paused"] boolValue];
  NSArray *macros=state[@"macros"];
  if (![previous[@"macros"] isEqual:macros]) {
    for (NSUInteger i=0;i<self.presets.count;i++) {
      NSButton *b=self.presets[i];
      if (i>=macros.count) { b.hidden=YES; continue; }
      b.identifier=[@"macro:" stringByAppendingString:macros[i][@"id"]];
      b.toolTip=macros[i][@"label"]; b.accessibilityLabel=b.toolTip;
    }
  }
  if (![previous[@"macros"] isEqual:macros] || [previous[@"multichannel"] boolValue]!=[state[@"multichannel"] boolValue] ||
      [previous[@"ambisonics_available"] boolValue]!=[state[@"ambisonics_available"] boolValue]) [self reflow];
  self.selectedPreset=[state[@"active"] isEqual:@"raw"]?self.raw:nil;
  for (NSUInteger i=0;i<macros.count;i++) {
    NSButton *b=self.presets[i]; b.enabled=!self.paused;
    BOOL selected=[state[@"active"] isEqual:macros[i][@"id"]];
    b.state=selected?NSControlStateValueOn:NSControlStateValueOff;
    if (selected) self.selectedPreset=b;
  }
  self.raw.state=self.raw==self.selectedPreset?NSControlStateValueOn:NSControlStateValueOff;
  self.normalize.state=[state[@"normalize"] boolValue] ? NSControlStateValueOn : NSControlStateValueOff;
  self.downmix.state=[state[@"downmix"] boolValue] ? NSControlStateValueOn : NSControlStateValueOff;
  self.ambisonics.state=[state[@"ambisonics"] boolValue] ? NSControlStateValueOn : NSControlStateValueOff;
  if (![previous[@"target"] isEqual:state[@"target"]] || ![(previous[@"target_label"] ?: @"") isEqual:(state[@"target_label"] ?: @"")]) {
    NSString *target=[NSString stringWithFormat:@"%.1f",[state[@"target"] doubleValue]];
    NSMutableArray *targets=[NSMutableArray array];
    if (state[@"target_label"]) [targets addObject:@{@"id":target,@"label":state[@"target_label"]}];
    else {
      BOOL found=NO;
      for (double n:amcontract::target_options) {
        NSString *s=[NSString stringWithFormat:@"%.1f",n];
        [targets addObject:@{@"id":s,@"label":[NSString stringWithFormat:@"Norm %@ LUFS",s]}]; if ([s isEqual:target]) found=YES;
      }
      if (!found) [targets addObject:@{@"id":target,@"label":[NSString stringWithFormat:@"Norm %@ LUFS",target]}];
    }
    [targets addObject:@{@"id":@"custom",@"label":@"Custom…"}];
    [self fill:self.targets values:targets selected:target];
  }
  if (![previous[@"monitor"] isEqual:state[@"monitor"]]) {
    NSString *gain=[NSString stringWithFormat:@"%.1f",[state[@"monitor"] doubleValue]];
    NSMutableArray *gains=[NSMutableArray array];BOOL found=NO;
    for (double n:amcontract::monitor_options) {
      NSString *s=[NSString stringWithFormat:@"%.1f",n];
      [gains addObject:@{@"id":s,@"label":[NSString stringWithFormat:@"Monitor %@ dB",s]}]; if ([s isEqual:gain]) found=YES;
    }
    if (!found) [gains addObject:@{@"id":gain,@"label":[NSString stringWithFormat:@"Monitor %@ dB",gain]}];
    [self fill:self.monitor values:gains selected:gain];
  }
  for (NSControl *c in self.controls) c.enabled=!self.paused || [c.identifier isEqual:@"quit"];
  self.normalize.enabled=!self.paused; self.targets.enabled=!self.paused;
  self.status.stringValue=state[@"status"] ?: @""; self.status.toolTip=self.status.stringValue;
  NSView* channelAnchor=self.controls[amcontract::channels];
  if(channelAnchor.hiddenOrHasHiddenAncestor)channelAnchor=self.controls[amcontract::edit];
  [self.channelPanel update:state[@"channels"] anchor:channelAnchor paused:self.paused];
  [self.settingsPanel update:state[@"settings"] anchor:self.controls[amcontract::edit] paused:self.paused];
  [self.editorPanel update:state[@"editor"] anchor:self.controls[amcontract::edit] paused:self.paused];
  [self.managerPanel update:state[@"manager"] anchor:self.controls[amcontract::edit] paused:self.paused];
  if([previous[@"channels"][@"open"] boolValue] && ![state[@"channels"][@"open"] boolValue] && self.window.isKeyWindow)[self focusBrowser];
}
- (void)restore {
  self.restoring=YES;[self.channelPanel detach];[self.managerPanel detach];[self.settingsPanel detach];[self.editorPanel detach];
  if (self.mouseMonitor) { [NSEvent removeMonitor:self.mouseMonitor]; self.mouseMonitor=nil; }
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  NSView *list=self.list;
  if (list) {
    if (NSEqualRects(list.frame,self.appliedFrame)) list.frame=self.baseFrame;
    list.postsFrameChangedNotifications=self.wasPosting;
  }
  [self removeFromSuperview];
}
- (void)dealloc {
  if (self.mouseMonitor) [NSEvent removeMonitor:self.mouseMonitor];
  [[NSNotificationCenter defaultCenter] removeObserver:self];
}
@end

static AMAuditionBar *bar;
static __weak id parentWindow;
extern "C" bool AMBarAttach(void *parent,void *listPointer) {
  @autoreleasepool {
    id host=(__bridge id)parent; id candidate=(__bridge id)listPointer;
    if (![candidate isKindOfClass:[NSView class]]) return false;
    NSView *list=candidate;
    if ([list enclosingScrollView]) list=[list enclosingScrollView];
    NSView *container=list.superview;
    if (!container || (![host isKindOfClass:[NSView class]] && ![host isKindOfClass:[NSWindow class]])) return false;
    if (bar && parentWindow==host && bar.list==list && bar.superview==container) return true;
    [bar restore]; bar=nil; events.clear();
    bar=[[AMAuditionBar alloc] initWithHost:container list:list]; parentWindow=host;
    return bar!=nil;
  }
}
extern "C" bool AMBarSetState(const char *text) {
  if (!bar || !text || std::strlen(text)>amcontract::max_json_bytes) return false;
  @autoreleasepool {
    NSData *data=[[NSString stringWithUTF8String:text] dataUsingEncoding:NSUTF8StringEncoding];
    id state=data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nil] : nil;
    if (!amcontract::valid_bar_state(AMCocoaValue{state})) return false;
    [bar update:state]; return true;
  }
}
extern "C" const char *AMBarPoll() {
  static std::string result;
  result=events.empty() ? "" : events.front();
  if (!events.empty()) events.pop_front(); return result.c_str();
}
extern "C" void AMBarDetach() { [bar restore]; bar=nil; parentWindow=nil; events.clear(); }
// Geometry is useful for verifying resize/restore without relying on screenshots.
extern "C" const char *AMBarGeometry() {
  static std::string result;
  @autoreleasepool {
    if (!bar || !bar.list) { result="{}"; return result.c_str(); }
    NSRect b=bar.baseFrame,f=bar.list.frame,s=bar.frame;
    NSDictionary *v=@{@"attached":@(bar.superview==bar.list.superview),@"hidden":@(bar.hidden),
      @"width":@(s.size.width),@"height":@(s.size.height),@"base_height":@(b.size.height),@"list_height":@(f.size.height),
      @"downmix_visible":@(!bar.hidden && !bar.downmix.hidden),@"downmix":@(bar.downmix.state==NSControlStateValueOn),
      @"same_window":@(bar.window==bar.list.window),@"microphones_open":@(bar.channelPanel.popover.shown),@"manager_open":@(bar.managerPanel.popover.shown),@"settings_open":@(bar.settingsPanel.window.visible),@"editor_open":@(bar.editorPanel.window.visible),@"control_count":@(bar.controls.count+[bar.state[@"macros"] count])};
    NSData *d=[NSJSONSerialization dataWithJSONObject:v options:0 error:nil];
    result=[[NSString alloc] initWithData:d encoding:NSUTF8StringEncoding].UTF8String; return result.c_str();
  }
}
