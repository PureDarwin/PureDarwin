// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Metal API that darling-metal lacks, as categories on its classes. Debug groups and signposts only label work for
// capture tools, which PD has none of. A command buffer runs in commit order, so enqueue has nothing to reserve
#import <Metal/MTLBlitCommandEncoderInternal.h>
#import <Metal/MTLFunctionConstantValues.h>
#import <Metal/MTLCommandBufferInternal.h>
#import <Metal/MTLCommandQueueInternal.h>
#import <Metal/MTLComputeCommandEncoderInternal.h>
#import <Metal/MTLRenderCommandEncoderInternal.h>

@implementation MTLCommandQueueInternal (PDExtras)

// buffers here never retain their resources differently
- (id<MTLCommandBuffer>)commandBufferWithUnretainedReferences {
  return [self commandBuffer];
}

@end

@implementation MTLCommandBufferInternal (PDExtras)

- (void)enqueue {
}

- (void)pushDebugGroup:(NSString *)name {
  (void)name;
}

- (void)popDebugGroup {
}

@end

#define PD_DEBUG_GROUPS(cls)                       \
  @implementation cls (PDExtras)                   \
  -(void)pushDebugGroup : (NSString *)name {       \
    (void)name;                                    \
  }                                                \
  -(void)popDebugGroup {                           \
  }                                                \
  -(void)insertDebugSignpost : (NSString *)name {  \
    (void)name;                                    \
  }                                                \
  @end

PD_DEBUG_GROUPS(MTLRenderCommandEncoderInternal)
PD_DEBUG_GROUPS(MTLComputeCommandEncoderInternal)
PD_DEBUG_GROUPS(MTLBlitCommandEncoderInternal)

// descriptor and helper classes darling-metal has no declaration of: the properties Apple documents, copyable,
// so code that builds them (MoltenVK) links and can hand them back to the device
#include <dispatch/dispatch.h>

MTL_EXTERN NSString *const MTLCommandBufferEncoderInfoErrorKey = @"MTLCommandBufferEncoderInfoErrorKey";
MTL_EXTERN NSString *const MTLCommonCounterSetTimestamp = @"timestamp";
MTL_EXTERN NSString *const MTLCommonCounterTimestamp = @"GPUTimestamp";

@interface MTLArgumentDescriptor : NSObject <NSCopying>
@property(nonatomic) NSUInteger dataType, index, arrayLength, access, textureType, constantBlockAlignment;
+ (MTLArgumentDescriptor *)argumentDescriptor;
@end

@implementation MTLArgumentDescriptor
+ (MTLArgumentDescriptor *)argumentDescriptor {
  return [[[self alloc] init] autorelease];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLArgumentDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.dataType = _dataType, c.index = _index, c.arrayLength = _arrayLength, c.access = _access;
  c.textureType = _textureType, c.constantBlockAlignment = _constantBlockAlignment;
  return c;
}
@end

// indexed sub-descriptors made on first use, as Apple's *DescriptorArray classes do
@interface PDDescriptorArray : NSObject <NSCopying> {
  Class _cls;
  NSMutableDictionary *_items;
}
- (instancetype)initWithClass:(Class)cls;
- (id)objectAtIndexedSubscript:(NSUInteger)i;
- (void)setObject:(id)obj atIndexedSubscript:(NSUInteger)i;
@end

@implementation PDDescriptorArray
- (instancetype)initWithClass:(Class)cls {
  if ((self = [super init]))
    _cls = cls, _items = [[NSMutableDictionary alloc] init];
  return self;
}
- (void)dealloc {
  [_items release];
  [super dealloc];
}
- (id)objectAtIndexedSubscript:(NSUInteger)i {
  id o = _items[@(i)];
  if (!o) {
    o = [[[_cls alloc] init] autorelease];
    _items[@(i)] = o;
  }
  return o;
}
- (void)setObject:(id)obj atIndexedSubscript:(NSUInteger)i {
  if (obj)
    _items[@(i)] = [[obj copy] autorelease];
  else
    [_items removeObjectForKey:@(i)];
}
- (id)copyWithZone:(NSZone *)zone {
  PDDescriptorArray *c = [[PDDescriptorArray allocWithZone:zone] initWithClass:_cls];
  for (NSNumber *k in _items)
    c->_items[k] = [[_items[k] copy] autorelease];
  return c;
}
@end

@interface MTLBlitPassSampleBufferAttachmentDescriptor : NSObject <NSCopying>
@property(nonatomic, retain) id sampleBuffer;
@property(nonatomic) NSUInteger startOfEncoderSampleIndex, endOfEncoderSampleIndex;
@end

@implementation MTLBlitPassSampleBufferAttachmentDescriptor
- (void)dealloc {
  [_sampleBuffer release];
  [super dealloc];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLBlitPassSampleBufferAttachmentDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.sampleBuffer = _sampleBuffer, c.startOfEncoderSampleIndex = _startOfEncoderSampleIndex;
  c.endOfEncoderSampleIndex = _endOfEncoderSampleIndex;
  return c;
}
@end

@interface MTLBlitPassDescriptor : NSObject <NSCopying>
@property(nonatomic, readonly) PDDescriptorArray *sampleBufferAttachments;
+ (MTLBlitPassDescriptor *)blitPassDescriptor;
@end

@implementation MTLBlitPassDescriptor {
  PDDescriptorArray *_attachments;
}
+ (MTLBlitPassDescriptor *)blitPassDescriptor {
  return [[[self alloc] init] autorelease];
}
- (instancetype)init {
  if ((self = [super init]))
    _attachments = [[PDDescriptorArray alloc] initWithClass:[MTLBlitPassSampleBufferAttachmentDescriptor class]];
  return self;
}
- (void)dealloc {
  [_attachments release];
  [super dealloc];
}
- (PDDescriptorArray *)sampleBufferAttachments {
  return _attachments;
}
- (id)copyWithZone:(NSZone *)zone {
  MTLBlitPassDescriptor *c = [[[self class] allocWithZone:zone] init];
  [c->_attachments release];
  c->_attachments = [_attachments copy];
  return c;
}
@end

@interface MTLCaptureDescriptor : NSObject <NSCopying>
@property(nonatomic, retain) id captureObject;
@property(nonatomic) NSInteger destination;
@property(nonatomic, copy) NSURL *outputURL;
@end

@implementation MTLCaptureDescriptor
- (void)dealloc {
  [_captureObject release];
  [_outputURL release];
  [super dealloc];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLCaptureDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.captureObject = _captureObject, c.destination = _destination, c.outputURL = _outputURL;
  return c;
}
@end

@interface MTLCommandBufferDescriptor : NSObject <NSCopying>
@property(nonatomic) BOOL retainedReferences;
@property(nonatomic) NSUInteger errorOptions;
@property(nonatomic, retain) id logState;
@end

@implementation MTLCommandBufferDescriptor
- (instancetype)init {
  if ((self = [super init]))
    _retainedReferences = YES;
  return self;
}
- (void)dealloc {
  [_logState release];
  [super dealloc];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLCommandBufferDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.retainedReferences = _retainedReferences, c.errorOptions = _errorOptions, c.logState = _logState;
  return c;
}
@end

@interface MTLCounterSampleBufferDescriptor : NSObject <NSCopying>
@property(nonatomic, retain) id counterSet;
@property(nonatomic, copy) NSString *label;
@property(nonatomic) NSInteger storageMode;
@property(nonatomic) NSUInteger sampleCount;
@end

@implementation MTLCounterSampleBufferDescriptor
- (instancetype)init {
  if ((self = [super init]))
    _label = [@"" copy];
  return self;
}
- (void)dealloc {
  [_counterSet release];
  [_label release];
  [super dealloc];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLCounterSampleBufferDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.counterSet = _counterSet, c.label = _label, c.storageMode = _storageMode, c.sampleCount = _sampleCount;
  return c;
}
@end

// values for a function's constants, by index or name, each kept as its bytes (the public interface is in
// Metal/MTLFunctionConstantValues.h)
@interface MTLFunctionConstantValues () {
@public
  NSMutableDictionary *_byIndex, *_byName;
}
@end

// bytes of one value of an MTLDataType: scalars and vectors (Apple's numbering), 0 for types constants cannot have
static size_t constantBytes(NSUInteger type) {
  struct { NSUInteger first; size_t lane; } runs[] = {
    { 3, 4 },   // float .. float4
    { 16, 2 },  // half .. half4
    { 29, 4 },  // int .. int4
    { 33, 4 },  // uint .. uint4
    { 37, 2 },  // short .. short4
    { 41, 2 },  // ushort .. ushort4
    { 45, 1 },  // char .. char4
    { 49, 1 },  // uchar .. uchar4
    { 53, 1 },  // bool .. bool4
  };

  for (auto &r : runs) {
    if (type >= r.first && type < r.first + 4)
      return r.lane * (type - r.first + 1);
  }
  if (type == 81 || type == 85)  // long, ulong
    return 8;
  return 0;
}

@implementation MTLFunctionConstantValues
- (instancetype)init {
  if ((self = [super init]))
    _byIndex = [[NSMutableDictionary alloc] init], _byName = [[NSMutableDictionary alloc] init];
  return self;
}
- (void)dealloc {
  [_byIndex release];
  [_byName release];
  [super dealloc];
}
- (void)setConstantValue:(const void *)value type:(MTLDataType)type atIndex:(NSUInteger)index {
  size_t n = constantBytes(type);
  _byIndex[@(index)] = @[ @(type), [NSData dataWithBytes:value length:n ? n : 4] ];
}
- (void)setConstantValues:(const void *)values type:(MTLDataType)type withRange:(NSRange)range {
  size_t n = constantBytes(type) ? constantBytes(type) : 4;
  for (NSUInteger i = 0; i < range.length; i++)
    [self setConstantValue:(const uint8_t *)values + i * n type:type atIndex:range.location + i];
}
- (void)setConstantValue:(const void *)value type:(MTLDataType)type withName:(NSString *)name {
  size_t n = constantBytes(type);
  _byName[name] = @[ @(type), [NSData dataWithBytes:value length:n ? n : 4] ];
}
- (void)reset {
  [_byIndex removeAllObjects];
  [_byName removeAllObjects];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLFunctionConstantValues *c = [[[self class] allocWithZone:zone] init];
  [c->_byIndex addEntriesFromDictionary:_byIndex];
  [c->_byName addEntriesFromDictionary:_byName];
  return c;
}
@end

