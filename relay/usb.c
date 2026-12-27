// SPDX-License-Identifier: MIT
// A temporary USB bulk transport. Only one host-specified file, identified
// in the local build manifest, can be accepted. No storage operations.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/if_alg.h>
#include <linux/usb/functionfs.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "usb.h"

#define GADGET "/config/usb_gadget/coral"
#define PAK __attribute__((packed))
struct PAK config {
    struct usb_interface_descriptor interface;
    struct usb_endpoint_descriptor_no_audio out, in;
};

#define INTF { .bLength=USB_DT_INTERFACE_SIZE, .bDescriptorType=USB_DT_INTERFACE, \
    .bNumEndpoints=2, .bInterfaceClass=USB_CLASS_VENDOR_SPEC, \
    .bInterfaceSubClass=0x42, .bInterfaceProtocol=3, .iInterface=1 }
#define BULK(addr, packet) { .bLength=USB_DT_ENDPOINT_SIZE, .bDescriptorType=USB_DT_ENDPOINT, \
    .bEndpointAddress=(addr), .bmAttributes=USB_ENDPOINT_XFER_BULK, .wMaxPacketSize=(packet) }
#define SS_COMP { .bLength=USB_DT_SS_EP_COMP_SIZE, .bDescriptorType=USB_DT_SS_ENDPOINT_COMP, \
    .bMaxBurst=3 }

// Arm64 little endian. FunctionFS assigns endpoint numbers on each controller.
static const struct PAK {
    struct usb_functionfs_descs_head_v2 head;
    uint32_t fs_count, hs_count, ss_count;
    struct config fs, hs;
    struct usb_interface_descriptor ss;
    struct usb_endpoint_descriptor_no_audio out;
    struct usb_ss_ep_comp_descriptor out_comp;
    struct usb_endpoint_descriptor_no_audio in;
    struct usb_ss_ep_comp_descriptor in_comp;
} descriptors = {
    .head={FUNCTIONFS_DESCRIPTORS_MAGIC_V2,sizeof(descriptors),
        FUNCTIONFS_HAS_FS_DESC|FUNCTIONFS_HAS_HS_DESC|FUNCTIONFS_HAS_SS_DESC},
    .fs_count=3,.hs_count=3,.ss_count=5,
    .fs={INTF,BULK(1,64),BULK(0x81,64)},
    .hs={INTF,BULK(1,512),BULK(0x81,512)},
    .ss=INTF,.out=BULK(1,1024),.out_comp=SS_COMP,.in=BULK(0x81,1024),.in_comp=SS_COMP
};

static const struct PAK {
    struct usb_functionfs_strings_head head;
    uint16_t lang;
    char text[sizeof("Coral RAM")];
} strings = {
    .head={FUNCTIONFS_STRINGS_MAGIC,sizeof(strings),1,1},
    .lang=0x409,.text="Coral RAM"
};

static void set_value(const char *name,const char *value)
{
    int fd=open(name,O_WRONLY);
    if (fd<0 || write(fd,value,strlen(value))!=(ssize_t)strlen(value)) fail(name);
    close(fd);
}

static void directory(const char *name)
{
    if (mkdir(name,0700)) fail(name);
}

static void timeout(int sig)
{
    (void)sig;
    reboot(RB_AUTOBOOT);
    _exit(1);
}

static int configure(int *out,int *in)
{
    if (mount("configfs","/config","configfs",MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL))
        fail("configfs");
    directory(GADGET);
    if (chdir(GADGET)) fail("gadget");
    set_value("idVendor","0x18d1");
    set_value("idProduct","0x4ee0");
    directory("strings/0x409");
    set_value("strings/0x409/serialnumber","coralram");
    set_value("strings/0x409/manufacturer","Coral");
    set_value("strings/0x409/product","RAM relay");
    directory("configs/c.1");
    directory("configs/c.1/strings/0x409");
    set_value("configs/c.1/strings/0x409/configuration","RAM");
    directory("functions/ffs.fastboot");
    if (mount("fastboot","/usb","functionfs",MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL))
        fail("functionfs");
    int ep=open("/usb/ep0",O_RDWR);
    if (ep<0 || write(ep,&descriptors,sizeof(descriptors))!=sizeof(descriptors) ||
        write(ep,&strings,sizeof(strings))!=sizeof(strings)) fail("descriptors");
    *out=open("/usb/ep1",O_RDONLY);
    *in=open("/usb/ep2",O_WRONLY);
    if (*out<0 || *in<0) fail("endpoints");
    if (symlink(GADGET "/functions/ffs.fastboot","configs/c.1/f1")) fail("link");
    step("WAITING FOR UDC");
    for (int i=0;i<100 && access("/sys/class/udc/a600000.dwc3",F_OK);i++) usleep(100000);
    if (access("/sys/class/udc/a600000.dwc3",F_OK)) fail("no UDC");
    set_value("UDC","a600000.dwc3");
    step("USB CONNECT");
    return ep;
}

