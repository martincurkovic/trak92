/* The drag preview on a Mac: SDL registers its window for file URLs and answers the drag in its own NSWindow subclass, and tells the program only of the drop. This wraps (or,
 * where SDL has none, adds) that class's draggingEntered:, draggingUpdated:, draggingExited: and performDragOperation: so that the program can see a drag as it goes: each notes the
 * pointer and the file, then does what SDL did, unchanged, so the drop itself still arrives as SDL_DROPFILE. If anything about the window is not as expected nothing is hooked. */
#import <Cocoa/Cocoa.h>
#import <objc/runtime.h>

#include <SDL.h>
#include <SDL_syswm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dragpreview.h"

static DragInfo g_info;
static NSWindow *g_window;
static int g_selftesting;                          /* the self-test sends stand-ins, which SDL's own methods would not understand: they are left out then */

int dragpreview_get(DragInfo *out) {
    if (!g_info.active) return 0;
    *out = g_info;
    return 1;
}

static void note(id<NSDraggingInfo> sender, int entering) {
    NSView *view = [g_window contentView];
    if (!view) return;
    NSPoint at = [view convertPoint:[sender draggingLocation] fromView:nil];
    NSRect bounds = [view bounds];
    g_info.x = at.x;
    g_info.y = [view isFlipped] ? at.y : bounds.size.height - at.y;
    if (entering) {
        g_info.nfiles = 0;
        g_info.first[0] = 0;
        NSArray *urls = [[sender draggingPasteboard] readObjectsForClasses:@[[NSURL class]] options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
        g_info.nfiles = (int)[urls count];
        if ([urls count] > 0) {
            const char *path = [[[urls objectAtIndex:0] path] fileSystemRepresentation];
            if (path) { strncpy(g_info.first, path, sizeof g_info.first - 1); g_info.first[sizeof g_info.first - 1] = 0; }
        }
    }
    g_info.active = 1;
}

/* Put `block` in as the method `sel` of `cls`: added if the class has none of its own, else wrapped around the one it has (the block is given the original, which may be NULL). */
static void hook(Class cls, SEL sel, const char *types, IMP (^make)(IMP original)) {
    Method existing = class_getInstanceMethod(cls, sel);
    IMP original = existing ? method_getImplementation(existing) : NULL;
    IMP mine = make(original);
    if (!mine) return;
    if (!class_addMethod(cls, sel, mine, types)) method_setImplementation(class_getInstanceMethod(cls, sel), mine);
}

void dragpreview_install(SDL_Window *win) {
    if (g_window || !win) return;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(win, &info) || info.subsystem != SDL_SYSWM_COCOA) return;
    NSWindow *window = info.info.cocoa.window;
    if (!window) return;
    g_window = window;
    Class cls = object_getClass(window);                                           /* (SDL's own subclass of NSWindow: it is the one that takes the drag; the delegate is not asked) */
    while (cls && strncmp(class_getName(cls), "NSKVONotifying_", 15) == 0) cls = class_getSuperclass(cls);        /* (not the subclass AppKit's key-value observing makes of it) */
    if (getenv("TRAK92_DEBUG_DRAG")) {                                               /* (for finding out what SDL's delegate has, if a SDL update breaks this) */
        fprintf(stderr, "drag preview: window class %s; entered %d updated %d exited %d perform %d\n", class_getName(cls), class_getInstanceMethod(cls, @selector(draggingEntered:)) != NULL,
                class_getInstanceMethod(cls, @selector(draggingUpdated:)) != NULL, class_getInstanceMethod(cls, @selector(draggingExited:)) != NULL, class_getInstanceMethod(cls, @selector(performDragOperation:)) != NULL);
    }

    hook(cls, @selector(draggingEntered:), "Q@:@", ^IMP(IMP original) {
        return imp_implementationWithBlock(^NSDragOperation(id self_, id<NSDraggingInfo> sender) {
            NSDragOperation r = original && !g_selftesting ? ((NSDragOperation (*)(id, SEL, id))original)(self_, @selector(draggingEntered:), sender) : NSDragOperationCopy;
            note(sender, 1);
            return r;
        });
    });
    hook(cls, @selector(draggingUpdated:), "Q@:@", ^IMP(IMP original) {
        return imp_implementationWithBlock(^NSDragOperation(id self_, id<NSDraggingInfo> sender) {
            NSDragOperation r = original && !g_selftesting ? ((NSDragOperation (*)(id, SEL, id))original)(self_, @selector(draggingUpdated:), sender) : NSDragOperationCopy;
            note(sender, 0);
            return r;
        });
    });
    hook(cls, @selector(draggingExited:), "v@:@", ^IMP(IMP original) {
        return imp_implementationWithBlock(^void(id self_, id<NSDraggingInfo> sender) {
            g_info.active = 0;
            if (original && !g_selftesting) ((void (*)(id, SEL, id))original)(self_, @selector(draggingExited:), sender);
        });
    });
    hook(cls, @selector(performDragOperation:), "c@:@", ^IMP(IMP original) {
        if (!original) return NULL;                                           /* (SDL's is what turns the drop into an event; without it, leave things be) */
        return imp_implementationWithBlock(^BOOL(id self_, id<NSDraggingInfo> sender) {
            g_info.active = 0;
            return ((BOOL (*)(id, SEL, id))original)(self_, @selector(performDragOperation:), sender);
        });
    });
}

