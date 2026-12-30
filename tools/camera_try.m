// SPDX-License-Identifier: MIT
// The cameras' picture on a Mac: the same shader and the same code as on the phone, on a
// sensor's raw frame. Two pictures come out, the GPU's and the processor's of before.
//   camera-try PHOTO.png CHIP GAIN [ZOOM [WIDTH HEIGHT]]    a raw picture of phone-usb photo (camera 9 to 11)
//   camera-try test                                         a made-up frame with known colours
// Built by tests/test_media.py and by hand as it says there.
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <VideoToolbox/VideoToolbox.h>
#include <stdarg.h>
#include "camera_isp.h"
#include "camera_gpu.h"

void hakios_camera_say(const char *format,...)
{
    va_list list;
    va_start(list,format);
    vfprintf(stderr,format,list);
    va_end(list);
    fputc('\n',stderr);
}
#ifdef CORAL_TUNING
#include "coral_tuning.h"
#endif
const void *coral_tuning(const char *path,size_t *bytes);
const void *coral_tuning(const char *path,size_t *bytes)
{
#ifdef CORAL_TUNING
    if (strstr(path,"imx363")) { *bytes=sizeof(coral_tuning_imx363); return coral_tuning_imx363; }
    if (strstr(path,"imx481")) { *bytes=sizeof(coral_tuning_imx481); return coral_tuning_imx481; }
    if (strstr(path,"imx520")) { *bytes=sizeof(coral_tuning_imx520); return coral_tuning_imx520; }
#endif
    (void)path;
    *bytes=0;
    return NULL;
}
static uint8_t clip(float v) { return v<0 ? 0 : v>255 ? 255 : (uint8_t)(v+0.5f); }
static uint8_t *rgb_of(CVPixelBufferRef pb)
{
    size_t w=CVPixelBufferGetWidth(pb),h=CVPixelBufferGetHeight(pb);
    uint8_t *rgb=malloc(w*h*4);
    CVPixelBufferLockBaseAddress(pb,kCVPixelBufferLock_ReadOnly);
    const uint8_t *y=CVPixelBufferGetBaseAddressOfPlane(pb,0),*c=CVPixelBufferGetBaseAddressOfPlane(pb,1);
    size_t ys=CVPixelBufferGetBytesPerRowOfPlane(pb,0),cs=CVPixelBufferGetBytesPerRowOfPlane(pb,1);
    for (size_t j=0;j<h;j++) for (size_t i=0;i<w;i++) {
        float Y=y[j*ys+i],b=c[j/2*cs+i/2*2]-128.0f,r=c[j/2*cs+i/2*2+1]-128.0f;
        uint8_t *o=rgb+(j*w+i)*4;
        o[0]=clip(Y+1.402f*r); o[1]=clip(Y-0.344136f*b-0.714136f*r); o[2]=clip(Y+1.772f*b); o[3]=255;
    }
    CVPixelBufferUnlockBaseAddress(pb,kCVPixelBufferLock_ReadOnly);
    return rgb;
}
static void save(CVPixelBufferRef pb,NSString *path)
{
    size_t w=CVPixelBufferGetWidth(pb),h=CVPixelBufferGetHeight(pb);
    uint8_t *rgb=rgb_of(pb);
    CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c=CGBitmapContextCreate(rgb,w,h,8,w*4,space,(uint32_t)kCGImageAlphaNoneSkipLast);
    CGImageRef image=CGBitmapContextCreateImage(c);
    CGImageDestinationRef d=CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:path],CFSTR("public.png"),1,NULL);
    CGImageDestinationAddImage(d,image,NULL);
    CGImageDestinationFinalize(d);
    CFRelease(d); CGImageRelease(image); CGContextRelease(c); CGColorSpaceRelease(space); free(rgb);
}
static CVPixelBufferRef room(size_t w,size_t h)
{
    CVPixelBufferRef pb=NULL;
    CVPixelBufferCreate(NULL,w,h,kCVPixelFormatType_420YpCbCr8BiPlanarFullRange,(__bridge CFDictionaryRef)@{(id)kCVPixelBufferIOSurfacePropertiesKey:@{}},&pb);
    return pb;
}
static void by_processor(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef pb)
{
    CVPixelBufferLockBaseAddress(pb,0);
    uint32_t w=(uint32_t)CVPixelBufferGetWidth(pb),h=(uint32_t)CVPixelBufferGetHeight(pb);
    isp_render_nv12(isp,f,raw,CVPixelBufferGetBaseAddressOfPlane(pb,0),CVPixelBufferGetBytesPerRowOfPlane(pb,0),CVPixelBufferGetBaseAddressOfPlane(pb,1),
                    CVPixelBufferGetBytesPerRowOfPlane(pb,1),w,h,0,h,false);
    CVPixelBufferUnlockBaseAddress(pb,0);
}
static void put(uint8_t *raw,uint32_t stride,uint32_t x,uint32_t y,unsigned v)
{
    uint8_t *g=raw+(size_t)y*stride+x/4*5;
    g[x%4]=(uint8_t)(v>>2);
    g[4]=(uint8_t)((g[4]&~(3u<<x%4*2))|(v&3)<<x%4*2);
}