static void reply(int fd,const char *str)
{
    size_t n=strlen(str);
    if (write(fd,str,n)!=(ssize_t)n) fail("USB reply");
}

static void download(int out,int in,uint8_t *buf,size_t length)
{
    char response[32],cmd[65],expected[32];
    snprintf(expected,sizeof(expected),"download:%08x",(unsigned)length);
    for (;;) {
        ssize_t n=read(out,cmd,sizeof(cmd)-1);
        if (n<=0) fail("USB command");
        cmd[n]=0;
        if ((size_t)n!=strlen(cmd)) fail("USB format");
        if (!strcmp(cmd,expected)) break;
        if (!strcmp(cmd,"getvar:max-download-size")) {
            snprintf(response,sizeof(response),"OKAY0x%08x",(unsigned)length);
            reply(in,response);
        } else if (!strcmp(cmd,"getvar:product")) reply(in,"OKAYcoral");
        else if (!strcmp(cmd,"getvar:version")) reply(in,"OKAY0.4");
        else if (!strcmp(cmd,"getvar:serialno")) reply(in,"OKAYcoralram");
        else if (!strcmp(cmd,"getvar:coral-ram")) reply(in,"OKAYv1");
        else reply(in,"FAILonly the requested RAM file is accepted");
    }
    snprintf(response,sizeof(response),"DATA%08x",(unsigned)length);
    reply(in,response);
    step("RECEIVING");
    size_t done=0;
    while (done<length) {
        size_t want=length-done;
        if (want>65536) want=65536;
        ssize_t n=read(out,buf+done,want);
        if (n<=0 || (size_t)n>want) fail("USB read");
        done+=(size_t)n;
    }
}

// Use the kernel's SHA-256 implementation. The digest belongs to the
// initramfs, never to the host USB command.
static int matches(const uint8_t *data,size_t size,const unsigned char digest[32])
{
    const struct sockaddr_alg address={
        .salg_family=AF_ALG, .salg_type="hash", .salg_name="sha256"
    };
    int fd=socket(AF_ALG,SOCK_SEQPACKET,0);
    if (fd<0 || bind(fd,(const struct sockaddr *)&address,sizeof(address))) fail("SHA socket");
    int op=accept(fd,NULL,NULL);
    if (op<0) fail("SHA open");
    while (size) {
        size_t chunk=size>65536 ? 65536 : size;
        if (send(op,data,chunk,size>chunk ? MSG_MORE : 0)!=(ssize_t)chunk) fail("SHA send");
        data+=chunk;
        size-=chunk;
    }
    unsigned char actual[32];
    if (read(op,actual,sizeof(actual))!=sizeof(actual)) fail("SHA read");
    close(op);
    close(fd);
    return !memcmp(actual,digest,sizeof(actual));
}

void *receive_disk(size_t size,const unsigned char digest[32])
{
    struct sigaction action={.sa_handler=timeout};
    if (sigaction(SIGALRM,&action,NULL)) fail("timer");
    alarm(210);
    int in,out;
    uint8_t *data=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_PRIVATE,-1,0);
    if (data==MAP_FAILED) fail("USB RAM");
    int ep=configure(&out,&in);
    for (;;) {
        struct usb_functionfs_event event;
        if (read(ep,&event,sizeof(event))!=sizeof(event)) fail("USB event");
        if (event.type==FUNCTIONFS_ENABLE) break;
        if (event.type==FUNCTIONFS_SETUP || event.type==FUNCTIONFS_UNBIND) fail("USB setup");
    }
    step("USB READY");
    download(out,in,data,size);
    step("CHECK SHA256");
    if (!matches(data,size,digest)) {
        reply(in,"FAILwrong RAM file");
        fail("USB digest");
    }
    reply(in,"OKAY");
    step("SHA256 OK");
    sleep(1);
    set_value("UDC","\n");
    close(out);
    close(in);
    close(ep);
    alarm(0);
    return data;
}
