// SPDX-License-Identifier: MIT
// The slider's library against stand-ins of CoreBrightness's two classes, with
// what iOS 27's backboardd hands them, and a kernel that is five variables.
#import <Foundation/Foundation.h>
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <string.h>

static int level=500,automatic,shown=500;
static const char *arguments="-v adsp=1";
int fake_sysctl(const char *name,void *old,size_t *size,void *new,size_t length)
{
    (void)length;
    const char *text=!strcmp(name,"hw.backlight.backend") ? "dcs" : !strcmp(name,"kern.bootargs") ? arguments : NULL;
    if (text) { assert(*size>strlen(text)); strcpy(old,text); return 0; }
    int *v=!strcmp(name,"hw.backlight.level") ? &level : !strcmp(name,"hw.backlight.auto") ? &automatic :
           !strcmp(name,"hw.backlight.shown") ? &shown : NULL;
    if (!v) { errno=ENOENT; return -1; }
    if (new) *v=*(int *)new;
    if (old) *(int *)old=*v;
    return 0;
}

static unsigned passed;
@interface BrightnessSystem : NSObject
- (BOOL)setProperty:(id)value forKey:(id)key;
- (id)copyPropertyForKey:(id)key;
@end
@implementation BrightnessSystem
- (BOOL)setProperty:(id)value forKey:(id)key { (void)value; (void)key; passed++; return YES; }
- (id)copyPropertyForKey:(id)key { (void)key; return @"theirs"; }
@end
@interface BrightnessSystemClient : BrightnessSystem
@end
@implementation BrightnessSystemClient
- (BOOL)setProperty:(id)value forKey:(id)key { (void)value; (void)key; passed++; return YES; }
- (id)copyPropertyForKey:(id)key { (void)key; return @"theirs"; }
@end

int main(void)
{
    @autoreleasepool {
        for (Class c in @[[BrightnessSystem class],[BrightnessSystemClient class]]) {
            BrightnessSystem *b=[c new];
            const struct { id value,key; int want; } sent[]={
                {@{@"Brightness":@0.25f,@"Commit":@YES,@"CommitType":@1},@"DisplayBrightness",250},
                {@{@"Brightness":@0.8f,@"Commit":@NO,@"CommitType":@0},@"DisplayInitialBrightness",800},
                {@0.4f,@"DisplayBrightness",400},{@{@"Brightness":@7},@"DisplayBrightness",1000},
                {@{@"Commit":@YES},@"DisplayBrightness",1000},{@{@"Brightness":@"x"},@"DisplayBrightness",1000},
                {@{@"Brightness":@(NAN)},@"DisplayBrightness",1000},{@"x",@"DisplayBrightness",1000},
                {@0.1f,@"DisplayBrightnessFactor",1000},{@{@"Brightness":@0},@"DisplayBrightness",0},
            };
            for (unsigned i=0;i<sizeof(sent)/sizeof(*sent);i++) {
                passed=0;
                assert([b setProperty:sent[i].value forKey:sent[i].key] && passed==1 && level==sent[i].want);
            }
            level=300; shown=700; automatic=0; arguments="-v adsp=1";
            assert([b setProperty:@YES forKey:@"DisplayBrightnessAuto"] && !automatic);
            assert([[b copyPropertyForKey:@"DisplayBrightnessAuto"] isEqual:@"theirs"]);
            assert(fabsf([[b copyPropertyForKey:@"DisplayBrightness"] floatValue]-0.3f)<1e-4f);
            assert([[b copyPropertyForKey:@"CBBrightnessControlAvailable"] boolValue]);
            assert(![[b copyPropertyForKey:@"CBAutoBrightnessAvailable"] boolValue]);
            arguments="-v adsp=1 sensors=1 fb_hz=90";
            assert([[b copyPropertyForKey:@"CBAutoBrightnessAvailable"] boolValue]);
            assert([b setProperty:@YES forKey:@"DisplayBrightnessAuto"] && automatic==1);
            assert([[b copyPropertyForKey:@"DisplayBrightnessAuto"] boolValue]);
            assert(fabsf([[b copyPropertyForKey:@"DisplayBrightness"] floatValue]-0.7f)<1e-4f);
            assert([[b copyPropertyForKey:@"EcoMode"] isEqual:@"theirs"]);
        }
    }
    puts("brightness PASS");
}