// Fields of known light through each sensor order, zoom and turn: the colours that come out
// are the ones that went in, and nothing moves.
static int test(void)
{
    enum { W=256,H=192,STRIDE=320 };
    static const float light[4][3]={{0.18f,0.18f,0.18f},{0.4f,0.1f,0.08f},{0.08f,0.35f,0.12f},{0.06f,0.12f,0.45f}};
    int bad=0;
    // The three sensors begin with red. For any other the processor draws.
    struct hakios_camera_frame odd={.width=W,.height=H,.stride=STRIDE,.format=1,.bayer=1,.black=64,.gain=256,.gain_unity=256};
    struct isp any;
    isp_init(&any);
    uint8_t *none=calloc(1,STRIDE*H);
    CVPixelBufferRef refused=room(W,H);
    if (coral_gpu_draw(&any,&odd,none,refused)) return 2;
    free(none); CVPixelBufferRelease(refused);
    // 254: a width the last step cannot write by fours
    for (unsigned narrow=0;narrow<2;narrow++) for (unsigned turned=0;turned<2;turned++) for (unsigned zoom=1;zoom<=2;zoom++) {
        uint8_t *raw=calloc(1,STRIDE*H);
        struct isp isp;
        isp_init(&isp);
        isp.wb[0]=1.8f; isp.wb[2]=1.5f;
        isp.turned=turned;
        isp.zoom=zoom;
        for (uint32_t y=0;y<H;y++) for (uint32_t x=0;x<W;x++) {
            const float *l=light[(y>=H/2)*2+(x>=W/2)];
            unsigned site=(y&1)*2+(x&1),k=!site ? 0 : site==3 ? 2 : 1;
            put(raw,STRIDE,x,y,(unsigned)(64+959*l[k]/isp.wb[k]+0.5f));
        }
        struct hakios_camera_frame f={.width=W,.height=H,.stride=STRIDE,.format=1,.black=64,.gain=256,.gain_unity=256,
            .sequence=1+narrow*8+turned*4+zoom,.time=1};
        const unsigned wide=narrow ? W-2 : W;
        CVPixelBufferRef pb=room(wide,H);
        if (!coral_gpu_draw(&isp,&f,raw,pb)) return 2;
        uint8_t *rgb=rgb_of(pb);
        for (unsigned q=0;q<4;q++) {
            unsigned seen=turned ? 3-q : q;
            const uint8_t *o=rgb+(((seen>>1 ? H*3/4 : H/4)*wide)+(seen&1 ? W*3/4 : W/4))*4;
            for (unsigned k=0;k<3;k++) {
                float v=light[q][k];
                v=v<=0.0031308f ? 12.92f*v : 1.055f*powf(v,1/2.4f)-0.055f;
                v+=0.18f*(v*v*(3-2*v)-v);
                if (fabsf(v*255-o[k])>3) { printf("narrow %u turned %u zoom %u field %u colour %u: %u, expected %.0f\n",narrow,turned,zoom,q,k,o[k],v*255); bad++; }
            }
        }
        free(rgb); free(raw); CVPixelBufferRelease(pb);
    }
    // Another size, and from a part of it: a slope of light stays where it is, to within a number.
    for (unsigned way=0;way<3;way++) {
        CVPixelBufferRef from=room(640,480),to=room(way==1 ? 200 : 414,way==1 ? 150 : 310);
        CVPixelBufferLockBaseAddress(from,0);
        uint8_t *y=CVPixelBufferGetBaseAddressOfPlane(from,0),*c=CVPixelBufferGetBaseAddressOfPlane(from,1);
        size_t ys=CVPixelBufferGetBytesPerRowOfPlane(from,0),cs=CVPixelBufferGetBytesPerRowOfPlane(from,1);
        for (int j=0;j<480;j++) for (int i=0;i<640;i++) y[j*ys+i]=(uint8_t)(20+i/8+j/4);
        for (int j=0;j<240;j++) for (int i=0;i<320;i++) { c[j*cs+i*2]=(uint8_t)(40+i/2); c[j*cs+i*2+1]=(uint8_t)(60+j/2); }
        CVPixelBufferUnlockBaseAddress(from,0);
        const float part[4]={way==2 ? 80 : 0,way==2 ? 60 : 0,way==2 ? 480 : 640,way==2 ? 360 : 480};
        if (!coral_gpu_scale(from,to,part,0,false,false)) return 2;
        CVPixelBufferLockBaseAddress(to,kCVPixelBufferLock_ReadOnly);
        const uint8_t *ty=CVPixelBufferGetBaseAddressOfPlane(to,0),*tc=CVPixelBufferGetBaseAddressOfPlane(to,1);
        size_t tys=CVPixelBufferGetBytesPerRowOfPlane(to,0),tcs=CVPixelBufferGetBytesPerRowOfPlane(to,1),w=CVPixelBufferGetWidth(to),h=CVPixelBufferGetHeight(to);
        for (size_t j=2;j+2<h;j+=7) for (size_t i=2;i+2<w;i+=5) {
            float x=part[0]+(i+0.5f)*part[2]/w-0.5f,v=part[1]+(j+0.5f)*part[3]/h-0.5f;
            if (fabsf(ty[j*tys+i]-(20+x/8+v/4-0.8f))>1.6f) bad++;
            x=part[0]+(i/2*2+1)*part[2]/w; v=part[1]+(j/2*2+1)*part[3]/h;
            if (fabsf(tc[j/2*tcs+i/2*2]-(40+x/4-0.5f))>1.6f || fabsf(tc[j/2*tcs+i/2*2+1]-(60+v/4-0.5f))>1.6f) bad++;
        }
        CVPixelBufferUnlockBaseAddress(to,kCVPixelBufferLock_ReadOnly);
        if (bad) printf("scaling way %u: %d wrong\n",way,bad);
        CVPixelBufferRelease(from); CVPixelBufferRelease(to);
    }
    // Every way to turn and mirror, beside what Apple's own makes of it
    for (unsigned way=0;way<16;way++) {
        const unsigned quarters=way&3;
        const bool across=way&4,down=way&8;
        CVPixelBufferRef from=room(640,480),to=room(quarters&1 ? 480 : 640,quarters&1 ? 640 : 480),theirs=room(quarters&1 ? 480 : 640,quarters&1 ? 640 : 480);
        CVPixelBufferLockBaseAddress(from,0);
        uint8_t *y=CVPixelBufferGetBaseAddressOfPlane(from,0),*c=CVPixelBufferGetBaseAddressOfPlane(from,1);
        size_t ys=CVPixelBufferGetBytesPerRowOfPlane(from,0),cs=CVPixelBufferGetBytesPerRowOfPlane(from,1);
        for (int j=0;j<480;j++) for (int i=0;i<640;i++) y[j*ys+i]=(uint8_t)(20+i/8+j/4);
        for (int j=0;j<240;j++) for (int i=0;i<320;i++) { c[j*cs+i*2]=(uint8_t)(40+i/2); c[j*cs+i*2+1]=(uint8_t)(60+j/2); }
        CVPixelBufferUnlockBaseAddress(from,0);
        const float part[4]={0,0,640,480};
        const CFStringRef ways[4]={kVTRotation_0,kVTRotation_CW90,kVTRotation_180,kVTRotation_CCW90};
        VTPixelRotationSessionRef session=NULL;
        VTPixelRotationSessionCreate(NULL,&session);
        VTSessionSetProperty(session,kVTPixelRotationPropertyKey_Rotation,ways[quarters]);
        VTSessionSetProperty(session,kVTPixelRotationPropertyKey_FlipHorizontalOrientation,across ? kCFBooleanTrue : kCFBooleanFalse);
        VTSessionSetProperty(session,kVTPixelRotationPropertyKey_FlipVerticalOrientation,down ? kCFBooleanTrue : kCFBooleanFalse);
        if (VTPixelRotationSessionRotateImage(session,from,theirs) || !coral_gpu_scale(from,to,part,quarters,across,down)) return 2;
        int wrong=0;
        for (unsigned p=0;p<2;p++) {
            CVPixelBufferLockBaseAddress(to,kCVPixelBufferLock_ReadOnly);
            CVPixelBufferLockBaseAddress(theirs,kCVPixelBufferLock_ReadOnly);
            const uint8_t *a=CVPixelBufferGetBaseAddressOfPlane(to,p),*b=CVPixelBufferGetBaseAddressOfPlane(theirs,p);
            size_t as=CVPixelBufferGetBytesPerRowOfPlane(to,p),bs=CVPixelBufferGetBytesPerRowOfPlane(theirs,p);
            size_t w=CVPixelBufferGetWidthOfPlane(to,p)*(p+1),h=CVPixelBufferGetHeightOfPlane(to,p);
            for (size_t j=0;j<h;j++) for (size_t i=0;i<w;i++) wrong+=abs(a[j*as+i]-b[j*bs+i])>2;
            CVPixelBufferUnlockBaseAddress(theirs,kCVPixelBufferLock_ReadOnly);
            CVPixelBufferUnlockBaseAddress(to,kCVPixelBufferLock_ReadOnly);
        }
        if (wrong) { printf("turned by %u, mirrored %d %d: %d unlike Apple's\n",quarters,across,down,wrong); bad++; }
        CFRelease(session); CVPixelBufferRelease(from); CVPixelBufferRelease(to); CVPixelBufferRelease(theirs);
    }
    puts(bad ? "CAMERA GPU WRONG" : "CAMERA GPU PASS");
    return bad!=0;
}