@interface MTLHeapDescriptor : NSObject <NSCopying>
@property(nonatomic) NSUInteger size, resourceOptions, storageMode, cpuCacheMode, hazardTrackingMode, sparsePageSize;
@property(nonatomic) NSInteger type;
@end

@implementation MTLHeapDescriptor
- (id)copyWithZone:(NSZone *)zone {
  MTLHeapDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.size = _size, c.resourceOptions = _resourceOptions, c.storageMode = _storageMode, c.cpuCacheMode = _cpuCacheMode;
  c.hazardTrackingMode = _hazardTrackingMode, c.sparsePageSize = _sparsePageSize, c.type = _type;
  return c;
}
@end

@interface MTLResidencySetDescriptor : NSObject <NSCopying>
@property(nonatomic, copy) NSString *label;
@property(nonatomic) NSUInteger initialCapacity;
@end

@implementation MTLResidencySetDescriptor
- (void)dealloc {
  [_label release];
  [super dealloc];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLResidencySetDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.label = _label, c.initialCapacity = _initialCapacity;
  return c;
}
@end

// the queue a shared event's notifications run on
@interface MTLSharedEventListener : NSObject
@property(nonatomic, readonly) dispatch_queue_t dispatchQueue;
- (instancetype)initWithDispatchQueue:(dispatch_queue_t)queue;
+ (MTLSharedEventListener *)sharedListener;
@end

@implementation MTLSharedEventListener
- (instancetype)init {
  return [self initWithDispatchQueue:dispatch_queue_create("MTLSharedEventListener", DISPATCH_QUEUE_SERIAL)];
}
- (instancetype)initWithDispatchQueue:(dispatch_queue_t)queue {
  if ((self = [super init])) {
    dispatch_retain(queue);
    _dispatchQueue = queue;
  }
  return self;
}
- (void)dealloc {
  dispatch_release(_dispatchQueue);
  [super dealloc];
}
+ (MTLSharedEventListener *)sharedListener {
  static MTLSharedEventListener *shared;
  static dispatch_once_t once;
  dispatch_once(&once, ^{ shared = [[MTLSharedEventListener alloc] init]; });
  return shared;
}
@end

@interface MTLBufferLayoutDescriptor : NSObject <NSCopying>
@property(nonatomic) NSUInteger stride, stepFunction, stepRate;
@end
@implementation MTLBufferLayoutDescriptor
- (id)copyWithZone:(NSZone *)zone {
  MTLBufferLayoutDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.stride = _stride, c.stepFunction = _stepFunction, c.stepRate = _stepRate;
  return c;
}
@end

@interface MTLAttributeDescriptor : NSObject <NSCopying>
@property(nonatomic) NSUInteger format, offset, bufferIndex;
@end
@implementation MTLAttributeDescriptor
- (id)copyWithZone:(NSZone *)zone {
  MTLAttributeDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.format = _format, c.offset = _offset, c.bufferIndex = _bufferIndex;
  return c;
}
@end

// a compute kernel's stage_in layout: attributes and buffer layouts like a vertex descriptor, plus the index buffer
@interface MTLStageInputOutputDescriptor : NSObject <NSCopying>
@property(nonatomic, readonly) PDDescriptorArray *layouts, *attributes;
@property(nonatomic) NSUInteger indexType, indexBufferIndex;
+ (MTLStageInputOutputDescriptor *)stageInputOutputDescriptor;
- (void)reset;
@end

@implementation MTLStageInputOutputDescriptor {
  PDDescriptorArray *_layouts, *_attributes;
}
+ (MTLStageInputOutputDescriptor *)stageInputOutputDescriptor {
  return [[[self alloc] init] autorelease];
}
- (instancetype)init {
  if ((self = [super init]))
    [self reset];
  return self;
}
- (void)reset {
  [_layouts release];
  [_attributes release];
  _layouts = [[PDDescriptorArray alloc] initWithClass:[MTLBufferLayoutDescriptor class]];
  _attributes = [[PDDescriptorArray alloc] initWithClass:[MTLAttributeDescriptor class]];
  _indexType = 0, _indexBufferIndex = 0;
}
- (void)dealloc {
  [_layouts release];
  [_attributes release];
  [super dealloc];
}
- (PDDescriptorArray *)layouts {
  return _layouts;
}
- (PDDescriptorArray *)attributes {
  return _attributes;
}
- (id)copyWithZone:(NSZone *)zone {
  MTLStageInputOutputDescriptor *c = [[[self class] allocWithZone:zone] init];
  [c->_layouts release];
  [c->_attributes release];
  c->_layouts = [_layouts copy], c->_attributes = [_attributes copy];
  c.indexType = _indexType, c.indexBufferIndex = _indexBufferIndex;
  return c;
}
@end

// events and fences: work runs in commit order on the device's thread, a signal is a step after the work before it
// and a wait holds that thread until the value arrives. Fences order encoders, which that order already does
#import <Metal/MTLDeviceInternal.h>
#import <Metal/MTLComputePipeline.h>
#import <Metal/MTLRenderPipeline.h>
#include <indium/pd-arguments.hpp>
#include <indium/pd-sync.hpp>
#include <mach/mach_time.h>
#include <IOKit/IOKitLib.h>
#include <condition_variable>
#include <mutex>
#include <vector>

typedef void (^PDSharedEventNotificationBlock)(id event, uint64_t value);

namespace IndiumPD {
__attribute__((visibility("hidden"))) void pushSurfaces(const std::weak_ptr<Indium::CommandBuffer> &commandBuffer);
__attribute__((visibility("hidden"))) extern void (*surfacesWritten)(void);
__attribute__((visibility("hidden"))) void addWait(std::shared_ptr<Indium::CommandBuffer> commandBuffer, std::function<bool()> ready);
__attribute__((visibility("hidden"))) void eventSignaled();
}

@interface PDEvent : NSObject {
@public
  std::mutex _mu;
  std::condition_variable _cv;
  uint64_t _value;
  std::vector<std::pair<uint64_t, std::pair<MTLSharedEventListener *, PDSharedEventNotificationBlock>>> _notify;
}
@property(nonatomic, retain) id<MTLDevice> device;
@property(nonatomic, copy) NSString *label;
- (instancetype)initWithDevice:(id<MTLDevice>)device;
- (void)signalValue:(uint64_t)value;
- (BOOL)waitForValue:(uint64_t)value timeoutMS:(uint64_t)ms;
@end

@implementation PDEvent
- (instancetype)initWithDevice:(id<MTLDevice>)device {
  if ((self = [super init]))
    _device = [device retain];
  return self;
}
- (void)dealloc {
  for (auto &n: _notify) {
    [n.second.first release];
    [n.second.second release];
  }
  [_device release];
  [_label release];
  [super dealloc];
}
// listeners whose value is reached run once, on their listener's queue
- (void)signalValue:(uint64_t)value {
  decltype(_notify) due;
  {
    std::lock_guard<std::mutex> lock(_mu);
    _value = value;
    for (auto it = _notify.begin(); it != _notify.end();) {
      if (it->first <= value) {
        due.push_back(*it);
        it = _notify.erase(it);
      } else {
        ++it;
      }
    }
  }
  _cv.notify_all();
  IndiumPD::eventSignaled();
  for (auto &n: due) {
    PDSharedEventNotificationBlock block = n.second.second;
    [self retain];
    dispatch_async(n.second.first.dispatchQueue, ^{
      block(self, value);
      [block release];
      [self release];
    });
    [n.second.first release];
  }
}
- (BOOL)waitForValue:(uint64_t)value timeoutMS:(uint64_t)ms {
  std::unique_lock<std::mutex> lock(_mu);
  if (ms == UINT64_MAX) {
    _cv.wait(lock, [&] { return _value >= value; });
    return YES;
  }
  return _cv.wait_for(lock, std::chrono::milliseconds(ms), [&] { return _value >= value; });
}
@end

// the CPU side of MTLSharedEvent, a handle names the event within this process
@interface PDSharedEvent : PDEvent
@property(nonatomic) uint64_t signaledValue;
@end

@interface MTLSharedEventHandle : NSObject <NSSecureCoding>
@property(nonatomic, readonly) NSString *label;
@property(nonatomic, readonly) PDSharedEvent *event;
- (instancetype)initWithEvent:(PDSharedEvent *)event;
@end

@implementation MTLSharedEventHandle
+ (BOOL)supportsSecureCoding {
  return YES;
}
- (instancetype)initWithEvent:(PDSharedEvent *)event {
  if ((self = [super init]))
    _event = [event retain];
  return self;
}
- (void)dealloc {
  [_event release];
  [super dealloc];
}
- (NSString *)label {
  return _event.label;
}
- (void)encodeWithCoder:(NSCoder *)coder {
  (void)coder;
}
- (instancetype)initWithCoder:(NSCoder *)coder {
  (void)coder;
  [self release];
  return nil;
}
@end

@implementation PDSharedEvent
- (uint64_t)signaledValue {
  std::lock_guard<std::mutex> lock(_mu);
  return _value;
}
- (void)setSignaledValue:(uint64_t)value {
  [self signalValue:value];
}
- (void)notifyListener:(MTLSharedEventListener *)listener atValue:(uint64_t)value block:(PDSharedEventNotificationBlock)block {
  BOOL now;
  {
    std::lock_guard<std::mutex> lock(_mu);
    now = _value >= value;
    if (!now)
      _notify.push_back({value, {[listener retain], [block copy]}});
  }
  if (!now) return;
  [self retain];
  PDSharedEventNotificationBlock b = [block copy];
  dispatch_async(listener.dispatchQueue, ^{
    b(self, value);
    [b release];
    [self release];
  });
}
- (BOOL)waitUntilSignaledValue:(uint64_t)value timeoutMS:(uint64_t)milliseconds {
  return [self waitForValue:value timeoutMS:milliseconds];
}
- (MTLSharedEventHandle *)newSharedEventHandle {
  return [[MTLSharedEventHandle alloc] initWithEvent:self];
}
@end

@interface PDFence : NSObject
@property(nonatomic, retain) id<MTLDevice> device;
@property(nonatomic, copy) NSString *label;
@end

