// SPDX-License-Identifier: MIT
// Temporary Linux PID 1. Only RAM and the live device tree are used.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <libfdt.h>
#include <linux/kexec.h>
#include <linux/reboot.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include "layout.h"
#include "usb.h"

#define DATA 0x80080000ul
#define STUB 0x84400000ul
#define TREE 0x84500000ul
static uint8_t tree[FDT_MAX] __attribute__((aligned(4096)));

// arm64 kexec on the Pixel branch clears x0 through x3. Restore the FDT.
static const uint32_t jump[] = {
    0xd2a00000 | ((TREE >> 16) << 5), // movz x0, #0x8450, lsl #16
    0xd2a00001 | ((DATA >> 16) << 5), // movz x1, #0x8008, lsl #16
    0xd61f0020,                       // br x1
};

void step(const char *msg)
{
    int fd=open("/sys/kernel/coral_step",O_WRONLY);
    if (fd>=0) {
        if (write(fd,msg,strlen(msg))<0) perror("coral_step");
        close(fd);
    }
}

_Noreturn void fail(const char *msg)
{
    int saved=errno;
    char text[23];
    snprintf(text,sizeof(text),"FAIL %.12s %d",msg,saved);
    for (char *p=text;*p;p++) if (*p>='a' && *p<='z') *p-=32;
    step(text);
    dprintf(2,"CORAL RELAY stopped: %s (%d)\n",msg,saved);
    sleep(24);
    reboot(RB_AUTOBOOT);
    _exit(1);
}

static size_t live_tree(void)
{
    if (mount("sysfs","/sys","sysfs",MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL)) fail("sysfs");
    step("PID 1 READY");
    int fd=open("/sys/firmware/fdt",O_RDONLY);
    if (fd<0) fail("no FDT");
    size_t n=0;
    while (n<sizeof(tree)) {
        ssize_t got=read(fd,tree+n,sizeof(tree)-n);
        if (got<0) fail("FDT read");
        if (!got) break;
        n+=(size_t)got;
    }
    close(fd);
    if (n<40 || n==sizeof(tree) || fdt_check_full(tree,n)) fail("FDT geometry");
    step("FDT RECEIVED");
    int chosen=fdt_path_offset(tree,"/chosen");
    if (chosen<0) fail("chosen");
    // The Linux root has been unpacked and freed before PID 1. Its old
    // addresses have no meaning in the second kernel.
    const char *props[]={"linux,initrd-start","linux,initrd-end"};
    for (int i=0;i<2;i++) {
        int error=fdt_nop_property(tree,chosen,props[i]);
        if (error && error!=-FDT_ERR_NOTFOUND) fail("retire initrd");
    }
    if (fdt_check_full(tree,n)) fail("modified FDT geometry");
#ifdef RELAY_QEMU
    if (fdt_node_check_compatible(tree,0,"linux,dummy-virt")) fail("not virt");
#else
    struct report r;
    if (!inspect(tree,n,&r) || !r.ram.ready || !r.cpus || !r.timer) fail("Coral map");
#endif
    return n;
}

static struct kexec_segment segment(const void *data, size_t size, uintptr_t address)
{
    return (struct kexec_segment){.buf=data,.bufsz=size,.mem=(void *)address,
        .memsz=(size+4095u)&~(size_t)4095u};
}

#if defined(CORAL_USB) || defined(CORAL_DISK)
static const uint8_t *receive(size_t *length)
{
    struct {
        char magic[8];
        uint64_t size,address;
        unsigned char digest[32];
    } request;
    _Static_assert(sizeof(request)==56,"USB manifest size");
    int manifest=open("/ram.usb",O_RDONLY);
    struct stat info;
    if (manifest<0 || fstat(manifest,&info) || info.st_size!=sizeof(request) ||
        read(manifest,&request,sizeof(request))!=sizeof(request) ||
        memcmp(request.magic,"CORALUSB",8)) fail("manifest");
#ifdef CORAL_DISK
    if (request.address!=CORAL_MD0 || request.size<=0x401000 ||
        request.size>CORAL_MD0_MAX || request.size%16384) fail("disk bounds");
#else
    if (request.size<64 || request.size>IMAGE_MAX || request.address) fail("image bounds");
#endif
    close(manifest);
    *length=request.size;
    return receive_disk(*length,request.digest);
}
#endif

