// Native Metal backend (Apple platforms only, v0.8).
// This is real Metal, not a translation layer. Slices: MTLDevice probe,
// then the first drawn frame — offscreen clear + triangle with pixel
// readback, so CI proves pixels rather than only compilation.
// CAMetalLayer presentation to a real window is a later slice; nothing
// here claims a frame has been shown on screen.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "roe_metal.h"

namespace roe {

MetalDeviceInfo ProbeMetalDevice() {
    MetalDeviceInfo info{};
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil) {
            return info;  // e.g. a VM without a Metal-capable GPU
        }
        info.available = true;
        const char* name = [[device name] UTF8String];
        info.name = name != nullptr ? name : "";
        info.unified_memory = [device hasUnifiedMemory];
        info.max_buffer_length =
            static_cast<std::uint64_t>([device maxBufferLength]);
    }
    return info;
}

namespace {

std::string ErrorText(NSError* error, const char* fallback) {
    if (error != nil) {
        const char* text = [[error localizedDescription] UTF8String];
        if (text != nullptr && text[0] != '\0') return text;
    }
    return fallback;
}

} // namespace

MetalFrame RenderMetalFirstFrame(std::uint32_t width, std::uint32_t height,
                                 MetalColor clear, MetalColor triangle) {
    MetalFrame frame{};
    frame.width = width;
    frame.height = height;
    if (!IsValidMetalFrameRequest(width, height, clear, triangle)) {
        frame.error = "invalid Metal frame request";
        return frame;
    }

    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil) {
            frame.error = "no Metal device on this machine";
            return frame;
        }
        id<MTLCommandQueue> queue = [device newCommandQueue];
        if (queue == nil) {
            frame.error = "could not create a Metal command queue";
            return frame;
        }

        // One centered triangle; color arrives as fragment bytes so the
        // caller, not the shader, decides what the frame looks like.
        static const char* kShaderSource = R"MSL(
#include <metal_stdlib>
using namespace metal;
vertex float4 roe_first_frame_vertex(uint vertex_id [[vertex_id]]) {
    const float2 positions[3] = {
        float2(-0.5, -0.5), float2(0.5, -0.5), float2(0.0, 0.5)};
    return float4(positions[vertex_id], 0.0, 1.0);
}
fragment float4 roe_first_frame_fragment(
    constant float4& color [[buffer(0)]]) {
    return color;
}
)MSL";
        NSError* error = nil;
        id<MTLLibrary> library = [device
            newLibraryWithSource:[NSString stringWithUTF8String:kShaderSource]
                         options:nil
                           error:&error];
        if (library == nil) {
            frame.error = ErrorText(error, "Metal shader library failed");
            return frame;
        }
        id<MTLFunction> vertex =
            [library newFunctionWithName:@"roe_first_frame_vertex"];
        id<MTLFunction> fragment =
            [library newFunctionWithName:@"roe_first_frame_fragment"];
        if (vertex == nil || fragment == nil) {
            frame.error = "Metal shader functions not found";
            return frame;
        }

        MTLRenderPipelineDescriptor* pipeline_desc =
            [[MTLRenderPipelineDescriptor alloc] init];
        pipeline_desc.vertexFunction = vertex;
        pipeline_desc.fragmentFunction = fragment;
        pipeline_desc.colorAttachments[0].pixelFormat =
            MTLPixelFormatRGBA8Unorm;
        id<MTLRenderPipelineState> pipeline =
            [device newRenderPipelineStateWithDescriptor:pipeline_desc
                                                   error:&error];
        if (pipeline == nil) {
            frame.error = ErrorText(error, "Metal pipeline creation failed");
            return frame;
        }

        // Private render target (valid on macOS and iOS alike) plus a
        // shared staging texture the CPU can read after a blit copy.
        MTLTextureDescriptor* target_desc = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:width
                                        height:height
                                     mipmapped:NO];
        target_desc.usage = MTLTextureUsageRenderTarget;
        target_desc.storageMode = MTLStorageModePrivate;
        id<MTLTexture> target = [device newTextureWithDescriptor:target_desc];

        MTLTextureDescriptor* staging_desc = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:width
                                        height:height
                                     mipmapped:NO];
        staging_desc.usage = MTLTextureUsageShaderRead;
        staging_desc.storageMode = MTLStorageModeShared;
        id<MTLTexture> staging =
            [device newTextureWithDescriptor:staging_desc];
        if (target == nil || staging == nil) {
            frame.error = "could not create Metal frame textures";
            return frame;
        }

        MTLRenderPassDescriptor* pass =
            [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = target;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        pass.colorAttachments[0].clearColor =
            MTLClearColorMake(clear.r, clear.g, clear.b, clear.a);

        id<MTLCommandBuffer> commands = [queue commandBuffer];
        id<MTLRenderCommandEncoder> encoder =
            [commands renderCommandEncoderWithDescriptor:pass];
        if (commands == nil || encoder == nil) {
            frame.error = "could not create Metal command encoder";
            return frame;
        }
        const float triangle_rgba[4] = {triangle.r, triangle.g, triangle.b,
                                        triangle.a};
        [encoder setRenderPipelineState:pipeline];
        [encoder setFragmentBytes:triangle_rgba
                           length:sizeof(triangle_rgba)
                          atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                    vertexStart:0
                    vertexCount:3];
        [encoder endEncoding];

        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        if (blit == nil) {
            frame.error = "could not create Metal blit encoder";
            return frame;
        }
        [blit copyFromTexture:target
                  sourceSlice:0
                  sourceLevel:0
                 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(width, height, 1)
                    toTexture:staging
             destinationSlice:0
             destinationLevel:0
            destinationOrigin:MTLOriginMake(0, 0, 0)];
        [blit endEncoding];

        [commands commit];
        [commands waitUntilCompleted];
        if ([commands status] != MTLCommandBufferStatusCompleted) {
            frame.error =
                ErrorText([commands error], "Metal command buffer failed");
            return frame;
        }

        frame.rgba.resize(static_cast<std::size_t>(width) * height * 4);
        [staging getBytes:frame.rgba.data()
              bytesPerRow:static_cast<NSUInteger>(width) * 4
               fromRegion:MTLRegionMake2D(0, 0, width, height)
              mipmapLevel:0];
        frame.rendered = true;
        return frame;
    }
}

} // namespace roe