@implementation PDFence
- (void)dealloc {
  [_device release];
  [_label release];
  [super dealloc];
}
@end

namespace IndiumPD {
  __attribute__((visibility("hidden"))) double commandTime(std::shared_ptr<Indium::CommandBuffer> commandBuffer, bool gpu, bool end);
}

@implementation MTLCommandBufferInternal (PDEvents)
// Qt Quick reads these after every frame
- (CFTimeInterval)GPUStartTime {
  return IndiumPD::commandTime(self.indiumCommandBuffer, true, false);
}
- (CFTimeInterval)GPUEndTime {
  return IndiumPD::commandTime(self.indiumCommandBuffer, true, true);
}
- (CFTimeInterval)kernelStartTime {
  return IndiumPD::commandTime(self.indiumCommandBuffer, false, false);
}
- (CFTimeInterval)kernelEndTime {
  return IndiumPD::commandTime(self.indiumCommandBuffer, false, true);
}
- (void)encodeSignalEvent:(PDEvent *)event value:(uint64_t)value {
  [event retain];
  // the CPU may be watching: what the work before the signal wrote has to be there when it sees the value
  std::weak_ptr<Indium::CommandBuffer> weak = self.indiumCommandBuffer;
  IndiumPD::addStep(self.indiumCommandBuffer, [event, value, weak] {
    IndiumPD::finishSubmitted();
    IndiumPD::pushSurfaces(weak);
    [event signalValue:value];
    [event release];
  });
}
- (void)encodeWaitForEvent:(PDEvent *)event value:(uint64_t)value {
  // other queues of the device go on while this one waits, one of them may send the signal
  std::shared_ptr<PDEvent> held([event retain], [](PDEvent *e) { [e release]; });
  IndiumPD::addWait(self.indiumCommandBuffer, [held, value] {
    std::lock_guard<std::mutex> lock(held.get()->_mu);
    return held.get()->_value >= value;
  });
}
- (void)addScheduledHandler:(void (^)(id<MTLCommandBuffer>))block {
  void (^b)(id<MTLCommandBuffer>) = [block copy];
  id<MTLCommandBuffer> cb = [self retain];
  self.indiumCommandBuffer->addScheduledHandler([b, cb](std::shared_ptr<Indium::CommandBuffer>) {
    b(cb);
    [b release];
    [cb release];
  });
}
// commit hands the buffer to the queue in order, so a committed buffer is already scheduled
- (void)waitUntilScheduled {
}
- (id<MTLBlitCommandEncoder>)blitCommandEncoderWithDescriptor:(id)descriptor {
  (void)descriptor;
  return [self blitCommandEncoder];
}
// errors are reported by status and error, nothing extra is kept per encoder
- (NSUInteger)errorOptions {
  return 0;
}
- (id)logs {
  return nil;
}
- (BOOL)retainedReferences {
  return YES;
}
@end

@implementation MTLCommandQueueInternal (PDDescriptors)
- (id<MTLCommandBuffer>)commandBufferWithDescriptor:(MTLCommandBufferDescriptor *)descriptor {
  (void)descriptor;
  return [self commandBuffer];
}
@end

#define PD_FENCES(cls)                                                           \
  @implementation cls (PDFences)                                                 \
  -(void)updateFence : (id)fence {                                               \
    (void)fence;                                                                 \
  }                                                                              \
  -(void)waitForFence : (id)fence {                                              \
    (void)fence;                                                                 \
  }                                                                              \
  -(void)useResource : (id)resource usage : (NSUInteger)usage {                  \
    (void)resource, (void)usage;                                                 \
  }                                                                              \
  -(void)useResources : (const id *)r count : (NSUInteger)n usage : (NSUInteger)u { \
    (void)r, (void)n, (void)u;                                                   \
  }                                                                              \
  -(void)useHeap : (id)heap {                                                    \
    (void)heap;                                                                  \
  }                                                                              \
  @end

// every resource is resident, and encoders already run one after another in order
PD_FENCES(MTLComputeCommandEncoderInternal)
PD_FENCES(MTLBlitCommandEncoderInternal)
PD_FENCES(MTLRenderCommandEncoderInternal)

// a range of slots is each slot in turn, a NULL entry clears its slot
#define PD_RANGES(cls, stage)                                                                                \
  @implementation cls (PDRanges##stage)                                                                      \
  -(void)set##stage##Textures : (const id<MTLTexture> *)textures withRange : (NSRange)range {                \
    for (NSUInteger i = 0; i < range.length; i++)                                                            \
      [self set##stage##Texture:textures[i] atIndex:range.location + i];                                     \
  }                                                                                                          \
  -(void)set##stage##SamplerStates : (const id<MTLSamplerState> *)samplers withRange : (NSRange)range {      \
    for (NSUInteger i = 0; i < range.length; i++)                                                            \
      [self set##stage##SamplerState:samplers[i] atIndex:range.location + i];                                \
  }                                                                                                          \
  @end

PD_RANGES(MTLRenderCommandEncoderInternal, Vertex)
PD_RANGES(MTLRenderCommandEncoderInternal, Fragment)
PD_RANGES(MTLComputeCommandEncoderInternal, )

@implementation MTLRenderCommandEncoderInternal (PDHeaps)
- (void)useHeap:(id)heap stages:(NSUInteger)stages {
  (void)heap, (void)stages;
}
- (void)useHeaps:(const id *)heaps count:(NSUInteger)count {
  (void)heaps, (void)count;
}
- (void)useHeaps:(const id *)heaps count:(NSUInteger)count stages:(NSUInteger)stages {
  (void)heaps, (void)count, (void)stages;
}
@end

// the executor puts a barrier after every draw
@implementation MTLRenderCommandEncoderInternal (PDBarriers)
- (void)memoryBarrierWithScope:(NSUInteger)scope afterStages:(NSUInteger)after beforeStages:(NSUInteger)before {
  (void)scope, (void)after, (void)before;
}
- (void)memoryBarrierWithResources:(const id *)resources count:(NSUInteger)count afterStages:(NSUInteger)after beforeStages:(NSUInteger)before {
  (void)resources, (void)count, (void)after, (void)before;
}
@end

// dispatches run one after another, in a concurrent encoder too, so each already sees what the one before wrote
@implementation MTLComputeCommandEncoderInternal (PDBarriers)
- (void)useHeaps:(const id *)heaps count:(NSUInteger)count {
  (void)heaps, (void)count;
}
- (void)memoryBarrierWithScope:(NSUInteger)scope {
  (void)scope;
}
- (void)memoryBarrierWithResources:(const id *)resources count:(NSUInteger)count {
  (void)resources, (void)count;
}
@end

// textures have one layout here, there is nothing to rearrange for either side
@implementation MTLBlitCommandEncoderInternal (PDLayouts)
- (void)optimizeContentsForGPUAccess:(id)texture {
  (void)texture;
}
- (void)optimizeContentsForCPUAccess:(id)texture {
  (void)texture;
}
@end

@implementation MTLRenderCommandEncoderInternal (PDStages)
- (void)updateFence:(id)fence afterStages:(NSUInteger)stages {
  (void)fence, (void)stages;
}
- (void)waitForFence:(id)fence beforeStages:(NSUInteger)stages {
  (void)fence, (void)stages;
}
- (void)useResource:(id)resource usage:(NSUInteger)usage stages:(NSUInteger)stages {
  (void)resource, (void)usage, (void)stages;
}
- (void)useResources:(const id *)r count:(NSUInteger)n usage:(NSUInteger)u stages:(NSUInteger)s {
  (void)r, (void)n, (void)u, (void)s;
}
@end

// what the device can do: the Vulkan executor's limits, and no for features it has no path for. Timestamps are the
// CPU's clock on both sides
extern "C" int pd_vk_enabled(void) __attribute__((weak_import));

@implementation MTLDeviceInternal (PDLimits)
// no on the Vulkan executor: its GPU memory is apart from the arena, so MoltenVK picks managed storage and names
// what it writes with didModifyRange:, and only those bytes upload. the CPU path reads the arena itself
- (BOOL)hasUnifiedMemory {
  return !(pd_vk_enabled && pd_vk_enabled());
}
// what MoltenVK asks of a device while it sets up (seen in its message log on a Mac): the executor filters 32 bit
// floats linearly, resolves 32 bit formats by copying and has the BC formats in its table
- (BOOL)supports32BitFloatFiltering {
  return YES;
}
- (BOOL)supports32BitMSAA {
  return NO;
}
- (BOOL)supportsBCTextureCompression {
  return YES;
}
- (BOOL)isHeadless {
  return NO;
}
- (BOOL)isLowPower {
  return NO;
}
- (BOOL)isRemovable {
  return NO;
}
- (NSUInteger)location {
  return 0;
}
- (NSUInteger)locationNumber {
  return 0;
}
- (uint64_t)maxTransferRate {
  return 0;
}
// the registry entry of the GPU accelerator the window server draws through (the PCI display device when
// there is none), so callers can match the Metal device to the IOKit GPU and to CGDirectDisplayCopyCurrentMetalDevice
- (uint64_t)registryID {
  static uint64_t cached;
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    io_iterator_t iterator = IO_OBJECT_NULL;
    // the accelerator is what a Mac's Metal device names, its parent is the PCI device
    io_service_t accelerator = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceMatching("IOAccelerator"));
    if (accelerator != IO_OBJECT_NULL) {
      IORegistryEntryGetRegistryEntryID(accelerator, &cached);
      IOObjectRelease(accelerator);
      if (cached != 0)
        return;
    }
    if (IOServiceGetMatchingServices(MACH_PORT_NULL, IOServiceMatching("IOPCIDevice"), &iterator) != KERN_SUCCESS)
      return;
    io_registry_entry_t entry;
    while (cached == 0 && (entry = IOIteratorNext(iterator)) != IO_OBJECT_NULL) {
      CFTypeRef classCode = IORegistryEntryCreateCFProperty(entry, CFSTR("class-code"), kCFAllocatorDefault, 0);
      if (classCode != NULL && CFGetTypeID(classCode) == CFDataGetTypeID() && CFDataGetLength((CFDataRef)classCode) >= 4) {
        uint32_t code = 0;
        CFDataGetBytes((CFDataRef)classCode, CFRangeMake(0, 4), (UInt8 *)&code);
        if ((code >> 16) == 0x03)
          IORegistryEntryGetRegistryEntryID(entry, &cached);
      }
      if (classCode != NULL)
        CFRelease(classCode);
      IOObjectRelease(entry);
    }
    IOObjectRelease(iterator);
  });
  return cached;
}
- (uint32_t)peerGroupID {
  return 0;
}
- (uint32_t)peerIndex {
  return 0;
}
- (uint32_t)peerCount {
  return 1;
}
- (uint64_t)recommendedMaxWorkingSetSize {
  return 2ull << 30;
}
- (NSUInteger)currentAllocatedSize {
  return 0;
}
- (NSUInteger)maxBufferLength {
  return 1ull << 30;
}
- (NSUInteger)maxThreadgroupMemoryLength {
  return 32768;
}
- (MTLSize)maxThreadsPerThreadgroup {
  return MTLSizeMake(1024, 1024, 64);
}
- (NSUInteger)maxArgumentBufferSamplerCount {
  return 16;
}
// tier 1: argument buffers through argument encoders
- (NSUInteger)argumentBuffersSupport {
  return 0;
}
- (NSUInteger)readWriteTextureSupport {
  return 0;
}
- (NSUInteger)maximumConcurrentCompilationTaskCount {
  return 1;
}
- (BOOL)shouldMaximizeConcurrentCompilation {
  return NO;
}
- (void)setShouldMaximizeConcurrentCompilation:(BOOL)value {
  (void)value;
}
- (BOOL)isDepth24Stencil8PixelFormatSupported {
  return NO;
}
- (BOOL)areProgrammableSamplePositionsSupported {
  return NO;
}
- (BOOL)areRasterOrderGroupsSupported {
  return NO;
}
- (BOOL)areBarycentricCoordsSupported {
  return NO;
}
- (BOOL)supportsShaderBarycentricCoordinates {
  return NO;
}
- (BOOL)supportsPullModelInterpolation {
  return NO;
}
- (BOOL)supportsQueryTextureLOD {
  return NO;
}
- (BOOL)supportsDynamicLibraries {
  return NO;
}
- (BOOL)supportsRenderDynamicLibraries {
  return NO;
}
- (BOOL)supportsFunctionPointers {
  return NO;
}
- (BOOL)supportsFunctionPointersFromRender {
  return NO;
}
- (BOOL)supportsRaytracing {
  return NO;
}
- (BOOL)supportsRaytracingFromRender {
  return NO;
}
- (BOOL)supportsPrimitiveMotionBlur {
  return NO;
}
- (BOOL)supportsPlacementSparse {
  return NO;
}
- (BOOL)supportsTextureSampleCount:(NSUInteger)count {
  return count == 1;
}
- (BOOL)supportsVertexAmplificationCount:(NSUInteger)count {
  return count == 1;
}
- (BOOL)supportsRasterizationRateMapWithLayerCount:(NSUInteger)count {
  (void)count;
  return NO;
}
- (BOOL)supportsCounterSampling:(NSUInteger)samplingPoint {
  (void)samplingPoint;
  return NO;
}
- (NSArray *)counterSets {
  return @[];
}
// macOS GPU family 1 and 2 feature sets (10000-10005)
- (BOOL)supportsFeatureSet:(NSUInteger)featureSet {
  return featureSet >= 10000 && featureSet <= 10005;
}
- (void)sampleTimestamps:(uint64_t *)cpuTimestamp gpuTimestamp:(uint64_t *)gpuTimestamp {
  uint64_t now = mach_absolute_time();
  if (cpuTimestamp) *cpuTimestamp = now;
  if (gpuTimestamp) *gpuTimestamp = now;
}
- (uint64_t)queryTimestampFrequency {
  mach_timebase_info_data_t tb;
  mach_timebase_info(&tb);
  return (uint64_t)(1e9 * tb.denom / tb.numer);
}
- (id<MTLCommandQueue>)newCommandQueueWithMaxCommandBufferCount:(NSUInteger)count {
  (void)count;
  return [self newCommandQueue];
}
- (id<MTLCommandQueue>)newCommandQueueWithDescriptor:(id)descriptor {
  (void)descriptor;
  return [self newCommandQueue];
}
- (id)newEvent {
  return [[PDEvent alloc] initWithDevice:self];
}
- (id)newSharedEvent {
  return [[PDSharedEvent alloc] initWithDevice:self];
}
- (id)newSharedEventWithHandle:(MTLSharedEventHandle *)handle {
  return [handle.event retain];
}
- (id)newFence {
  PDFence *f = [[PDFence alloc] init];
  f.device = self;
  return f;
}
@end