/* A check that the hooks work, without a drag: a stand-in for what AppKit passes (a pointer position and a pasteboard with a file URL) is sent to the window's own drag methods, and what
 * dragpreview_get then says is compared. Run by `TRAK92_DRAG_SELFTEST=1 trak92`, which prints the result and exits. Returns 1 if it all came out right. */
@interface DragStandIn : NSObject {
@public
    NSPasteboard *pb;
    NSPoint where;
}
- (NSPoint)draggingLocation;
- (NSPasteboard *)draggingPasteboard;
@end
@implementation DragStandIn
- (NSPoint)draggingLocation { return where; }
- (NSPasteboard *)draggingPasteboard { return pb; }
@end

int dragpreview_selftest(void) {
    if (!g_window) { printf("selftest: not hooked (no window)\n"); return 0; }
    DragStandIn *fake = [[DragStandIn alloc] init];
    fake->pb = [NSPasteboard pasteboardWithUniqueName];
    [fake->pb clearContents];
    [fake->pb writeObjects:@[[NSURL fileURLWithPath:@"/tmp/trak92-selftest.wav"]]];
    NSView *view = [g_window contentView];
    double height = [view bounds].size.height;
    int ok = 1;
    g_selftesting = 1;
    fake->where = [view convertPoint:NSMakePoint(120, height - 40) toView:nil];          /* 120 across and 40 down from the top left of the content */
    DragInfo di;
    [(id)g_window draggingEntered:(id)fake];
    int got = dragpreview_get(&di);
    printf("selftest: entered: active %d x %.0f y %.0f files %d first %s\n", got, got ? di.x : 0.0, got ? di.y : 0.0, got ? di.nfiles : 0, got ? di.first : "");
    ok &= got && di.x > 119.5 && di.x < 120.5 && di.y > 39.5 && di.y < 40.5 && di.nfiles == 1 && strcmp(di.first, "/tmp/trak92-selftest.wav") == 0;
    fake->where = [view convertPoint:NSMakePoint(300, height - 90) toView:nil];
    [(id)g_window draggingUpdated:(id)fake];
    got = dragpreview_get(&di);
    printf("selftest: updated: active %d x %.0f y %.0f\n", got, got ? di.x : 0.0, got ? di.y : 0.0);
    ok &= got && di.x > 299.5 && di.x < 300.5 && di.y > 89.5 && di.y < 90.5;
    [(id)g_window draggingExited:(id)fake];
    printf("selftest: exited: active %d\n", dragpreview_get(&di));
    ok &= !dragpreview_get(&di);
    g_selftesting = 0;
    printf("selftest: %s\n", ok ? "ok" : "FAILED");
    return ok;
}
