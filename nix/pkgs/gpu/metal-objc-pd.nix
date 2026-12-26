{ stdenv
, lib
, fetchFromGitHub
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, libcxxDylib
, libcxxabiDylib
, llvm
, iokit
, corefoundation
, libobjc
, foundation
, vulkanLoader
, vulkanHeaders
, glfw
, metalPd
, spirvCross
  # the MTKView is an NSView: in an AppKit window it presents into a Wayland subsurface from WindowServer
, appkit
, quartzcore
, coregraphics
, coretext
, onyx2d
, applicationservices
, coreservices
, windowserver
, openglFramework
, mesa
  # ModelIO, which MTKMesh and the MDLTexture loader sit on
, appFrameworks
, mslc
, targetTriple ? "x86_64-apple-darwin20.4"
}:

# metal for Objective-C on PureDarwin: Darling's Metal.framework (darling-metal, MPL-2.0 per file, patched by darling-metal-pd.patch) over indium-pd, our MetalKit (CAMetalLayer + MTKView on GLFW windows, X11 or Wayland, or an AppKit window's Wayland subsurface),
# Apple's AAPLRenderer triangle sample (MIT) as Triangle.app (GLFW, metal-objc-triangle) and TriangleAppKit.app (AppKit, metal-appkit-triangle), and a metal-cpp (Apache-2.0, header-only) sample (metal-cpp-triangle)
let
  sdk = "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk";
  darlingMetal = fetchFromGitHub {
    owner = "darlinghq";
    repo = "darling-metal";
    rev = "ae20248dc144beab899e38752f5a530f28a0ea56";
    hash = "sha256-YyHGLJ/SBFN43UC6aNLfELlAOU0cVTflvTBr1y09JlM=";
  };
  indium = fetchFromGitHub {
    owner = "darlinghq";
    repo = "indium";
    rev = "8423a7d2f053167030d2bc4a227f96243c740667";
    hash = "sha256-yrGSbR7ZllQnHMN98YMkcn+IF2oOPvuDqP3cIU7BYVg=";
  };
  metalCpp = fetchFromGitHub {
    owner = "apple";
    repo = "metal-cpp";
    rev = "27c4382b7151d55a51692cdcb27aaa98752240de";
    hash = "sha256-DI/SLzv1Zm+X6wfzOCrIEIs24CNCVtHftLDNYEDo/bk=";
  };
  fw = "/System/Library/Frameworks";
  # Metal.framework and the headers alone, with no AppKit or ModelIO binary on its inputs, for the packages that
  # build on Metal but not MetalKit: a change to AppKit then rebuilds only MetalKit and the samples here
  build = withAppKit: stdenv.mkDerivation {
  pname = if withAppKit then "puredarwin-metal-objc" else "puredarwin-metal-objc-core";
  version = "0.1";

  src = lib.fileset.toSource {
    root = ../../../src/Tools/pdmtl;
    fileset = lib.fileset.unions [
      ../../../src/Tools/pdmtl/objc
      ../../../src/Tools/pdmtl/indium-pd/include
    ];
  };

  postUnpack = ''
    cp ${../../../src/Tools/mslc/mtlcompilerd.h} "$sourceRoot/objc/shim/mtlcompilerd.h"
    cp -r ${darlingMetal} $sourceRoot/darling-metal
    chmod -R u+w $sourceRoot/darling-metal
    (cd $sourceRoot/darling-metal && patch -p1 < ${./darling-metal-pd.patch}) && (cd $sourceRoot/darling-metal && patch -p1 < ${./darling-metal-function-name.patch})
  '';

  buildPhase = ''
    runHook preBuild
    CC=${darwinCrossToolchain}/bin/${targetTriple}-clang
    CXX=${darwinCrossToolchain}/bin/${targetTriple}-clang++
    O=objc D=darling-metal
    BASE="-isysroot ${sdk} -mmacosx-version-min=26.5 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector \
      -I${libSystem}/usr/include -I${corefoundation}/include -I${libobjc}/usr/include -I${foundation}/usr/include"
    ${lib.optionalString withAppKit ''
    APPKIT="-I${onyx2d}/usr/include -I${coretext}/usr/include -I${quartzcore}/usr/include \
      -I${applicationservices}/usr/include -I${coregraphics}/usr/include -I${coreservices}/usr/include \
      -I${windowserver}/usr/include -I${mesa}/usr/include \
      -F${appkit}/System/Library/Frameworks -F${openglFramework}/System/Library/Frameworks \
      -F${appFrameworks}/System/Library/Frameworks"
    APPKITLIBS="-L${appkit}/usr/lib -L${onyx2d}/usr/lib -L${coretext}/usr/lib -L${quartzcore}/usr/lib \
      -L${coregraphics}/usr/lib -L${windowserver}/usr/lib \
      -lAppKit -lQuartzCore -lCoreText -lCoreGraphics -lOnyx2D -lWindowServer"
    ''}
    OBJC="$BASE -fblocks -fobjc-exceptions -O1 -g -DDARLING_METAL_ENABLED=1 -w -include $O/shim/pdmetal-shim.h \
      -I$O/include -I$O/shim -I$D/include -I$D/private-include -I${indium}/include -Iindium-pd/include \
      -I${vulkanHeaders}/include -I${glfw}/include"
    OBJCXX="$OBJC -nostdinc++ -I${libcxxDylib}/usr/include/c++/v1 -std=gnu++17"
    LINK="-fuse-ld=${nativeLd}/bin/ld -nostdlib -isysroot ${sdk} -mmacosx-version-min=26.5 \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -L${libSystem}/usr/lib -L${libcxxDylib}/usr/lib -L${libcxxabiDylib}/usr/lib -L${llvm}/usr/lib \
      -L${vulkanLoader}/usr/lib -F${iokit}/System/Library/Frameworks -L${corefoundation}/usr/lib -L${libobjc}/usr/lib \
      -L${foundation}/usr/lib -L${glfw}/usr/lib -L${mesa}/usr/lib -L${spirvCross}/usr/lib"

    ${lib.optionalString (!withAppKit) ''
    objs=""
    for f in $D/src/Metal/*.mm; do
      o=dm_$(basename ''${f%.mm}).o
      $CXX $OBJCXX -c $f -o $o &
      objs="$objs $o"
    done
    $CXX $OBJCXX -c $O/MetalExtras.mm -o pd_MetalExtras.o &
    objs="$objs pd_MetalExtras.o"
    wait
    for o in $objs; do [ -f $o ] || { echo "compile failed: $o"; exit 1; }; done

    # indium-pd first: its C++ statics have to exist before Metal.mm's constructor runs Indium::init
    $CXX $LINK -dynamiclib -compatibility_version 1 -current_version 1 -install_name ${fw}/Metal.framework/Versions/A/Metal \
      -Wl,-force_load,${metalPd}/lib/libmetal-pd.a $objs \
      -lspirv-cross-c-shared -lglfw -lLLVMDrivers -lvulkan -framework IOKit -lFoundation -lCoreFoundation -lobjc -lc++ -lc++abi -lSystem -o Metal
    ''}
    ${lib.optionalString withAppKit ''
    # the Metal that core built, linked by MetalKit and the samples
    cp ${core}${fw}/Metal.framework/Versions/A/Metal Metal

    $CXX $OBJCXX $APPKIT -c $O/PDMetalKit.mm -o PDMetalKit.o
    # the MTKTextureLoader takes images through CoreGraphics' CGImageSource (Onyx2D) and reads KTX directly
    $CXX $OBJCXX $APPKIT -c $O/MTKTextureLoader.mm -o MTKTextureLoader.o
    $CXX $OBJCXX $APPKIT -c $O/MTKModel.mm -o MTKModel.o
    $CXX $LINK $APPKITLIBS -dynamiclib -compatibility_version 1 -current_version 1 -install_name ${fw}/MetalKit.framework/Versions/A/MetalKit PDMetalKit.o MTKTextureLoader.o \
      MTKModel.o Metal -F${appFrameworks}/System/Library/Frameworks -framework ModelIO \
      -lglfw -lFoundation -lCoreFoundation -lobjc -lc++ -lc++abi -lSystem -o MetalKit

    R=$D/examples/triangle/Renderer
    ${mslc}/bin/mslc $R/AAPLShaders.metal -o triangle-default.metallib
    $CC $OBJC $APPKIT -I$R -c $R/AAPLRenderer.m -o AAPLRenderer.o
    $CC $OBJC $APPKIT -I$R -c $O/samples/triangle/main.m -o triangle-main.o
    $CC $LINK $APPKITLIBS triangle-main.o AAPLRenderer.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o triangle
    # the same renderer in an AppKit window: NSApplication, an NSWindow and MTKView as its content view
    $CC $OBJC $APPKIT -I$R -c $O/samples/triangle/main-appkit.m -o appkit-main.o
    $CC $LINK $APPKITLIBS appkit-main.o AAPLRenderer.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o triangle-appkit
    # and Darling's own sample main (ISC), unchanged: the modern AppKit spellings it uses
    $CC $OBJC $APPKIT -I$D/examples/triangle -c $D/examples/triangle/main.m -o darling-main.o
    $CC $LINK $APPKITLIBS darling-main.o AAPLRenderer.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem \
      -o triangle-darling
    # textures, samplers and depth: a textured cube on Indium's texturing shaders (Apple sample code, MIT)
    $CC $OBJC $APPKIT -c $O/samples/texcube/main.m -o texcube.o
    $CC $LINK $APPKITLIBS texcube.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o texcube
    # Metal textures over IOSurfaces shared between processes, and offscreen CAMetalLayer drawables
    $CC $OBJC $APPKIT -c $O/samples/iosurface/main.m -o metal-iosurface.o
    $CC $LINK $APPKITLIBS metal-iosurface.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o metal-iosurface-test
    # a drawable is shown after the work that draws it, however the app presents it
    $CC $OBJC $APPKIT -c $O/samples/present/main.m -o metal-present.o
    $CC $LINK $APPKITLIBS metal-present.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o metal-present-test
    # sample counts the CPU, a blit and a kernel read back
    $CC $OBJC $APPKIT -c $O/samples/visibility/main.m -o metal-visibility.o
    $CC $LINK $APPKITLIBS metal-visibility.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o metal-visibility-test
    # pipelines without a fragment function, depth compare sampling, clip distances
    $CC $OBJC $APPKIT -c $O/samples/depth/main.m -o metal-depth.o
    $CC $LINK $APPKITLIBS metal-depth.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o metal-depth-test
    # uploads beyond the map budget
    $CC $OBJC $APPKIT -c $O/samples/upload/main.m -o metal-upload.o
    $CC $LINK $APPKITLIBS metal-upload.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o metal-upload-test
    # the run-time compiler, a case for each kind of source that failed before
    $CC $OBJC $APPKIT -c $O/samples/mslc/main.m -o metal-mslc.o
    $CC $LINK $APPKITLIBS metal-mslc.o MetalKit Metal -lFoundation -lCoreFoundation -lobjc -lSystem -o metal-mslc-test

    # metal-cpp: PD CF's CF_ENUM spelling trips C++'s elaborated-enum check, and its weak_import constants
    # that PD's Metal and Foundation lack are left to dynamic lookup (metal-cpp checks their addresses)
    $CXX $BASE -nostdinc++ -I${libcxxDylib}/usr/include/c++/v1 -std=gnu++17 -O1 -g -Wno-elaborated-enum-base \
      -I$O/shim-cpp -I${metalCpp} -I${glfw}/include -c $O/samples/mtlcpp/main.cpp -o mtlcpp.o
    $CXX $LINK mtlcpp.o MetalKit Metal -Wl,-undefined,dynamic_lookup -lglfw -lFoundation -lCoreFoundation -lobjc \
      -lc++ -lc++abi -lSystem -o metal-cpp-triangle
    ''}
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    ${lib.optionalString withAppKit ''
      cp -a ${core}/. $out/
      chmod -R u+w $out
    ''}
    for f in ${if withAppKit then "MetalKit" else "Metal"}; do
      d=$out${fw}/$f.framework
      install -Dm755 $f $d/Versions/A/$f
      ln -s A $d/Versions/Current
      ln -s Versions/Current/$f $d/$f
    done
    ${lib.optionalString (!withAppKit) ''
    mkdir -p $out${fw}/Metal.framework/Versions/A/Headers
    cp darling-metal/include/Metal/*.h $out${fw}/Metal.framework/Versions/A/Headers/
    # expose IOKit/IOSurface and PureDarwin MetalExtras declarations in public Metal headers
    cat > $out${fw}/Metal.framework/Versions/A/Headers/MTLPDTypes.h <<'MTLTYPES'
#ifndef _METAL_PD_TYPES_H_
#define _METAL_PD_TYPES_H_

#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOSurface/IOSurfaceRef.h>
#import <Metal/MTLDefines.h>

@protocol MTLDevice;
@protocol MTLCommandQueue;
@protocol MTLCaptureScope;
@protocol MTLBuffer;
@protocol MTLTexture;
@protocol MTLSamplerState;
@protocol MTLRenderPipelineState;

typedef NS_ENUM(NSUInteger, MTLCommandBufferError) {
    MTLCommandBufferErrorNone = 0,
    MTLCommandBufferErrorInternal = 1,
    MTLCommandBufferErrorTimeout = 2,
    MTLCommandBufferErrorPageFault = 3,
    MTLCommandBufferErrorBlacklisted = 4,
    MTLCommandBufferErrorAccessRevoked = 4,
    MTLCommandBufferErrorNotPermitted = 7,
    MTLCommandBufferErrorOutOfMemory = 8,
    MTLCommandBufferErrorInvalidResource = 9,
    MTLCommandBufferErrorMemoryless = 10,
    MTLCommandBufferErrorDeviceRemoved = 11,
    MTLCommandBufferErrorStackOverflow = 12,
};

typedef NS_OPTIONS(NSUInteger, MTLCommandBufferErrorOption) {
    MTLCommandBufferErrorOptionNone = 0,
    MTLCommandBufferErrorOptionEncoderExecutionStatus = 1 << 0,
};

typedef NS_ENUM(NSUInteger, MTLVisibilityResultMode) {
    MTLVisibilityResultModeDisabled = 0,
    MTLVisibilityResultModeBoolean = 1,
    MTLVisibilityResultModeCounting = 2,
};

typedef NS_OPTIONS(NSUInteger, MTLResourceUsage) {
    MTLResourceUsageRead   = 1 << 0,
    MTLResourceUsageWrite  = 1 << 1,
    MTLResourceUsageSample = 1 << 2,
};

typedef NS_OPTIONS(NSUInteger, MTLRenderStages) {
    MTLRenderStageVertex   = (1UL << 0),
    MTLRenderStageFragment = (1UL << 1),
    MTLRenderStageTile     = (1UL << 2),
    MTLRenderStageObject   = (1UL << 3),
    MTLRenderStageMesh     = (1UL << 4),
};

typedef NS_OPTIONS(NSUInteger, MTLBarrierScope) {
    MTLBarrierScopeBuffers       = 1 << 0,
    MTLBarrierScopeTextures      = 1 << 1,
    MTLBarrierScopeRenderTargets = 1 << 2,
};

typedef NS_ENUM(NSUInteger, MTLReadWriteTextureTier) {
    MTLReadWriteTextureTierNone = 0,
    MTLReadWriteTextureTier1 = 1,
    MTLReadWriteTextureTier2 = 2,
};

typedef void (^MTLNewRenderPipelineStateCompletionHandler)(id<MTLRenderPipelineState> _Nullable renderPipelineState, NSError * _Nullable error);

@interface MTLCommandBufferDescriptor : NSObject <NSCopying>
@property (nonatomic) BOOL retainedReferences;
@property (nonatomic) MTLCommandBufferErrorOption errorOptions;
@end

@protocol MTLEvent <NSObject>
@property (readonly) id<MTLDevice> device;
@property (nullable, copy, atomic) NSString *label;
@end

@class MTLSharedEventHandle;
@protocol MTLSharedEvent;
typedef void (^MTLSharedEventNotificationBlock)(id<MTLSharedEvent> event, uint64_t value);

@interface MTLSharedEventListener : NSObject
- (instancetype)init;
- (instancetype)initWithDispatchQueue:(dispatch_queue_t)dispatchQueue;
@property (readonly) dispatch_queue_t dispatchQueue;
@end

@interface MTLSharedEventHandle : NSObject
@property (nullable, readonly) NSString *label;
@end

@protocol MTLSharedEvent <MTLEvent>
- (void)notifyListener:(MTLSharedEventListener *)listener atValue:(uint64_t)value block:(MTLSharedEventNotificationBlock)block;
- (MTLSharedEventHandle *)newSharedEventHandle;
@property (readwrite) uint64_t signaledValue;
@end

@protocol MTLFence <NSObject>
@property (readonly) id<MTLDevice> device;
@property (nullable, copy, atomic) NSString *label;
@end

// one argument of an argument buffer, for a layout made without a shader function. access is an MTLArgumentAccess and
// textureType an MTLTextureType, a constant takes dataType's size
@interface MTLArgumentDescriptor : NSObject <NSCopying>
+ (MTLArgumentDescriptor *)argumentDescriptor;
@property (nonatomic) NSUInteger dataType;
@property (nonatomic) NSUInteger index;
@property (nonatomic) NSUInteger arrayLength;
@property (nonatomic) NSUInteger access;
@property (nonatomic) NSUInteger textureType;
@property (nonatomic) NSUInteger constantBlockAlignment;
@end

@protocol MTLArgumentEncoder <NSObject>
@property (readonly) id<MTLDevice> device;
@property (nullable, copy, atomic) NSString *label;
@property (readonly) NSUInteger encodedLength;
@property (readonly) NSUInteger alignment;
- (void)setArgumentBuffer:(nullable id<MTLBuffer>)argumentBuffer offset:(NSUInteger)offset;
- (void)setArgumentBuffer:(nullable id<MTLBuffer>)argumentBuffer startOffset:(NSUInteger)startOffset arrayElement:(NSUInteger)arrayElement;
- (void)setBuffer:(nullable id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)setTexture:(nullable id<MTLTexture>)texture atIndex:(NSUInteger)index;
- (void)setSamplerState:(nullable id<MTLSamplerState>)sampler atIndex:(NSUInteger)index;
- (void *)constantDataAtIndex:(NSUInteger)index;
- (void)setBuffers:(const id<MTLBuffer> _Nullable [_Nonnull])buffers offsets:(const NSUInteger [_Nonnull])offsets withRange:(NSRange)range;
- (void)setTextures:(const id<MTLTexture> _Nullable [_Nonnull])textures withRange:(NSRange)range;
- (void)setSamplerStates:(const id<MTLSamplerState> _Nullable [_Nonnull])samplers withRange:(NSRange)range;
- (nullable id<MTLArgumentEncoder>)newArgumentEncoderForBufferAtIndex:(NSUInteger)index;
@end

typedef NS_ENUM(NSInteger, MTLCaptureDestination) {
    MTLCaptureDestinationDeveloperTools = 1,
    MTLCaptureDestinationGPUTraceDocument = 2,
};

@interface MTLCaptureDescriptor : NSObject <NSCopying>
@property (nullable, strong, nonatomic) id captureObject;
@property (assign, nonatomic) MTLCaptureDestination destination;
@property (nullable, copy, nonatomic) NSURL *outputURL;
@end

@interface MTLCaptureManager : NSObject
+ (MTLCaptureManager *)sharedCaptureManager;
- (BOOL)supportsDestination:(MTLCaptureDestination)destination;
- (BOOL)startCaptureWithDescriptor:(MTLCaptureDescriptor *)descriptor error:(NSError **)error;
- (void)stopCapture;
@property (readonly) BOOL isCapturing;
- (id<MTLCaptureScope>)newCaptureScopeWithDevice:(id<MTLDevice>)device;
- (id<MTLCaptureScope>)newCaptureScopeWithCommandQueue:(id<MTLCommandQueue>)commandQueue;
@end


typedef NS_ENUM(NSUInteger, MTLDeviceLocation) {
    MTLDeviceLocationBuiltIn = 0,
    MTLDeviceLocationSlot = 1,
    MTLDeviceLocationExternal = 2,
    MTLDeviceLocationUnspecified = NSUIntegerMax,
};

typedef struct {
    uint16_t edgeTessellationFactor[4];
    uint16_t insideTessellationFactor[2];
} MTLQuadTessellationFactorsHalf;

typedef struct {
    uint16_t edgeTessellationFactor[3];
    uint16_t insideTessellationFactor;
} MTLTriangleTessellationFactorsHalf;

typedef NS_ENUM(NSUInteger, MTLStepFunction) {
    MTLStepFunctionConstant = 0,
    MTLStepFunctionPerVertex = 1,
    MTLStepFunctionPerInstance = 2,
    MTLStepFunctionPerPatch = 3,
    MTLStepFunctionPerPatchControlPoint = 4,
    MTLStepFunctionThreadPositionInGridX = 5,
    MTLStepFunctionThreadPositionInGridY = 6,
    MTLStepFunctionThreadPositionInGridXIndexed = 7,
    MTLStepFunctionThreadPositionInGridYIndexed = 8,
};

typedef NS_ENUM(NSUInteger, MTLAttributeFormat) {
    MTLAttributeFormatInvalid = 0,
    MTLAttributeFormatUChar2 = 1,
    MTLAttributeFormatUChar3 = 2,
    MTLAttributeFormatUChar4 = 3,
    MTLAttributeFormatChar2 = 4,
    MTLAttributeFormatChar3 = 5,
    MTLAttributeFormatChar4 = 6,
    MTLAttributeFormatUChar2Normalized = 7,
    MTLAttributeFormatUChar3Normalized = 8,
    MTLAttributeFormatUChar4Normalized = 9,
    MTLAttributeFormatChar2Normalized = 10,
    MTLAttributeFormatChar3Normalized = 11,
    MTLAttributeFormatChar4Normalized = 12,
    MTLAttributeFormatUShort2 = 13,
    MTLAttributeFormatUShort3 = 14,
    MTLAttributeFormatUShort4 = 15,
    MTLAttributeFormatShort2 = 16,
    MTLAttributeFormatShort3 = 17,
    MTLAttributeFormatShort4 = 18,
    MTLAttributeFormatUShort2Normalized = 19,
    MTLAttributeFormatUShort3Normalized = 20,
    MTLAttributeFormatUShort4Normalized = 21,
    MTLAttributeFormatShort2Normalized = 22,
    MTLAttributeFormatShort3Normalized = 23,
    MTLAttributeFormatShort4Normalized = 24,
    MTLAttributeFormatHalf2 = 25,
    MTLAttributeFormatHalf3 = 26,
    MTLAttributeFormatHalf4 = 27,
    MTLAttributeFormatFloat = 28,
    MTLAttributeFormatFloat2 = 29,
    MTLAttributeFormatFloat3 = 30,
    MTLAttributeFormatFloat4 = 31,
    MTLAttributeFormatInt = 32,
    MTLAttributeFormatInt2 = 33,
    MTLAttributeFormatInt3 = 34,
    MTLAttributeFormatInt4 = 35,
    MTLAttributeFormatUInt = 36,
    MTLAttributeFormatUInt2 = 37,
    MTLAttributeFormatUInt3 = 38,
    MTLAttributeFormatUInt4 = 39,
    MTLAttributeFormatInt1010102Normalized = 40,
    MTLAttributeFormatUInt1010102Normalized = 41,
    MTLAttributeFormatUChar4Normalized_BGRA = 42,
    MTLAttributeFormatUChar = 45,
    MTLAttributeFormatChar = 46,
    MTLAttributeFormatUCharNormalized = 47,
    MTLAttributeFormatCharNormalized = 48,
    MTLAttributeFormatUShort = 49,
    MTLAttributeFormatShort = 50,
    MTLAttributeFormatUShortNormalized = 51,
    MTLAttributeFormatShortNormalized = 52,
    MTLAttributeFormatHalf = 53,
};

@interface MTLBufferLayoutDescriptor : NSObject <NSCopying>
@property (nonatomic) NSUInteger stride;
@property (nonatomic) MTLStepFunction stepFunction;
@property (nonatomic) NSUInteger stepRate;
@end

@interface MTLBufferLayoutDescriptorArray : NSObject
- (MTLBufferLayoutDescriptor *)objectAtIndexedSubscript:(NSUInteger)index;
- (void)setObject:(nullable MTLBufferLayoutDescriptor *)bufferDesc atIndexedSubscript:(NSUInteger)index;
@end

@interface MTLAttributeDescriptor : NSObject <NSCopying>
@property (nonatomic) MTLAttributeFormat format;
@property (nonatomic) NSUInteger offset;
@property (nonatomic) NSUInteger bufferIndex;
@end

@interface MTLAttributeDescriptorArray : NSObject
- (MTLAttributeDescriptor *)objectAtIndexedSubscript:(NSUInteger)index;
- (void)setObject:(nullable MTLAttributeDescriptor *)attributeDesc atIndexedSubscript:(NSUInteger)index;
@end

@interface MTLStageInputOutputDescriptor : NSObject <NSCopying>
+ (MTLStageInputOutputDescriptor *)stageInputOutputDescriptor;
@property (readonly) MTLBufferLayoutDescriptorArray *layouts;
@property (readonly) MTLAttributeDescriptorArray *attributes;
@property (nonatomic) NSUInteger indexType;
@property (nonatomic) NSUInteger indexBufferIndex;
- (void)reset;
@end

@protocol MTLCommandQueue;
@protocol MTLCaptureScope <NSObject>
- (void)beginScope;
- (void)endScope;
@property (nullable, copy, atomic) NSString *label;
@property (readonly, nonatomic) id<MTLDevice> device;
@property (nullable, readonly, nonatomic) id<MTLCommandQueue> commandQueue;
@end

@interface MTLBinaryArchiveDescriptor : NSObject <NSCopying>
@property (nullable, copy, nonatomic) NSURL *url;
@end

@protocol MTLBinaryArchive <NSObject>
@property (nullable, copy, atomic) NSString *label;
@property (readonly) id<MTLDevice> device;
- (BOOL)addComputePipelineFunctionsWithDescriptor:(id)descriptor error:(NSError **)error;
- (BOOL)addRenderPipelineFunctionsWithDescriptor:(id)descriptor error:(NSError **)error;
- (BOOL)serializeToURL:(NSURL *)url error:(NSError **)error;
@end


#import <Metal/MTLTypes.h>
@protocol MTLRasterizationRateMap <NSObject>
@property (readonly) id<MTLDevice> device;
@property (nullable, readonly) NSString *label;
@property (readonly) MTLSize screenSize;
@property (readonly) MTLSize physicalGranularity;
@property (readonly) NSUInteger layerCount;
@end

#endif
MTLTYPES
    sed -i 's|#import <Metal/MTLBlitCommandEncoder.h>|#import <Metal/MTLPDTypes.h>\n#import <Metal/MTLBlitCommandEncoder.h>|' $out${fw}/Metal.framework/Versions/A/Headers/Metal.h
    sed -i 's|#import <Metal/MTLDefines.h>|#import <Metal/MTLDefines.h>\n#import <Metal/MTLPDTypes.h>|' $out${fw}/Metal.framework/Versions/A/Headers/MTLDevice.h
    sed -i 's|#import <Metal/MTLDefines.h>|#import <Metal/MTLDefines.h>\n#import <Metal/MTLPDTypes.h>|' $out${fw}/Metal.framework/Versions/A/Headers/MTLCommandBuffer.h
    sed -i 's|#import <Metal/MTLDefines.h>|#import <Metal/MTLDefines.h>\n#import <Metal/MTLPDTypes.h>|' $out${fw}/Metal.framework/Versions/A/Headers/MTLCommandQueue.h
    sed -i 's|// TODO: other methods and properties|@property (readonly, getter=isLowPower) BOOL lowPower;\n@property (readonly, getter=isHeadless) BOOL headless;\n@property (readonly, getter=isRemovable) BOOL removable;\n@property (readonly) BOOL hasUnifiedMemory;\n@property (readonly) uint64_t registryID;\n@property (readonly) NSUInteger maxBufferLength;\n@property (readonly) MTLDeviceLocation location;\n- (nullable id<MTLBinaryArchive>)newBinaryArchiveWithDescriptor:(MTLBinaryArchiveDescriptor *)descriptor error:(NSError **)error;\n@property (readonly) MTLReadWriteTextureTier readWriteTextureSupport;\n@property (readonly, getter=isDepth24Stencil8PixelFormatSupported) BOOL depth24Stencil8PixelFormatSupported;\n- (BOOL)supportsTextureSampleCount:(NSUInteger)sampleCount;\n- (NSUInteger)minimumLinearTextureAlignmentForPixelFormat:(MTLPixelFormat)format;\n- (nullable id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)descriptor iosurface:(struct __IOSurface *)iosurface plane:(NSUInteger)plane;\n- (nullable id<MTLArgumentEncoder>)newArgumentEncoderWithArguments:(NSArray<MTLArgumentDescriptor *> *)arguments;\n- (nullable id<MTLEvent>)newEvent;\n- (nullable id<MTLSharedEvent>)newSharedEvent;\n- (void)newRenderPipelineStateWithDescriptor:(MTLRenderPipelineDescriptor *)descriptor completionHandler:(MTLNewRenderPipelineStateCompletionHandler)completionHandler;|' $out${fw}/Metal.framework/Versions/A/Headers/MTLDevice.h
    sed -i 's|@end|@property (readonly, nullable) struct __IOSurface *iosurface;\n@property (readonly) NSUInteger iosurfacePlane;\n@property (readonly, nullable) id<MTLTexture> parentTexture;\n@property (readonly) NSUInteger parentRelativeLevel;\n@property (readonly) NSUInteger parentRelativeSlice;\n@end|' $out${fw}/Metal.framework/Versions/A/Headers/MTLTexture.h
    sed -i 's|NS_ENUM(NSUInteger, MTLColorWriteMask)|NS_OPTIONS(NSUInteger, MTLColorWriteMask)|' $out${fw}/Metal.framework/Versions/A/Headers/MTLRenderPipeline.h
    sed -i 's|// TODO: other methods|- (void)enqueue; - (void)addScheduledHandler:(void (^)(id<MTLCommandBuffer>))block;\n- (void)pushDebugGroup:(NSString *)string;\n- (void)popDebugGroup;\n- (void)encodeSignalEvent:(id<MTLEvent>)event value:(uint64_t)value;\n- (void)encodeWaitForEvent:(id<MTLEvent>)event value:(uint64_t)value;\n@property (readonly) CFTimeInterval GPUStartTime;\n@property (readonly) CFTimeInterval GPUEndTime;|' $out${fw}/Metal.framework/Versions/A/Headers/MTLCommandBuffer.h
    sed -i -e 's|#import <Metal/MTLDefines.h>|#import <Metal/MTLDefines.h>\n#import <Metal/MTLPDTypes.h>|' -e 's|^- (void)dispatchThreadsPerTile: .*|&\n- (void)setVisibilityResultMode:(MTLVisibilityResultMode)mode offset:(NSUInteger)offset;|' $out${fw}/Metal.framework/Versions/A/Headers/MTLRenderCommandEncoder.h
    sed -i 's|@end|- (void)pushDebugGroup:(NSString *)string;\n- (void)popDebugGroup;\n- (void)insertDebugSignpost:(NSString *)string;\n@end|' $out${fw}/Metal.framework/Versions/A/Headers/MTLCommandEncoder.h
    sed -i 's|@end|- (nullable id<MTLCommandBuffer>)commandBufferWithDescriptor:(MTLCommandBufferDescriptor *)descriptor;\n@end|' $out${fw}/Metal.framework/Versions/A/Headers/MTLCommandQueue.h
    sed -i 's|MTLDataTypeStruct = 1,|MTLDataTypeStruct = 1,\n\tMTLDataTypeTexture = 58,\n\tMTLDataTypeSampler = 59,\n\tMTLDataTypePointer = 60,|' $out${fw}/Metal.framework/Versions/A/Headers/MTLFunctionConstantValues.h
    ln -s Versions/Current/Headers $out${fw}/Metal.framework/Headers
    # the headers apps build against (metal-apple-samples): Metal, MetalKit, simd and ModelIO, CAMetalLayer
    # is QuartzCore's
    I=$out/usr/local/include/pdmetal
    mkdir -p $I/Metal $I/MetalKit $I/simd $I/ModelIO
    cp $out${fw}/Metal.framework/Versions/A/Headers/*.h $I/Metal/
    cp objc/include/MetalKit/*.h $I/MetalKit/
    cp objc/include/simd/simd.h $I/simd/
    cp ${appFrameworks.core or appFrameworks}/System/Library/Frameworks/ModelIO.framework/Versions/A/Headers/ModelIO.h $I/ModelIO/
    ''}
    ${lib.optionalString withAppKit ''
    mkdir -p $out${fw}/MetalKit.framework/Versions/A/Headers
    cp objc/include/MetalKit/*.h $out${fw}/MetalKit.framework/Versions/A/Headers/
    ln -s Versions/Current/Headers $out${fw}/MetalKit.framework/Headers

    A=$out/usr/local/share/metal-pd/Triangle.app/Contents
    install -Dm755 triangle $A/MacOS/triangle
    install -Dm644 triangle-default.metallib $A/Resources/default.metallib
    install -Dm755 metal-cpp-triangle $out/usr/local/libexec/metal-pd/metal-cpp-triangle
    B=$out/usr/local/share/metal-pd/TriangleAppKit.app/Contents
    install -Dm755 triangle-appkit $B/MacOS/triangle-appkit
    install -Dm755 triangle-darling $B/MacOS/triangle-darling
    C=$out/usr/local/share/metal-pd/TexCube.app/Contents
    install -Dm755 texcube $C/MacOS/texcube
    install -Dm644 ${indium}/test/texturing/shaders.metallib $C/Resources/default.metallib
    install -Dm644 triangle-default.metallib $B/Resources/default.metallib
    mkdir -p $out/usr/local/bin
    install -Dm755 metal-iosurface-test $out/usr/local/bin/metal-iosurface-test
    install -Dm755 metal-present-test $out/usr/local/bin/metal-present-test
    install -Dm755 metal-visibility-test $out/usr/local/bin/metal-visibility-test
    install -Dm755 metal-depth-test $out/usr/local/bin/metal-depth-test
    install -Dm755 metal-upload-test $out/usr/local/bin/metal-upload-test
    install -Dm755 metal-mslc-test $out/usr/local/bin/metal-mslc-test
    cat > $out/usr/local/bin/metal-objc-triangle <<'EOF'
    #!/bin/sh
    # apple's AAPLRenderer triangle through PD's ObjC Metal, on the GPU there is (airjitd picks the Vulkan driver), Wayland when WAYLAND_DISPLAY is set
    if [ -n "$WAYLAND_DISPLAY" ]; then
      export XDG_SESSION_TYPE=wayland
    else
      : ''${DISPLAY:=:0}
      export DISPLAY XDG_SESSION_TYPE=x11
    fi
    export AIRJITD_VULKAN=1
    if [ "$1" = --opengl ]; then
      export AIRJITD_OPENGL=1
      unset AIRJITD_VULKAN
      shift
    fi
    export AIRJITD_CACHE=''${AIRJITD_CACHE:-/var/tmp/metal-pd-cache}
    mkdir -p "$AIRJITD_CACHE"
    exec /usr/local/share/metal-pd/Triangle.app/Contents/MacOS/triangle "$@"
    EOF
    chmod +x $out/usr/local/bin/metal-objc-triangle
    sed 's|exec .*|exec /usr/local/libexec/metal-pd/metal-cpp-triangle "$@"|; s|# Apple.s AAPLRenderer triangle through PD.s ObjC Metal|# a metal-cpp triangle over PD'"'"'s ObjC Metal|' \
      $out/usr/local/bin/metal-objc-triangle > $out/usr/local/bin/metal-cpp-triangle
    chmod +x $out/usr/local/bin/metal-cpp-triangle
    sed 's|exec .*|exec /usr/local/share/metal-pd/TriangleAppKit.app/Contents/MacOS/triangle-appkit "$@"|; s|# Apple.s AAPLRenderer triangle through PD.s ObjC Metal|# the AAPLRenderer triangle in an AppKit window (MTKView on a Wayland subsurface)|' \
      $out/usr/local/bin/metal-objc-triangle > $out/usr/local/bin/metal-appkit-triangle
    chmod +x $out/usr/local/bin/metal-appkit-triangle
    sed 's|triangle-appkit "|triangle-darling "|' $out/usr/local/bin/metal-appkit-triangle > $out/usr/local/bin/metal-darling-triangle
    chmod +x $out/usr/local/bin/metal-darling-triangle
    sed 's|exec .*|exec /usr/local/share/metal-pd/TexCube.app/Contents/MacOS/texcube "$@"|' $out/usr/local/bin/metal-appkit-triangle \
      > $out/usr/local/bin/metal-texcube
    chmod +x $out/usr/local/bin/metal-texcube
    ''}
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Objective-C Metal on PureDarwin: darling-metal over indium-pd, MetalKit on GLFW, AAPLRenderer sample";
    license = with licenses; [ mpl20 mit bsd0 asl20 ];
    platforms = platforms.unix;
  };
  passthru = lib.optionalAttrs withAppKit { inherit core; appkitFrameworks = [ "MetalKit" ]; };
  };
  core = build false;
in
build true