int main(int argc,char **argv)
{
    @autoreleasepool {
        if (argc==2 && !strcmp(argv[1],"test")) return test();
        if (argc<4) { fprintf(stderr,"Usage: camera-try PHOTO.png CHIP GAIN [ZOOM [WIDTH HEIGHT]] | test\n"); return 2; }
        // Two sensor pixels in each pixel, twenty bits.
        CGImageSourceRef s=CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(argv[1])],NULL);
        CGImageRef image=s ? CGImageSourceCreateImageAtIndex(s,0,NULL) : NULL;
        if (!image) { fprintf(stderr,"No picture there\n"); return 1; }
        uint32_t w=(uint32_t)CGImageGetWidth(image)*2,h=(uint32_t)CGImageGetHeight(image),stride=(w*10/8+15)&~15u;
        CFDataRef d=CGDataProviderCopyData(CGImageGetDataProvider(image));
        const uint8_t *px=CFDataGetBytePtr(d);
        size_t row=CGImageGetBytesPerRow(image),each=CGImageGetBitsPerPixel(image)/8;
        uint8_t *raw=calloc(1,(size_t)stride*h);
        for (uint32_t y=0;y<h;y++) for (uint32_t x=0;x<w;x+=2) {
            const uint8_t *q=px+y*row+x/2*each;
            unsigned v=(unsigned)q[0]<<16|(unsigned)q[1]<<8|q[2];
            put(raw,stride,x,y,v&1023);
            put(raw,stride,x+1,y,v>>10&1023);
        }
        struct hakios_camera_frame f={.width=w,.height=h,.stride=stride,.format=1,.bayer=0,.black=64,.gain=(uint32_t)(atof(argv[3])*256),.gain_unity=256,
            .sequence=1,.time=1,.exposure_lines=3000,.line_ns=10000};
        strlcpy(f.chip,argv[2],sizeof(f.chip));
        struct isp isp;
        struct isp_stats st;
        isp_init(&isp);
        char path[64];
        snprintf(path,sizeof(path),"camera-%s.isp",argv[2]);
        if (!isp_load_tuning(&isp,path)) fprintf(stderr,"No colours for the %s\n",argv[2]);
        for (int i=0;i<60;i++) {
            isp_measure(&isp,&f,raw,&st);
            isp_awb(&isp,&st);
            isp_tune(&isp,300,isp_cct(&isp)>0 ? isp_cct(&isp) : 5000);
        }
        // As the exposure would have it, if the phone's was short.
        double want=0.15*959/(st.mean[1]>1 ? st.mean[1] : 1);
        isp.digital=want<1 ? 1 : want>4 ? 4 : (float)want;
        isp.zoom=argc>4 ? (float)atof(argv[4]) : 1;
        size_t ow=argc>6 ? (size_t)atoi(argv[5]) : w,oh=argc>6 ? (size_t)atoi(argv[6]) : h;
        fprintf(stderr,"%ux%u, green %.0f, white balance %.2f %.2f, %.0f K, digital %.2f\n",w,h,st.mean[1],isp.wb[0],isp.wb[2],isp_cct(&isp),isp.digital);
        CVPixelBufferRef a=room(ow,oh),b=room(ow,oh);
        NSString *base=[@(argv[1]) stringByDeletingPathExtension];
        if (!coral_gpu_draw(&isp,&f,raw,a)) return 1;
        save(a,[base stringByAppendingString:@"-gpu.png"]);
        by_processor(&isp,&f,raw,b);
        save(b,[base stringByAppendingString:@"-cpu.png"]);
    }
    return 0;
}
