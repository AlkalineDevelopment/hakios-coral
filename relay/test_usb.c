// SPDX-License-Identifier: MIT
// Exercise the command parser and production SHA-256 code inside QEMU.
// The socket pair replaces USB endpoints. This file is never in a phone image.
#include "usb.c"
#include <sys/wait.h>

static void exchange(int fd,const char *request,const char *expected)
{
    char out[64];
    reply(fd,request);
    ssize_t n=read(fd,out,sizeof(out));
    if (n!=(ssize_t)strlen(expected) || memcmp(out,expected,n)) _exit(1);
}

void test_transport(void)
{
    static uint8_t buf[131072];
    static const unsigned char zero_digest[32]={
        0xfa,0x43,0x23,0x9b,0xce,0xe7,0xb9,0x7c,0xa6,0x2f,0x00,0x7c,0xc6,0x84,0x87,0x56,
        0x0a,0x39,0xe1,0x9f,0x74,0xf3,0xdd,0xe7,0x48,0x6d,0xb3,0xf9,0x8d,0xf8,0xe4,0x71
    };
    int pair[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair)) fail("socketpair");
    pid_t child=fork();
    if (child<0) fail("fork");
    if (!child) {
        close(pair[0]);
        int fd=pair[1];
        exchange(fd,"getvar:coral-ram","OKAYv1");
        exchange(fd,"flash:boot","FAILonly the requested RAM file is accepted");
        exchange(fd,"download:00020001","FAILonly the requested RAM file is accepted");
        exchange(fd,"download:00020000","DATA00020000");
        for (int i=0;i<8;i++) if (write(fd,buf,16384)!=16384) _exit(2);
        _exit(0);
    }
    close(pair[1]);
    memset(buf,0xcc,sizeof(buf));
    download(pair[0],pair[0],buf,sizeof(buf));
    close(pair[0]);
    int status;
    if (waitpid(child,&status,0)!=child || status) fail("framing");
    if (!matches(buf,sizeof(buf),zero_digest)) fail("good digest");
    buf[65536]=1;
    if (matches(buf,sizeof(buf),zero_digest)) fail("bad digest");
    dprintf(2,"CORAL USB FRAMING AND SHA256 PASS\n");
}