static const uint8_t *payload(size_t *length)
{
#ifdef CORAL_USB
    return receive(length);
#else
    int fd=open("/Image",O_RDONLY);
    struct stat st;
    if (fd<0 || fstat(fd,&st) || st.st_size<64 || st.st_size>IMAGE_MAX) fail("Image size");
    uint8_t *image=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    if (image==MAP_FAILED) fail("map Image");
    close(fd);
    *length=st.st_size;
    return image;
#endif
}

#if defined(CORAL_DISK) || defined(RELAY_QEMU)
// The USB alarm is over and the XNU timer is not armed yet. Keep the
// timeout in a separate task while PID 1 is in the kexec_load syscall.
static pid_t watch_load(void)
{
    pid_t pid=fork();
    if (pid<0) fail("load timer");
    if (pid) return pid;
    for (unsigned t=30; t<=240; t+=30) {
        unsigned left=30;
        while (left) left=sleep(left);
        char text[23];
        snprintf(text,sizeof(text),"LOADING %u S",t);
        step(text);
    }
    step("LOAD TIMEOUT RESET");
    reboot(RB_AUTOBOOT);
    _exit(1);
}

static void stop_watch(pid_t pid)
{
    int status;
    if (kill(pid,SIGKILL)) fail("stop timer");
    pid_t child;
    do child=waitpid(pid,&status,0); while (child<0 && errno==EINTR);
    if (child!=pid || !WIFSIGNALED(status) || WTERMSIG(status)!=SIGKILL)
        fail("load timer");
    dprintf(2,"CORAL LOAD TIMER STOPPED\n");
}
#endif

int main(void)
{
    if (getpid()!=1) return 2;
    dprintf(2,"CORAL RELAY PID 1\n");
    size_t dt_size=live_tree();
    step("BOARD CHECKED");
#ifdef RELAY_QEMU
    extern void test_transport(void);
    test_transport();
#endif
    size_t length=0;
    const uint8_t *image=payload(&length);
    uint64_t header[3];
    memcpy(header,image+8,sizeof(header));
    if (memcmp(image+56,"ARM\x64",4) || header[0]!=0x80000 ||
        header[1]!=length || header[2]!=10) fail("ARM64 header");
#ifdef CORAL_DISK
    size_t bytes=0;
    const uint8_t *disk=receive(&bytes);
    if (bytes<0x400040 || memcmp(disk+32,"NXSB",4) ||
        (memcmp(disk+0x400000,"HAKIOSSPARSE1\0\0",16) &&
         memcmp(disk+0x400000,"CORALSPARSE2\0\0\0",16) &&
         memcmp(disk+0x400000,"CORALSPARSE3\0\0\0",16) &&
         memcmp(disk+0x400000,"CORALSPARSE4\0\0\0",16) &&
         memcmp(disk+0x400000,"CORALSPARSE5\0\0\0",16)))
        fail("disk header");
#elif defined(RELAY_QEMU)
    static const uint8_t disk[16384]={[0]=0xb7,[16383]=0x47};
    const size_t bytes=sizeof(disk);
#endif
    struct kexec_segment parts[]={
        segment(image,length,DATA),segment(tree,dt_size,TREE),
        segment(jump,sizeof(jump),STUB),
#if defined(CORAL_DISK) || defined(RELAY_QEMU)
        segment(disk,bytes,CORAL_MD0),
#endif
    };
    step("LOADING IMAGE");
    const size_t count=sizeof(parts)/sizeof(parts[0]);
#if defined(CORAL_DISK) || defined(RELAY_QEMU)
    pid_t timer=watch_load();
#endif
    long result=syscall(SYS_kexec_load,STUB,count,parts,KEXEC_ARCH_AARCH64);
#if defined(CORAL_DISK) || defined(RELAY_QEMU)
    int saved=errno;
    stop_watch(timer);
    errno=saved;
#endif
    if (result) fail("kexec_load");
    dprintf(2,"CORAL RELAY loaded %zu bytes and %zu FDT bytes\n",length,dt_size);
    step("ENTERING XNU");
    sleep(4);
    reboot(LINUX_REBOOT_CMD_KEXEC);
    fail("kexec reboot");
}
