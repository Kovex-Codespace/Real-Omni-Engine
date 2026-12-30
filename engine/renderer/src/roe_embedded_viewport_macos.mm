// macOS half of the editor-embedded native viewport: an NSView child
// of the editor window's content view, placed exactly over the web
// viewport rectangle, whose layer is a CAMetalLayer presented by
// MetalPresenter. This is embedding, not a linked second window and
// not a copied frame: the engine presents into the editor pane.
//
// Pointer events pass through (hitTest returns nil) so the web view
// underneath keeps receiving orbit/selection/drag events while the
// native picture covers the pane. Gizmo handles are therefore not
// drawn yet; that is named editor work, not a silent gap.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cmath>
#include <cstdint>

#include "roe_embedded_viewport_internal.h"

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

bool AttachChildView(EmbeddedViewportAccess::Impl& impl, void* host_window,
                     const EmbeddedViewportRect& rect, std::string* error) {
    @autoreleasepool {
        NSWindow* window = (__bridge NSWindow*)host_window;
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
        std::string attach_error;
        if (!impl.presenter.Attach((__bridge void*)layer, width, height,
                                   &attach_error)) {
            [view removeFromSuperview];
            [view release];
            if (error) *error = attach_error;
            return false;
        }
        // Manual retain/release (no ARC in the engine build): the
        // alloc ownership of view and one retain of layer move here.
        impl.child_view = (__bridge void*)view;
        impl.metal_layer = (__bridge void*)[layer retain];
        return true;
    }
}

bool ResizeChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedViewportRect& rect, std::string* error) {
    @autoreleasepool {
        NSWindow* window = (__bridge NSWindow*)impl.host_window;
        NSView* view = (__bridge NSView*)impl.child_view;
        CAMetalLayer* layer = (__bridge CAMetalLayer*)impl.metal_layer;
        if (!window || !view || !layer)
            return Fail(error, "embedded viewport: child view is gone");
        [view setFrame:FrameFor([window contentView], rect)];
        [layer setContentsScale:[window backingScaleFactor]];
        std::uint32_t width = 0, height = 0;
        PixelSize(window, rect, width, height);
        impl.presenter.Resize(width, height);
        return true;
    }
}

void DetachChildView(EmbeddedViewportAccess::Impl& impl) noexcept {
    @autoreleasepool {
        impl.presenter.Detach();
        NSView* view = (__bridge NSView*)impl.child_view;
        CAMetalLayer* layer = (__bridge CAMetalLayer*)impl.metal_layer;
        [view removeFromSuperview];
        [view release];
        [layer release];
        impl.child_view = nullptr;
        impl.metal_layer = nullptr;
    }
}

} // namespace roe::embedded_detail