// a compiled library by path, the old spelling of newLibraryWithURL:. A path that is not a readable file fails with
// the library error a missing file gives
@implementation MTLDeviceInternal (PDLibraryFile)
- (id<MTLLibrary>)newLibraryWithFile:(NSString *)path error:(NSError **)error {
  return [self newLibraryWithURL:[NSURL fileURLWithPath:path] error:error];
}
@end

// the asynchronous pipeline and function makers, done in place: their callers already run them off their own thread
@implementation MTLDeviceInternal (PDAsync)
- (id<MTLRenderPipelineState>)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)descriptor
                                                           options:(MTLPipelineOption)options
                                                        reflection:(id *)reflection
                                                             error:(NSError **)error {
  (void)options;
  if (reflection) *reflection = nil;
  return [self newRenderPipelineStateWithDescriptor:descriptor error:error];
}
- (void)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)descriptor
                           completionHandler:(void (^)(id<MTLRenderPipelineState>, NSError *))handler {
  NSError *error = nil;
  id<MTLRenderPipelineState> state = [self newRenderPipelineStateWithDescriptor:descriptor error:&error];
  handler(state, error);
  [state release];
}
- (void)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)descriptor
                                     options:(MTLPipelineOption)options
                           completionHandler:(void (^)(id<MTLRenderPipelineState>, id, NSError *))handler {
  (void)options;
  NSError *error = nil;
  id<MTLRenderPipelineState> state = [self newRenderPipelineStateWithDescriptor:descriptor error:&error];
  handler(state, nil, error);
  [state release];
}
- (void)newComputePipelineStateWithFunction:(id<MTLFunction>)function
                          completionHandler:(void (^)(id<MTLComputePipelineState>, NSError *))handler {
  NSError *error = nil;
  id<MTLComputePipelineState> state = [self newComputePipelineStateWithFunction:function error:&error];
  handler(state, error);
  [state release];
}
- (void)newComputePipelineStateWithFunction:(id<MTLFunction>)function
                                    options:(MTLPipelineOption)options
                          completionHandler:(void (^)(id<MTLComputePipelineState>, id, NSError *))handler {
  NSError *error = nil;
  id<MTLComputePipelineState> state = [self newComputePipelineStateWithFunction:function options:options
                                                                     reflection:nil error:&error];
  handler(state, nil, error);
  [state release];
}
- (void)newComputePipelineStateWithDescriptor:(MTLComputePipelineDescriptor *)descriptor
                                      options:(MTLPipelineOption)options
                            completionHandler:(void (^)(id<MTLComputePipelineState>, id, NSError *))handler {
  NSError *error = nil;
  id<MTLComputePipelineState> state = [self newComputePipelineStateWithDescriptor:descriptor options:options
                                                                       reflection:nil error:&error];
  handler(state, nil, error);
  [state release];
}
@end

// GPU capture: PD has no capture tool, so scopes only bracket work and a capture never starts
#import <Metal/MTLCaptureManager.h>

@interface PDCaptureScope : NSObject
@property(nonatomic, retain) id<MTLDevice> device;
@property(nonatomic, retain) id<MTLCommandQueue> commandQueue;
@property(nonatomic, copy) NSString *label;
@end

@implementation PDCaptureScope
- (void)dealloc {
  [_device release];
  [_commandQueue release];
  [_label release];
  [super dealloc];
}
- (void)beginScope {
}
- (void)endScope {
}
@end

@implementation MTLCaptureManager (PDCapture)
static id pdDefaultCaptureScope;

+ (MTLCaptureManager *)sharedCaptureManager {
  static MTLCaptureManager *shared;
  static dispatch_once_t once;
  dispatch_once(&once, ^{ shared = [[MTLCaptureManager alloc] init]; });
  return shared;
}
- (id)newCaptureScopeWithDevice:(id<MTLDevice>)device {
  PDCaptureScope *s = [[PDCaptureScope alloc] init];
  s.device = device;
  return s;
}
- (id)newCaptureScopeWithCommandQueue:(id<MTLCommandQueue>)queue {
  PDCaptureScope *s = [[PDCaptureScope alloc] init];
  s.commandQueue = queue, s.device = queue.device;
  return s;
}
- (id)defaultCaptureScope {
  return pdDefaultCaptureScope;
}
- (void)setDefaultCaptureScope:(id)scope {
  [scope retain];
  [pdDefaultCaptureScope release];
  pdDefaultCaptureScope = scope;
}
- (BOOL)isCapturing {
  return NO;
}
- (BOOL)supportsDestination:(NSInteger)destination {
  (void)destination;
  return NO;
}
- (BOOL)startCaptureWithDescriptor:(MTLCaptureDescriptor *)descriptor error:(NSError **)error {
  (void)descriptor;
  if (error) *error = [NSError errorWithDomain:@"MTLCaptureErrorDomain" code:1 userInfo:@{NSLocalizedDescriptionKey: @"capture is not supported"}];
  return NO;
}
- (void)startCaptureWithDevice:(id<MTLDevice>)device {
  (void)device;
}
- (void)startCaptureWithCommandQueue:(id<MTLCommandQueue>)queue {
  (void)queue;
}
- (void)startCaptureWithScope:(id)scope {
  (void)scope;
}
- (void)stopCapture {
}
@end

