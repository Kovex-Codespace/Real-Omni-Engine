// macOS half of the editor-embedded native viewport: an NSView child
// of the editor window's content view, placed exactly over the web
// viewport rectangle, whose layer is a CAMetalLayer presented by
// MetalPresenter. This is embedding, not a linked second window and
// not a copied frame: the engine presents into the editor pane.
//
// Pointer events pass through (hitTest returns nil) so the web view
// underneath keeps receiving orbit/selection/drag events while the
// native picture covers the pane. The selection outline and gizmo
// handles are drawn by the engine as overlay draws (core), so they
// are visible over the native picture while interaction stays web.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cmath>
#include <cstdint>

#include "roe_embedded_viewport_internal.h"
#include "roe_metal.h"
#include "roe_runtime_config.h"

@interface RoeEmbeddedMetalView : NSView
@end

@implementation RoeEmbeddedMetalView
- (NSView*)hitTest:(NSPoint)point {
    (void)point;
    return nil;
}
- (BOOL)acceptsFirstMouse:(NSEvent*)event {
    (void)event;
    return NO;
}
@end

namespace roe::embedded_detail {
namespace {

struct MacState {
    MetalPresenter presenter;
    void* child_view = nullptr;   // retained NSView
    void* metal_layer = nullptr;  // retained CAMetalLayer
};

MacState* State(EmbeddedViewportAccess::Impl& impl) {
    return static_cast<MacState*>(impl.platform_state);
}

bool Fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}

NSRect FrameFor(NSView* content_view, const EmbeddedViewportRect& rect) {
    const EmbeddedViewportRect frame = EmbeddedFrameFromTopLeftRect(
        rect, NSHeight([content_view bounds]));
    return NSMakeRect(frame.x, frame.y, frame.width, frame.height);
}

void PixelSize(NSWindow* window, const EmbeddedViewportRect& rect,
               std::uint32_t& width, std::uint32_t& height) {
    const double scale = [window backingScaleFactor];
    width = static_cast<std::uint32_t>(std::lround(rect.width * scale));
    height = static_cast<std::uint32_t>(std::lround(rect.height * scale));
}

} // namespace

bool AttachChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedHost& host,
                     const EmbeddedViewportRect& rect, double,
                     std::string* error) {
    if (host.kind != EmbeddedHostKind::AppKitWindow)
        return Fail(error, "embedded viewport: host is not an NSWindow");
    @autoreleasepool {
        NSWindow* window = (__bridge NSWindow*)host.a;
        if (![window isKindOfClass:[NSWindow class]])
            return Fail(error, "embedded viewport: host is not an NSWindow");
        NSView* content_view = [window contentView];
        if (!content_view)
            return Fail(error, "embedded viewport: window has no content view");

        RoeEmbeddedMetalView* view = [[RoeEmbeddedMetalView alloc]
            initWithFrame:FrameFor(content_view, rect)];
        CAMetalLayer* layer = [CAMetalLayer layer];
        [layer setContentsScale:[window backingScaleFactor]];
        [view setWantsLayer:YES];
        [view setLayer:layer];
        [view setAutoresizingMask:NSViewNotSizable];
        // Above the web view, inside the same window: the pane itself.
        [content_view addSubview:view];

        std::uint32_t width = 0, height = 0;
        PixelSize(window, rect, width, height);
        auto* state = new MacState{};
        std::string attach_error;
        if (!state->presenter.Attach((__bridge void*)layer, width, height,
                                     &attach_error)) {
            delete state;
            [view removeFromSuperview];
            [view release];
            if (error) *error = attach_error;
            return false;
        }
        // Manual retain/release (no ARC in the engine build): the
        // alloc ownership of view and one retain of layer move here.
        state->child_view = (__bridge void*)view;
        state->metal_layer = (__bridge void*)[layer retain];
        impl.platform_state = state;
        impl.width = width;
        impl.height = height;
        impl.backend_name = "Native Metal";
        return true;
    }
}

bool ResizeChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedViewportRect& rect, double,
                     std::string* error) {
    @autoreleasepool {
        MacState* state = State(impl);
        NSWindow* window = (__bridge NSWindow*)impl.host.a;
        NSView* view = state ? (__bridge NSView*)state->child_view : nil;
        CAMetalLayer* layer =
            state ? (__bridge CAMetalLayer*)state->metal_layer : nil;
        if (!state || !window || !view || !layer)
            return Fail(error, "embedded viewport: child view is gone");
        [view setFrame:FrameFor([window contentView], rect)];
        [layer setContentsScale:[window backingScaleFactor]];
        std::uint32_t width = 0, height = 0;
        PixelSize(window, rect, width, height);
        state->presenter.Resize(width, height);
        impl.width = width;
        impl.height = height;
        return true;
    }
}

void DetachChildView(EmbeddedViewportAccess::Impl& impl) noexcept {
    @autoreleasepool {
        MacState* state = State(impl);
        if (!state) return;
        state->presenter.Detach();
        NSView* view = (__bridge NSView*)state->child_view;
        CAMetalLayer* layer = (__bridge CAMetalLayer*)state->metal_layer;
        [view removeFromSuperview];
        [view release];
        [layer release];
        delete state;
        impl.platform_state = nullptr;
    }
}

bool PresentDraws(EmbeddedViewportAccess::Impl& impl, MetalColor clear,
                  const MetalMeshDraw* draws, std::uint32_t,
                  std::uint32_t draw_count,
                  const std::array<float, 16>& view_projection,
                  const std::array<float, 3>& camera_position,
                  std::string* error) {
    MacState* state = State(impl);
    if (!state) return Fail(error, "embedded viewport is not attached");
    return state->presenter.PresentScene(clear, draws, draw_count,
                                         view_projection, camera_position,
                                         RuntimeProfile::Recommended,
                                         error);
}

} // namespace roe::embedded_detail
