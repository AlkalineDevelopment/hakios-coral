// SPDX-License-Identifier: APSL-2.0
// Inserted into WallpaperKit's CollectionsPoster alone. The default wallpaper
// is six shape layers, a stripe each, and CoreAnimation's path renderer draws
// them again for every frame although they never change. Draw them once into
// a picture that their own layer shows. Adapted from HakiOS
// components/wallpaper/inject_wallpaper.m, 2026-12-29, see NOTICE.md. Its
// log and its other modes are left out. No ARC.
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include "coral_display.h"

enum { MOST_PIXELS=16*1024*1024, DEEPEST=24, FIRST_MINUTE=60 };

static bool striped(CALayer *layer) { return [layer isKindOfClass:[CAShapeLayer class]]; }

static void hide(CALayer *layer,BOOL hidden)
{
    for (CALayer *s in [layer sublayers])
        if (striped(s) && [s isHidden]!=hidden) [s setHidden:hidden];
}

// Everything the picture depends on. A change draws it again.
static NSString *describe(CALayer *layer)
{
    CGRect b=[layer bounds];
    NSMutableString *text=[NSMutableString stringWithFormat:@"%.2f %.2f %.2f %.2f",b.origin.x,b.origin.y,b.size.width,b.size.height];
    for (CALayer *l in [layer sublayers]) {
        if (!striped(l)) continue;
        CAShapeLayer *s=(CAShapeLayer *)l;
        CGRect p=[s path] ? CGPathGetBoundingBox([s path]) : CGRectNull,f=[s frame];
        [text appendFormat:@";%.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.3f",p.origin.x,p.origin.y,p.size.width,p.size.height,
            f.origin.x,f.origin.y,f.size.width,f.size.height,[s opacity]];
        CGColorRef c=[s fillColor];
        for (size_t i=0;c && i<CGColorGetNumberOfComponents(c);i++) [text appendFormat:@" %.4f",CGColorGetComponents(c)[i]];
    }
    return text;
}

static bool draw(CALayer *layer,CGFloat scale)
{
    CGRect b=[layer bounds];
    double wide=ceil(b.size.width*scale),high=ceil(b.size.height*scale);
    if (!isfinite(wide) || !isfinite(high) || wide<1 || high<1 || wide*high>MOST_PIXELS) return false;
    CGColorSpaceRef rgb=CGColorSpaceCreateDeviceRGB();
    CGContextRef cx=CGBitmapContextCreate(NULL,(size_t)wide,(size_t)high,8,0,rgb,
        kCGImageAlphaPremultipliedFirst|(CGBitmapInfo)kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(rgb);
    if (!cx) return false;
    CGContextTranslateCTM(cx,0,(CGFloat)high);
    CGContextScaleCTM(cx,scale,-scale);
    CGContextTranslateCTM(cx,-b.origin.x,-b.origin.y);
    // renderInContext draws the layers as they are set, so show them for it.
    [layer setContents:nil];
    hide(layer,NO);
    [layer renderInContext:cx];
    CGImageRef image=CGBitmapContextCreateImage(cx);
    CGContextRelease(cx);
    if (!image) return false;
    [layer setContents:(id)image];
    [layer setContentsScale:scale];
    hide(layer,YES);
    CGImageRelease(image);
    return true;
}

// The table holds what each layer's picture was drawn from.
static void visit(CALayer *layer,NSMapTable *drawn,unsigned depth)
{
    if (!layer || depth>DEEPEST) return;
    unsigned shapes=0;
    CGFloat scale=0;
    for (CALayer *s in [layer sublayers])
        if (striped(s)) { shapes++; scale=fmax(scale,[s contentsScale]); }
    NSString *had=[drawn objectForKey:layer],*is=shapes>1 ? describe(layer) : nil;
    if (is && [is isEqualToString:had]) hide(layer,YES);    // SwiftUI may have shown them again
    else if (is) {
        if (draw(layer,scale>0 ? scale : 2)) {
            [drawn setObject:is forKey:layer];
            coral_display_notify(CORAL_WP_DRAWN);
        } else if (had) {
            [layer setContents:nil];
            hide(layer,NO);
            [drawn removeObjectForKey:layer];
        }
    } else if (had) {
        [layer setContents:nil];
        hide(layer,NO);
        [drawn removeObjectForKey:layer];
    }
    for (CALayer *s in [layer sublayers]) visit(s,drawn,depth+1);
}

#ifndef CORAL_WALLPAPER_TEST
// Every window, and every tree given to the window server without one.
static void look(NSMapTable *drawn)
{
    NSMutableArray *roots=[NSMutableArray array];
    Class window=NSClassFromString(@"UIWindow"),context=NSClassFromString(@"CAContext");
    SEL windows=NSSelectorFromString(@"allWindowsIncludingInternalWindows:onlyVisibleWindows:");
    SEL contexts=NSSelectorFromString(@"allContexts");
    if ([window respondsToSelector:windows])
        for (id w in ((id (*)(id,SEL,BOOL,BOOL))objc_msgSend)(window,windows,YES,NO)) {
            CALayer *l=[w respondsToSelector:@selector(layer)] ? [w layer] : nil;
            if (l) [roots addObject:l];
        }
    if ([context respondsToSelector:contexts])
        for (id c in ((id (*)(id,SEL))objc_msgSend)(context,contexts)) {
            CALayer *l=[c respondsToSelector:@selector(layer)] ? [c layer] : nil;
            if (l && [roots indexOfObjectIdenticalTo:l]==NSNotFound) [roots addObject:l];
        }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    for (CALayer *l in roots) visit(l,drawn,0);
    [CATransaction commit];
}

__attribute__((constructor)) static void coral_wallpaper_start(void)
{
    if (strcmp(getprogname(),"CollectionsPoster")) return;
    static NSMapTable *drawn;
    static dispatch_source_t timer;
    static unsigned ticks;
    drawn=[[NSMapTable weakToStrongObjectsMapTable] retain];
    timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
    dispatch_source_set_timer(timer,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC/4),NSEC_PER_SEC/2,NSEC_PER_SEC/10);
    dispatch_source_set_event_handler(timer,^{
        // Twice a second for the first minute, then every five seconds.
        ++ticks;
        if (ticks<=2*FIRST_MINUTE || ticks%10==0) look(drawn);
    });
    dispatch_resume(timer);
}
#endif