// vertex buffers with an attribute stride, read by layouts whose stride is MTLBufferLayoutStrideDynamic
// (MoltenVK binds this way for VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE). Each bind sets the stride
// the next draw substitutes for the dynamic one
@implementation MTLRenderCommandEncoderInternal (PDDynamicStride)
- (void)setVertexBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset attributeStride:(NSUInteger)stride atIndex:(NSUInteger)index {
  [self setVertexBuffer:buffer offset:offset atIndex:index];
  IndiumPD::setVertexStride(self.encoder, stride, index);
}
- (void)setVertexBuffers:(const id<MTLBuffer> *)buffers offsets:(const NSUInteger *)offsets attributeStrides:(const NSUInteger *)strides withRange:(NSRange)range {
  [self setVertexBuffers:buffers offsets:offsets withRange:range];
  for (NSUInteger i = 0; i < range.length; i++)
    IndiumPD::setVertexStride(self.encoder, strides[i], range.location + i);
}
- (void)setVertexBufferOffset:(NSUInteger)offset attributeStride:(NSUInteger)stride atIndex:(NSUInteger)index {
  [self setVertexBufferOffset:offset atIndex:index];
  IndiumPD::setVertexStride(self.encoder, stride, index);
}
- (void)setVertexBytes:(const void *)bytes length:(NSUInteger)length attributeStride:(NSUInteger)stride atIndex:(NSUInteger)index {
  [self setVertexBytes:bytes length:length atIndex:index];
  IndiumPD::setVertexStride(self.encoder, stride, index);
}
@end

// the samples that pass in the draws after it, added up at offset in the pass's visibilityResultBuffer
@implementation MTLRenderCommandEncoderInternal (PDVisibility)
- (void)setVisibilityResultMode:(NSUInteger)mode offset:(NSUInteger)offset {
  self.encoder->setVisibilityResultMode(static_cast<Indium::VisibilityResultMode>(mode), offset);
}
@end

// store actions given at the end of a pass (MTLStoreActionUnknown in its descriptor). Options only matter to
// custom sample positions, which this device has none of
@implementation MTLRenderCommandEncoderInternal (PDStoreActions)
- (void)setColorStoreAction:(NSUInteger)action atIndex:(NSUInteger)index {
  IndiumPD::setStoreAction(self.encoder, (int)index, static_cast<Indium::StoreAction>(action));
}
- (void)setDepthStoreAction:(NSUInteger)action {
  IndiumPD::setStoreAction(self.encoder, IndiumPD::storeDepth, static_cast<Indium::StoreAction>(action));
}
- (void)setStencilStoreAction:(NSUInteger)action {
  IndiumPD::setStoreAction(self.encoder, IndiumPD::storeStencil, static_cast<Indium::StoreAction>(action));
}
- (void)setColorStoreActionOptions:(NSUInteger)options atIndex:(NSUInteger)index {
  (void)options, (void)index;
}
- (void)setDepthStoreActionOptions:(NSUInteger)options {
  (void)options;
}
- (void)setStencilStoreActionOptions:(NSUInteger)options {
  (void)options;
}
@end

// heaps: one arena range. Placement heaps put resources where they are told (aliasing each other), automatic ones
// one after another. Resources say which heap they came from
#import <Metal/MTLBufferInternal.h>
#import <Metal/MTLTextureInternal.h>
#import <Metal/MTLDescriptorsInternal.h>
#import <Metal/MTLTextureDescriptor.h>
#include <objc/runtime.h>

typedef struct {
  NSUInteger size, align;
} PDSizeAndAlign;

static const NSUInteger pdHeapAlign = 256;
static char pdHeapKey, pdHeapOffsetKey, pdAliasableKey, pdSurfaceKey;

static NSUInteger pdAlignUp(NSUInteger n, NSUInteger a) {
  return (n + a - 1) & ~(a - 1);
}

@interface PDHeap : NSObject {
@public
  std::shared_ptr<void> _range;
  NSUInteger _next;
}
@property(nonatomic, retain) id<MTLDevice> device;
@property(nonatomic, copy) NSString *label;
@property(nonatomic) NSUInteger size, storageMode, cpuCacheMode, hazardTrackingMode, resourceOptions;
@property(nonatomic) NSInteger type;
@end

@implementation PDHeap
- (void)dealloc {
  [_device release];
  [_label release];
  [super dealloc];
}
- (NSUInteger)usedSize {
  return _type == 1 ? _size : _next; // placement heaps are wholly in use
}
- (NSUInteger)currentAllocatedSize {
  return _size;
}
- (NSUInteger)maxAvailableSizeWithAlignment:(NSUInteger)alignment {
  NSUInteger at = pdAlignUp(_next, alignment ? alignment : 1);
  return at < _size ? _size - at : 0;
}
- (NSUInteger)setPurgeableState:(NSUInteger)state {
  (void)state;
  return 1; // MTLPurgeableStateNonVolatile
}
- (id<MTLBuffer>)placeBuffer:(NSUInteger)length options:(NSUInteger)options offset:(NSUInteger)offset {
  if (offset + length > _size) return nil;
  auto device = ((MTLDeviceInternal *)_device).device;
  MTLBufferInternal *b = [[MTLBufferInternal alloc] initWithBuffer:IndiumPD::newPlacedBuffer(device, _range, offset, length)
                                                           device:_device resourceOptions:options];
  objc_setAssociatedObject(b, &pdHeapKey, self, OBJC_ASSOCIATION_RETAIN);
  objc_setAssociatedObject(b, &pdHeapOffsetKey, @(offset), OBJC_ASSOCIATION_RETAIN);
  return b;
}
- (id<MTLTexture>)placeTexture:(MTLTextureDescriptor *)descriptor offset:(NSUInteger)offset {
  Indium::TextureDescriptor d = [descriptor asIndiumDescriptor];
  if (offset + IndiumPD::textureStorageSize(d) > _size) return nil;
  auto device = ((MTLDeviceInternal *)_device).device;
  MTLTextureInternal *t = [[MTLTextureInternal alloc] initWithTexture:IndiumPD::newPlacedTexture(device, _range, offset, d)
                                                               device:_device resourceOptions:descriptor.resourceOptions];
  [t setHeap:self offset:offset];
  return t;
}
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)length options:(NSUInteger)options offset:(NSUInteger)offset {
  return [self placeBuffer:length options:options offset:offset];
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor offset:(NSUInteger)offset {
  return [self placeTexture:descriptor offset:offset];
}
- (id<MTLBuffer>)newBufferWithLength:(NSUInteger)length options:(NSUInteger)options {
  NSUInteger at = pdAlignUp(_next, pdHeapAlign);
  id<MTLBuffer> b = [self placeBuffer:length options:options offset:at];
  if (b) _next = at + length;
  return b;
}
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor {
  NSUInteger at = pdAlignUp(_next, pdHeapAlign);
  id<MTLTexture> t = [self placeTexture:descriptor offset:at];
  if (t) _next = at + IndiumPD::textureStorageSize([descriptor asIndiumDescriptor]);
  return t;
}
@end

@implementation MTLDeviceInternal (PDHeaps)
- (PDSizeAndAlign)heapBufferSizeAndAlignWithLength:(NSUInteger)length options:(NSUInteger)options {
  (void)options;
  return (PDSizeAndAlign){pdAlignUp(length ? length : 1, pdHeapAlign), pdHeapAlign};
}
- (PDSizeAndAlign)heapTextureSizeAndAlignWithDescriptor:(MTLTextureDescriptor *)descriptor {
  return (PDSizeAndAlign){pdAlignUp(IndiumPD::textureStorageSize([descriptor asIndiumDescriptor]), pdHeapAlign), pdHeapAlign};
}
- (id)newHeapWithDescriptor:(MTLHeapDescriptor *)descriptor {
  if (!descriptor.size) return nil;
  PDHeap *h = [[PDHeap alloc] init];
  h.device = self;
  h.size = pdAlignUp(descriptor.size, pdHeapAlign), h.type = descriptor.type, h.storageMode = descriptor.storageMode;
  h.cpuCacheMode = descriptor.cpuCacheMode, h.hazardTrackingMode = descriptor.hazardTrackingMode;
  h.resourceOptions = descriptor.cpuCacheMode | (descriptor.storageMode << 4) | (descriptor.hazardTrackingMode << 8);
  h->_range = IndiumPD::newArenaRange(h.size);
  return h;
}
@end

// a texture buffer: one row of width texels over an MTLBuffer's bytes, made by newTextureWithDescriptor:offset:bytesPerRow:
@implementation MTLTextureDescriptor (PDTextureBuffer)
+ (MTLTextureDescriptor *)textureBufferDescriptorWithPixelFormat:(MTLPixelFormat)pixelFormat width:(NSUInteger)width
                                                 resourceOptions:(MTLResourceOptions)resourceOptions
                                                           usage:(MTLTextureUsage)usage {
  MTLTextureDescriptor *d = [[[MTLTextureDescriptor alloc] init] autorelease];
  d.textureType = MTLTextureTypeTextureBuffer;
  d.pixelFormat = pixelFormat;
  d.width = width, d.height = 1, d.depth = 1;
  d.mipmapLevelCount = 1, d.arrayLength = 1, d.sampleCount = 1;
  // storage, cache and hazard tracking modes are read from the options
  d.resourceOptions = resourceOptions;
  d.usage = usage;
  return d;
}
@end

// a texture over a buffer's bytes (linear images), its rows have to be the tight rows the executor reads. A texture
// buffer is one row, whatever row pitch the caller passes
@implementation MTLBufferInternal (PDTextures)
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor offset:(NSUInteger)offset
                               bytesPerRow:(NSUInteger)bytesPerRow {
  Indium::TextureDescriptor d = [descriptor asIndiumDescriptor];
  if (descriptor.textureType == MTLTextureTypeTextureBuffer)
    d.height = 1, d.depth = 1, bytesPerRow = IndiumPD::tightRowBytes(d.pixelFormat, d.width);
  if (bytesPerRow != IndiumPD::tightRowBytes(d.pixelFormat, d.width)) {
    NSLog(@"Metal: a texture over a buffer needs %zu-byte rows, not %lu", IndiumPD::tightRowBytes(d.pixelFormat, d.width),
          (unsigned long)bytesPerRow);
    return nil;
  }
  // a texture buffer's bytes are its row, the storage size rounds a slice up
  size_t need = descriptor.textureType == MTLTextureTypeTextureBuffer ? bytesPerRow : IndiumPD::textureStorageSize(d);
  if (offset + need > self.length) return nil;
  MTLTextureInternal *t = [[MTLTextureInternal alloc] initWithTexture:IndiumPD::newBufferTexture(self.buffer, offset, d)
                                                               device:self.device resourceOptions:descriptor.resourceOptions];
  [t setBuffer:self offset:offset bytesPerRow:bytesPerRow];
  return t;
}
- (id)heap {
  return objc_getAssociatedObject(self, &pdHeapKey);
}
- (NSUInteger)heapOffset {
  return [objc_getAssociatedObject(self, &pdHeapOffsetKey) unsignedIntegerValue];
}
- (void)makeAliasable {
  objc_setAssociatedObject(self, &pdAliasableKey, @YES, OBJC_ASSOCIATION_RETAIN);
}
- (BOOL)isAliasable {
  return [objc_getAssociatedObject(self, &pdAliasableKey) boolValue];
}
- (NSUInteger)setPurgeableState:(NSUInteger)state {
  (void)state;
  return 1;
}
- (NSUInteger)allocatedSize {
  return self.length;
}
@end

// rows are tight, so any alignment of the format's own pixels will do
@implementation MTLDeviceInternal (PDLinear)
- (NSUInteger)minimumLinearTextureAlignmentForPixelFormat:(NSUInteger)format {
  (void)format;
  return 1;
}
- (NSUInteger)minimumTextureBufferAlignmentForPixelFormat:(NSUInteger)format {
  (void)format;
  return 1;
}
@end

@interface PDSurfaceHolder : NSObject {
@public
  void *_surface;
  NSUInteger _plane;
}
- (id)surface;
- (NSUInteger)plane;
@end

@implementation MTLTextureInternal (PDResource)
- (void)makeAliasable {
  objc_setAssociatedObject(self, &pdAliasableKey, @YES, OBJC_ASSOCIATION_RETAIN);
}
- (BOOL)isAliasable {
  return [objc_getAssociatedObject(self, &pdAliasableKey) boolValue];
}
- (NSUInteger)setPurgeableState:(NSUInteger)state {
  (void)state;
  return 1;
}
- (id)iosurface {
  return [(PDSurfaceHolder *)objc_getAssociatedObject(self, &pdSurfaceKey) surface];
}
- (NSUInteger)iosurfacePlane {
  return [(PDSurfaceHolder *)objc_getAssociatedObject(self, &pdSurfaceKey) plane];
}
@end

// IOSurface-backed textures: the arena copy is refreshed when the surface seed moves and written back after a GPU write
#include <chrono>
#include <condition_variable>
#include <dlfcn.h>
#include <mutex>
#include <unordered_map>

typedef struct PDSurfaceFns {
  void *(*retain)(void *);
  void (*release)(void *);
  int (*lock)(void *, uint32_t, uint32_t *);
  int (*unlock)(void *, uint32_t, uint32_t *);
  uint32_t (*seed)(void *);
  uint32_t (*surfaceID)(void *);
  size_t (*planeCount)(void *);
  void *(*base)(void *);
  size_t (*bpr)(void *);
  size_t (*height)(void *);
  void *(*planeBase)(void *, size_t);
  size_t (*planeBpr)(void *, size_t);
  size_t (*planeHeight)(void *, size_t);
} PDSurfaceFns;

static const PDSurfaceFns *pdSurfaceFns(void) {
  static PDSurfaceFns f;
  static dispatch_once_t once;
  static BOOL ok;
  dispatch_once(&once, ^{
    void *h = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_LAZY);
    if (!h) h = RTLD_DEFAULT;
    f.retain = (void *(*)(void *))dlsym(RTLD_DEFAULT, "CFRetain");
    f.release = (void (*)(void *))dlsym(RTLD_DEFAULT, "CFRelease");
    f.lock = (int (*)(void *, uint32_t, uint32_t *))dlsym(h, "IOSurfaceLock");
    f.unlock = (int (*)(void *, uint32_t, uint32_t *))dlsym(h, "IOSurfaceUnlock");
    f.seed = (uint32_t (*)(void *))dlsym(h, "IOSurfaceGetSeed");
    f.surfaceID = (uint32_t (*)(void *))dlsym(h, "IOSurfaceGetID");
    f.planeCount = (size_t (*)(void *))dlsym(h, "IOSurfaceGetPlaneCount");
    f.base = (void *(*)(void *))dlsym(h, "IOSurfaceGetBaseAddress");
    f.bpr = (size_t (*)(void *))dlsym(h, "IOSurfaceGetBytesPerRow");
    f.height = (size_t (*)(void *))dlsym(h, "IOSurfaceGetHeight");
    f.planeBase = (void *(*)(void *, size_t))dlsym(h, "IOSurfaceGetBaseAddressOfPlane");
    f.planeBpr = (size_t (*)(void *, size_t))dlsym(h, "IOSurfaceGetBytesPerRowOfPlane");
    f.planeHeight = (size_t (*)(void *, size_t))dlsym(h, "IOSurfaceGetHeightOfPlane");
    ok = f.retain && f.release && f.lock && f.unlock && f.seed && f.surfaceID && f.planeCount && f.base && f.bpr && f.height &&
         f.planeBase && f.planeBpr && f.planeHeight;
  });
  return ok ? &f : NULL;
}

