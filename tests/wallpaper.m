// SPDX-License-Identifier: MIT
// The picture that replaces the stripes has the same pixels, is kept while
// nothing changes and goes away with them. macOS QuartzCore, no iOS code.
#define CORAL_DISPLAY_TEST
#include "../user/wallpaper.m"
#include <assert.h>
#include <stdio.h>

static unsigned notes;
void coral_display_notify(unsigned event) { assert(event==CORAL_WP_DRAWN); notes++; }

enum { W=60, H=90 };
static void pixels(CALayer *layer,uint32_t out[H][W])
{
    CGColorSpaceRef rgb=CGColorSpaceCreateDeviceRGB();
    memset(out,0,sizeof(uint32_t)*H*W);
    CGContextRef cx=CGBitmapContextCreate(out,W,H,8,4*W,rgb,kCGImageAlphaPremultipliedFirst|(CGBitmapInfo)kCGBitmapByteOrder32Little);
    [layer renderInContext:cx];
    CGContextRelease(cx);
    CGColorSpaceRelease(rgb);
}
static CAShapeLayer *stripe(CGFloat y,CGFloat r,CGFloat g)
{
    CAShapeLayer *s=[CAShapeLayer layer];
    CGMutablePathRef p=CGPathCreateMutable();
    CGPathAddRect(p,NULL,CGRectMake(0,y,W,15));
    CGColorRef c=CGColorCreateGenericRGB(r,g,0.25,1);
    [s setPath:p];
    [s setFillColor:c];
    [s setContentsScale:1];
    CGColorRelease(c);
    CGPathRelease(p);
    return s;
}

int main(void)
{
    @autoreleasepool {
        static uint32_t before[H][W],after[H][W];
        NSMapTable *drawn=[NSMapTable weakToStrongObjectsMapTable];
        CALayer *root=[CALayer layer],*sheet=[CALayer layer];
        [root setBounds:CGRectMake(0,0,W,H)];
        [sheet setFrame:CGRectMake(0,0,W,H)];
        [root addSublayer:sheet];
        CAShapeLayer *a=stripe(0,1,0),*b=stripe(30,0,1);
        [sheet addSublayer:a];
        visit(root,drawn,0);
        assert(!notes && ![sheet contents]);            // One shape is not a wallpaper
        [sheet addSublayer:b];
        pixels(sheet,before);
        visit(root,drawn,0);
        assert(notes==1 && [sheet contents] && [a isHidden] && [b isHidden]);
        // The picture is upright for CoreAnimation. renderInContext on the
        // Mac draws contents the other way up, so compare rows from the end.
        CGImageRef image=(CGImageRef)[sheet contents];
        assert(CGImageGetWidth(image)==W && CGImageGetHeight(image)==H);
        CGColorSpaceRef rgb=CGColorSpaceCreateDeviceRGB();
        CGContextRef cx=CGBitmapContextCreate(after,W,H,8,4*W,rgb,kCGImageAlphaPremultipliedFirst|(CGBitmapInfo)kCGBitmapByteOrder32Little);
        CGContextDrawImage(cx,CGRectMake(0,0,W,H),image);
        for (unsigned y=0;y<H;y++) assert(!memcmp(before[y],after[H-1-y],sizeof(before[y])));
        CGContextRelease(cx);
        CGColorSpaceRelease(rgb);
        assert(before[H-1][5]!=before[H-40][5] && before[H-20][5]==0);
        [b setHidden:NO];
        visit(root,drawn,0);
        assert(notes==1 && [b isHidden]);               // Kept, and hidden again
        CGColorRef c=CGColorCreateGenericRGB(0,0,1,1);
        [b setFillColor:c];
        CGColorRelease(c);
        visit(root,drawn,0);
        assert(notes==2);
        [b removeFromSuperlayer];
        visit(root,drawn,0);
        assert(![sheet contents] && ![a isHidden] && ![drawn count]);
        [sheet setBounds:CGRectMake(0,0,1e9,1e9)];
        [sheet addSublayer:b];
        visit(root,drawn,0);
        assert(![sheet contents] && ![drawn count]);
    }
    puts("wallpaper PASS");
}