@implementation PDSurfaceHolder
- (id)surface {
  return (__bridge id)_surface;
}
- (NSUInteger)plane {
  return _plane;
}
- (void)dealloc {
  if (_surface) pdSurfaceFns()->release(_surface);
  [super dealloc];
}
@end

namespace {
// surfaces that committed command buffers have still to write, by id, with how many
std::mutex pdSurfaceWritesLock;
std::condition_variable pdSurfaceWritten;
std::unordered_map<uint32_t, int> pdSurfaceWrites;

struct PDSurfaceState {
  const PDSurfaceFns *f;
  void *surface;
  size_t plane, rows;
  uint32_t seen = UINT32_MAX;
  ~PDSurfaceState() { f->release(surface); }

  uint8_t *rowsAt(size_t *bpr, size_t *height) {
    if (f->planeCount(surface) == 0) {
      *bpr = f->bpr(surface), *height = f->height(surface);
      return (uint8_t *)f->base(surface);
    }
    *bpr = f->planeBpr(surface, plane), *height = f->planeHeight(surface, plane);
    return (uint8_t *)f->planeBase(surface, plane);
  }

  // copies min(rows, heights) rows of min(row bytes) between surface and arena
  void copy(uint8_t *tex, size_t texBpr, bool toTexture) {
    size_t bpr, height;
    uint8_t *src = rowsAt(&bpr, &height);
    size_t n = std::min(rows, height), w = std::min(bpr, texBpr);
    for (size_t y = 0; y < n; y++) {
      if (toTexture) memcpy(tex + y * texBpr, src + y * bpr, w);
      else memcpy(src + y * bpr, tex + y * texBpr, w);
    }
  }
};
}

// QuartzCore is found at run time, a program that shows no layers has not loaded it
@interface NSObject (PDSurfacesWritten)
+ (void)_surfacesWritten;
@end

static void tellLayers(void) {
  static Class context;
  if (!context) context = objc_getClass("CALayerContext");
  if ([context respondsToSelector:@selector(_surfacesWritten)]) [context _surfacesWritten];
}

@implementation MTLDeviceInternal (PDSurfaces)
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor iosurface:(struct __IOSurface *)iosurface
                                     plane:(NSUInteger)plane {
  const PDSurfaceFns *f = pdSurfaceFns();
  if (!f || !iosurface) return nil;
  static dispatch_once_t once;
  dispatch_once(&once, ^{ IndiumPD::surfacesWritten = tellLayers; });
  size_t planes = f->planeCount(iosurface);
  if ((planes == 0 && plane != 0) || (planes != 0 && plane >= planes)) return nil;
  MTLTextureInternal *t = (MTLTextureInternal *)[self newTextureWithDescriptor:descriptor];
  if (!t) return nil;

  auto state = std::make_shared<PDSurfaceState>();
  state->f = f, state->surface = f->retain(iosurface), state->plane = plane, state->rows = descriptor.height;
  auto link = std::make_shared<IndiumPD::SurfaceLink>();
  link->pull = [state](uint8_t *bytes, size_t bpr) {
    uint32_t seed = state->f->seed(state->surface);
    if (seed == state->seen) return false;
    state->f->lock(state->surface, 1, NULL);
    state->copy(bytes, bpr, true);
    state->f->unlock(state->surface, 1, NULL);
    state->seen = seed;
    return true;
  };
  link->begin = [state] {
    std::lock_guard<std::mutex> lock(pdSurfaceWritesLock);
    pdSurfaceWrites[state->f->surfaceID(state->surface)]++;
  };
  link->end = [state] {
    {
      std::lock_guard<std::mutex> lock(pdSurfaceWritesLock);
      auto it = pdSurfaceWrites.find(state->f->surfaceID(state->surface));
      if (it != pdSurfaceWrites.end() && --it->second <= 0) pdSurfaceWrites.erase(it);
    }
    pdSurfaceWritten.notify_all();
  };
  link->push = [state](const uint8_t *bytes, size_t bpr) {
    state->f->lock(state->surface, 0, NULL);
    state->copy(const_cast<uint8_t *>(bytes), bpr, false);
    uint32_t seed = 0;
    state->f->unlock(state->surface, 0, &seed);
    state->seen = seed;
  };
  if (!IndiumPD::linkSurface(t.texture, link)) {
    [t release];
    return nil;
  }

  PDSurfaceHolder *holder = [PDSurfaceHolder new];
  holder->_surface = f->retain(iosurface), holder->_plane = plane;
  objc_setAssociatedObject(t, &pdSurfaceKey, holder, OBJC_ASSOCIATION_RETAIN);
  [holder release];
  return t;
}

// Core Animation asks before it draws a surface, which has the committed work in it only once that has run.
// Work can wait for something the caller does later, so this gives up after a second
+ (void)_pdWaitForSurfaceWrites:(struct __IOSurface *)iosurface {
  const PDSurfaceFns *f = pdSurfaceFns();
  if (!f || !iosurface) return;
  uint32_t surfaceID = f->surfaceID(iosurface);
  std::unique_lock<std::mutex> lock(pdSurfaceWritesLock);
  pdSurfaceWritten.wait_for(lock, std::chrono::seconds(1), [&] { return pdSurfaceWrites.count(surfaceID) == 0; });
}
@end


// function constants: reflection from !air.function_constants, specialised functions built by indium-pd
#import <Metal/MTLLibraryInternal.h>

@interface MTLFunctionConstant : NSObject
@property(nonatomic, copy) NSString *name;
@property(nonatomic) NSUInteger type, index;
@property(nonatomic) BOOL required;
@end

@implementation MTLFunctionConstant
- (void)dealloc {
  [_name release];
  [super dealloc];
}
@end

// MSL type names to MTLDataType (Apple's numbering)
static NSUInteger dataTypeNamed(const std::string &t) {
  static const struct { const char *base; NSUInteger first; } bases[] = {
    { "float", 3 }, { "half", 16 }, { "int", 29 }, { "uint", 33 }, { "short", 37 }, { "ushort", 41 },
    { "char", 45 }, { "uchar", 49 }, { "bool", 53 },
  };

  if (t == "long") return 81;
  if (t == "ulong") return 85;
  for (auto &b : bases) {
    size_t n = strlen(b.base);
    if (t.compare(0, n, b.base)) continue;
    if (t.size() == n) return b.first;
    if (t.size() == n + 1 && t[n] >= '2' && t[n] <= '4') return b.first + (t[n] - '1');
  }
  return 0;
}

static char pdFunctionConstantsKey;

@implementation MTLFunctionInternal (PDConstants)
- (NSDictionary *)functionConstantsDictionary {
  NSDictionary *d = objc_getAssociatedObject(self, &pdFunctionConstantsKey);

  if (d) return d;
  NSMutableDictionary *m = [NSMutableDictionary dictionary];
  for (auto &c : IndiumPD::functionConstants(self.function)) {
    MTLFunctionConstant *fc = [[MTLFunctionConstant alloc] init];
    fc.name = [NSString stringWithUTF8String:c.name.c_str()];
    fc.type = dataTypeNamed(c.type), fc.index = c.index, fc.required = c.required;
    m[fc.name] = fc;
    [fc release];
  }
  objc_setAssociatedObject(self, &pdFunctionConstantsKey, m, OBJC_ASSOCIATION_RETAIN);
  return m;
}
@end

@implementation MTLLibraryInternal (PDConstants)
- (id<MTLFunction>)newFunctionWithName:(NSString *)name constantValues:(MTLFunctionConstantValues *)values
                                 error:(NSError **)error {
  Ivar iv = class_getInstanceVariable([MTLLibraryInternal class], "_library");
  auto lib = *(std::shared_ptr<Indium::Library> *)((char *)self + ivar_getOffset(iv));
  std::vector<IndiumPD::ConstantValue> v;

  for (NSNumber *k in values->_byIndex) {
    NSData *b = values->_byIndex[k][1];
    v.push_back({ (uint32_t)k.unsignedIntegerValue, "", { (const uint8_t *)b.bytes, (const uint8_t *)b.bytes + b.length } });
  }
  for (NSString *k in values->_byName) {
    NSData *b = values->_byName[k][1];
    v.push_back({ ~0u, k.UTF8String, { (const uint8_t *)b.bytes, (const uint8_t *)b.bytes + b.length } });
  }

  auto fn = IndiumPD::specializeFunction(lib, name.UTF8String, v);
  if (!fn) {
    if (error)
      *error = [NSError errorWithDomain:@"MTLLibraryErrorDomain" code:5
                               userInfo:@{ NSLocalizedDescriptionKey : [NSString stringWithFormat:@"no function %@", name] }];
    return nil;
  }
  return [[MTLFunctionInternal alloc] initWithFunction:fn device:self.device];
}
- (void)newFunctionWithName:(NSString *)name constantValues:(MTLFunctionConstantValues *)values
          completionHandler:(void (^)(id<MTLFunction>, NSError *))handler {
  NSError *e = nil;
  id<MTLFunction> f = [self newFunctionWithName:name constantValues:values error:&e];

  handler(f, e);
  [f release];
}
@end

// argument encoders: the layout is the shader struct's own, 8 bytes for each resource and constants as they are. The
// data type numbers are metal-cpp's (Apache-2.0)
struct PDArgument {
  IndiumPD::ArgumentKind kind;
  size_t index, offset, size, count;
};

// a constant's size and alignment in a Metal struct: three lanes take the room of four, a matrix is its columns
static bool dataTypeLayout(NSUInteger type, size_t *size, size_t *align) {
  static const struct { NSUInteger first, bytes; } scalars[] = {
    { 3, 4 }, { 16, 2 }, { 29, 4 }, { 33, 4 }, { 37, 2 }, { 41, 2 }, { 45, 1 }, { 49, 1 }, { 53, 1 }, { 81, 8 }, { 85, 8 }, { 121, 2 },
  };
  NSUInteger lanes = 0, columns = 1, bytes = 0;

  if ((type >= 7 && type <= 15) || (type >= 20 && type <= 28)) {
    NSUInteger k = type - (type <= 15 ? 7 : 20);
    columns = k / 3 + 2, lanes = k % 3 + 2, bytes = type <= 15 ? 4 : 2;
  } else {
    for (auto &s : scalars)
      if (type >= s.first && type < s.first + 4)
        lanes = type - s.first + 1, bytes = s.bytes;
  }
  if (!lanes)
    return false;
  *align = bytes * (lanes == 3 ? 4 : lanes);
  *size = *align * columns;
  return true;
}

@protocol MTLArgumentEncoder <NSObject>
@property(readonly) id<MTLDevice> device;
@property(copy, atomic) NSString *label;
@property(readonly) NSUInteger encodedLength, alignment;
- (void)setArgumentBuffer:(id<MTLBuffer>)argumentBuffer offset:(NSUInteger)offset;
- (void)setBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)setTexture:(id<MTLTexture>)texture atIndex:(NSUInteger)index;
- (void)setSamplerState:(id<MTLSamplerState>)sampler atIndex:(NSUInteger)index;
- (void *)constantDataAtIndex:(NSUInteger)index;
@end

@interface PDArgumentEncoder : NSObject <MTLArgumentEncoder> {
@public
  std::vector<PDArgument> _arguments;
  id<MTLBuffer> _target;
  NSUInteger _offset;
}
@property(retain) id<MTLDevice> device;
@property(copy, atomic) NSString *label;
@property NSUInteger encodedLength, alignment;
@end

@implementation PDArgumentEncoder
- (void)dealloc {
  [_target release];
  [_device release];
  [_label release];
  [super dealloc];
}
- (void)setArgumentBuffer:(id<MTLBuffer>)argumentBuffer offset:(NSUInteger)offset {
  id old = _target;
  _target = [argumentBuffer retain], _offset = offset;
  [old release];
}
- (void)setArgumentBuffer:(id<MTLBuffer>)argumentBuffer startOffset:(NSUInteger)startOffset arrayElement:(NSUInteger)arrayElement {
  [self setArgumentBuffer:argumentBuffer offset:startOffset + arrayElement * _encodedLength];
}
// where the argument with this index goes, NULL when there is none of that kind or no room for it
- (void *)slot:(NSUInteger)index kind:(IndiumPD::ArgumentKind)kind {
  static const char *const names[] = { "buffer", "texture", "sampler", "constant" };
  for (auto &a : _arguments) {
    if (index < a.index || index >= a.index + (a.count ? a.count : 1) || a.kind != kind) continue;
    size_t at = _offset + a.offset + (index - a.index) * a.size;
    if (at + a.size > _target.length) break;
    return (char *)_target.contents + at;
  }
  NSLog(@"Metal: argument encoder %p has no %s %lu in its buffer of %lu bytes", self, names[(int)kind], (unsigned long)index,
        (unsigned long)_target.length);
  return NULL;
}
- (void)setBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index {
  if (uint64_t *at = (uint64_t *)[self slot:index kind:IndiumPD::ArgumentKind::buffer])
    *at = buffer ? IndiumPD::argumentWord(((MTLBufferInternal *)buffer).buffer, offset) : 0;
}
- (void)setBuffers:(const id<MTLBuffer> *)buffers offsets:(const NSUInteger *)offsets withRange:(NSRange)range {
  for (NSUInteger i = 0; i < range.length; i++)
    [self setBuffer:buffers[i] offset:offsets[i] atIndex:range.location + i];
}
- (void)setTexture:(id<MTLTexture>)texture atIndex:(NSUInteger)index {
  if (uint64_t *at = (uint64_t *)[self slot:index kind:IndiumPD::ArgumentKind::texture])
    *at = texture ? IndiumPD::argumentWord(((MTLTextureInternal *)texture).texture) : 0;
}
- (void)setTextures:(const id<MTLTexture> *)textures withRange:(NSRange)range {
  for (NSUInteger i = 0; i < range.length; i++)
    [self setTexture:textures[i] atIndex:range.location + i];
}
- (void)setSamplerState:(id<MTLSamplerState>)sampler atIndex:(NSUInteger)index {
  if (uint64_t *at = (uint64_t *)[self slot:index kind:IndiumPD::ArgumentKind::sampler])
    *at = sampler ? IndiumPD::argumentWord(((MTLSamplerStateInternal *)sampler).state) : 0;
}
- (void)setSamplerStates:(const id<MTLSamplerState> *)samplers withRange:(NSRange)range {
  for (NSUInteger i = 0; i < range.length; i++)
    [self setSamplerState:samplers[i] atIndex:range.location + i];
}
- (void *)constantDataAtIndex:(NSUInteger)index {
  return [self slot:index kind:IndiumPD::ArgumentKind::constant];
}
// a tier 1 device has no argument buffers inside argument buffers
- (id<MTLArgumentEncoder>)newArgumentEncoderForBufferAtIndex:(NSUInteger)index {
  NSLog(@"Metal: argument %lu is no argument buffer of its own, tier 1 has none", (unsigned long)index);
  return nil;
}
@end

@implementation MTLDeviceInternal (PDArguments)
- (id<MTLArgumentEncoder>)newArgumentEncoderWithArguments:(NSArray<MTLArgumentDescriptor *> *)arguments {
  PDArgumentEncoder *e = [[PDArgumentEncoder alloc] init];
  size_t at = 0, most = 1;

  // members lie in the order of their ids, whatever the order of the array
  arguments = [arguments sortedArrayUsingComparator:^NSComparisonResult(MTLArgumentDescriptor *a, MTLArgumentDescriptor *b) {
    return a.index < b.index ? NSOrderedAscending : a.index > b.index ? NSOrderedDescending : NSOrderedSame;
  }];
  for (MTLArgumentDescriptor *d in arguments) {
    IndiumPD::ArgumentKind kind = IndiumPD::ArgumentKind::constant;
    size_t size = 8, align = 8;

    if (d.dataType == 60) kind = IndiumPD::ArgumentKind::buffer;
    else if (d.dataType == 58) kind = IndiumPD::ArgumentKind::texture;
    else if (d.dataType == 59) kind = IndiumPD::ArgumentKind::sampler;
    else if (!dataTypeLayout(d.dataType, &size, &align)) {
      NSLog(@"Metal: argument %lu has data type %lu, which argument buffers here do not hold", (unsigned long)d.index,
            (unsigned long)d.dataType);
      [e release];
      return nil;
    }
    if (kind == IndiumPD::ArgumentKind::constant && d.constantBlockAlignment > align) align = d.constantBlockAlignment;
    at = (at + align - 1) / align * align;
    e->_arguments.push_back({ kind, d.index, at, size, d.arrayLength });
    at += size * (d.arrayLength ? d.arrayLength : 1);
    most = MAX(most, align);
  }
  if (e->_arguments.empty()) {
    [e release];
    return nil;
  }
  e.device = self, e.alignment = most;
  e.encodedLength = (at + most - 1) / most * most;
  return e;
}
@end

@implementation MTLFunctionInternal (PDArguments)
- (id<MTLArgumentEncoder>)newArgumentEncoderWithBufferIndex:(NSUInteger)bufferIndex {
  size_t size = 0, align = 0;
  auto members = IndiumPD::argumentMembers(self.function, bufferIndex, size, align);
  bool resources = false;

  for (auto &m : members)
    resources |= m.kind != IndiumPD::ArgumentKind::constant;
  if (!resources) {
    NSLog(@"Metal: %@ has no argument buffer at index %lu", self.name, (unsigned long)bufferIndex);
    return nil;
  }
  PDArgumentEncoder *e = [[PDArgumentEncoder alloc] init];
  for (auto &m : members)
    e->_arguments.push_back({ m.kind, m.index, m.offset, m.size, m.count });
  e.device = self.device, e.encodedLength = size, e.alignment = align;
  return e;
}
// reflection describes the argument to tools, PD has none to give
- (id<MTLArgumentEncoder>)newArgumentEncoderWithBufferIndex:(NSUInteger)bufferIndex reflection:(id *)reflection {
  if (reflection) *reflection = nil;
  return [self newArgumentEncoderWithBufferIndex:bufferIndex];
}
@end

// queue, log state and indirect command buffer descriptors: plain property holders, the device ignores log states
@interface MTLCommandQueueDescriptor : NSObject <NSCopying>
@property(nonatomic) NSUInteger maxCommandBufferCount;
@property(nonatomic, retain) id logState;
@end

@implementation MTLCommandQueueDescriptor
- (instancetype)init {
  if ((self = [super init]))
    _maxCommandBufferCount = 64;
  return self;
}
- (void)dealloc {
  [_logState release];
  [super dealloc];
}
- (id)copyWithZone:(NSZone *)zone {
  MTLCommandQueueDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.maxCommandBufferCount = _maxCommandBufferCount, c.logState = _logState;
  return c;
}
@end

@interface MTLLogStateDescriptor : NSObject <NSCopying>
@property(nonatomic) NSInteger level;
@property(nonatomic) NSInteger bufferSize;
@end

@implementation MTLLogStateDescriptor
- (id)copyWithZone:(NSZone *)zone {
  MTLLogStateDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.level = _level, c.bufferSize = _bufferSize;
  return c;
}
@end

@interface MTLIndirectCommandBufferDescriptor : NSObject <NSCopying>
@property(nonatomic) NSUInteger commandTypes;
@property(nonatomic) BOOL inheritPipelineState;
@property(nonatomic) BOOL inheritBuffers;
@property(nonatomic) NSUInteger maxVertexBufferBindCount;
@property(nonatomic) NSUInteger maxFragmentBufferBindCount;
@property(nonatomic) NSUInteger maxKernelBufferBindCount;
@end

@implementation MTLIndirectCommandBufferDescriptor
- (id)copyWithZone:(NSZone *)zone {
  MTLIndirectCommandBufferDescriptor *c = [[[self class] allocWithZone:zone] init];
  c.commandTypes = _commandTypes, c.inheritPipelineState = _inheritPipelineState, c.inheritBuffers = _inheritBuffers;
  c.maxVertexBufferBindCount = _maxVertexBufferBindCount, c.maxFragmentBufferBindCount = _maxFragmentBufferBindCount;
  c.maxKernelBufferBindCount = _maxKernelBufferBindCount;
  return c;
}
@end


// ---- the compile service: a sandboxed process may not run mslc itself, mtlcompilerd does it for it ----
// the messages match mslc/mtlcompilerd.h
#include <mach/mach.h>
#include <servers/bootstrap.h>

namespace {
struct CompilerRequest {
  mach_msg_header_t head;
  mach_msg_body_t body;
  mach_msg_ool_descriptor_t payload;
  uint32_t sourceLength;
  uint32_t macrosLength;
};
struct CompilerReply {
  mach_msg_header_t head;
  mach_msg_body_t body;
  mach_msg_ool_descriptor_t data;
  kern_return_t result;
  mach_msg_trailer_t trailer;
};
}

// libxpc's lookup of a service by its XPC name, the flag marks the lookup for the sandbox's xpc-service-name filters
extern "C" kern_return_t bootstrap_look_up2(mach_port_t bp, const char *name, mach_port_t *sp, pid_t target_pid, uint64_t flags);
#define PD_BOOTSTRAP_XPC_SERVICE (1 << 8)

// the metallib for the source from mtlcompilerd, or its messages in log. reachable says whether the service answered
// at all, so a caller without it can compile for itself
NSData *PDMetalCompileViaService(NSString *source, NSDictionary *macros, NSString **log, BOOL *reachable) {
  mach_port_t service = MACH_PORT_NULL, reply = MACH_PORT_NULL;
  NSMutableString *defines = [NSMutableString string];

  *reachable = NO;
  *log = nil;
  // an XPC service lookup, which a sandbox profile grants with xpc-service-name
  if (bootstrap_look_up2(bootstrap_port, "com.apple.MTLCompilerService", &service, 0, PD_BOOTSTRAP_XPC_SERVICE) != KERN_SUCCESS)
    return nil;
  *reachable = YES;
  for (NSString *name in [[macros allKeys] sortedArrayUsingSelector:@selector(compare:)]) {
    id value = macros[name];
    NSString *text = [value isKindOfClass:[NSString class]] ? value : [value respondsToSelector:@selector(stringValue)] ? [value stringValue] : [value description];
    [defines appendFormat:@"#define %@ %@\n", name, text];
  }
  NSData *src = [(source ?: @"") dataUsingEncoding:NSUTF8StringEncoding];
  NSData *mac = [defines dataUsingEncoding:NSUTF8StringEncoding];
  vm_size_t size = src.length + mac.length;
  vm_address_t buffer = 0;

  if (!size || vm_allocate(mach_task_self(), &buffer, size, VM_FLAGS_ANYWHERE) != KERN_SUCCESS || mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &reply) != KERN_SUCCESS) {
    *log = @"mtlcompilerd: out of ports or memory";
    mach_port_deallocate(mach_task_self(), service);
    return nil;
  }
  // a source the service failed on before in this process fails again without another request
  static NSMutableDictionary *failures;
  NSMutableData *request = [NSMutableData dataWithData:src];
  [request appendData:mac];
  @synchronized([NSData class]) {
    if (NSString *known = failures[request]) {
      *log = known;
      vm_deallocate(mach_task_self(), buffer, size);
      mach_port_mod_refs(mach_task_self(), reply, MACH_PORT_RIGHT_RECEIVE, -1);
      mach_port_deallocate(mach_task_self(), service);
      return nil;
    }
  }
  memcpy((void *)buffer, src.bytes, src.length);
  memcpy((char *)buffer + src.length, mac.bytes, mac.length);

  union {
    CompilerRequest request;
    CompilerReply reply;
    uint8_t space[256];
  } m;
  memset(&m, 0, sizeof(m));
  m.request.head.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE) | MACH_MSGH_BITS_COMPLEX;
  m.request.head.msgh_size = sizeof(CompilerRequest);
  m.request.head.msgh_remote_port = service;
  m.request.head.msgh_local_port = reply;
  m.request.head.msgh_id = 0x4d544301;
  m.request.body.msgh_descriptor_count = 1;
  m.request.payload.address = (void *)buffer;
  m.request.payload.size = (mach_msg_size_t)size;
  m.request.payload.deallocate = TRUE;
  m.request.payload.copy = MACH_MSG_VIRTUAL_COPY;
  m.request.payload.type = MACH_MSG_OOL_DESCRIPTOR;
  m.request.sourceLength = (uint32_t)src.length;
  m.request.macrosLength = (uint32_t)mac.length;

  NSData *result = nil;
  kern_return_t kr = mach_msg(&m.request.head, MACH_SEND_MSG | MACH_RCV_MSG, sizeof(CompilerRequest), sizeof(m), reply, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
  if (kr != KERN_SUCCESS) {
    *log = [NSString stringWithFormat:@"mtlcompilerd: mach_msg failed (%x)", kr];
  } else if (m.reply.head.msgh_id != 0x4d544301 + 100 || m.reply.body.msgh_descriptor_count != 1) {
    *log = @"mtlcompilerd: unexpected reply";
  } else {
    NSData *data = m.reply.data.address ? [NSData dataWithBytes:m.reply.data.address length:m.reply.data.size] : [NSData data];
    if (m.reply.data.address)
      vm_deallocate(mach_task_self(), (vm_address_t)m.reply.data.address, m.reply.data.size);
    if (m.reply.result == KERN_SUCCESS)
      result = data;
    else {
      *log = [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] autorelease] ?: @"mtlcompilerd: compile failed";
      @synchronized([NSData class]) {
        if (!failures)
          failures = [[NSMutableDictionary alloc] init];
        failures[request] = *log;
      }
    }
  }
  mach_port_mod_refs(mach_task_self(), reply, MACH_PORT_RIGHT_RECEIVE, -1);
  mach_port_deallocate(mach_task_self(), service);
  return result;
}
