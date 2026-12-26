// SPDX-License-Identifier: APSL-2.0
// Adapted 2026-12-26 from ios-flame patch 0085. See NOTICE.md.
// Private to coral_fts.c. The AP exclusively uses QUP0 SE4 in FIFO mode.
#pragma once
enum {
    SE_STATE=0x40, SE_MCLK=0x48, SE_SEL=0x7c, SE_TX_LEN=0x26c, SE_RX_LEN=0x270,
    SE_CMD=0x600, SE_CTRL=0x604, SE_IRQ=0x610, SE_IRQ_EN=0x614, SE_IRQ_CLR=0x618,
    SE_TX=0x700, SE_RX=0x780, SE_TX_COUNT=0x800, SE_RX_COUNT=0x804, SE_TX_WM=0x80c,
    SE_DONE=1, SE_ABORTED=32, SE_FULL_DUPLEX=3u<<27, SE_NEEDS_TX=1u<<30,
    SE_ERRORS=0x3eu | (3u<<28), SE_WATERMARKS=SE_NEEDS_TX | (3u<<26),
    SE_EVENTS=SE_WATERMARKS | SE_ERRORS | SE_DONE,
};

static uint32_t se_read(unsigned off)
{
    return read32(ft.se,off);
}

static void se_write(unsigned off, uint32_t value)
{
    write32(ft.se,off,value);
}

static bool se_free(void)
{
    return !(se_read(SE_STATE)&0x1001) && !(se_read(SE_RX_COUNT)&0x1ffffff) &&
           !(se_read(SE_TX_COUNT)&0xfffffff);
}

static unsigned se_configure(void)
{
    if (!se_free()) return 60;
    // Disable GSI, interrupt routing and DMA. Use local status polling only.
    se_write(0xe18,0);
    se_write(0xe1c,0);
    se_write(0x644,0);
    se_write(SE_IRQ_CLR,0xffffffff);
    se_write(0x648,0xffffffff);
    se_write(0x258,0);
    se_write(0x28,se_read(0x28)|0x7f);
    se_write(0xe30,se_read(0xe30)|15);
    se_write(0x24,0x7f);
    se_write(0x20,1);
    // SPI mode 0, CS0 active low, no loopback, no CS toggle. XO/4 = 4.8 MHz.
    se_write(0x22c,se_read(0x22c)&~3u);
    se_write(0x250,0);
    se_write(0x224,se_read(0x224)&~1u);
    se_write(0x230,se_read(0x230)&~4u);
    se_write(0x24c,0);
    se_write(SE_SEL,0);
    se_write(SE_MCLK,0x41);
    se_write(0x278,0);
    se_write(0x268,(se_read(0x268)&~0x3ffu)|4u);
    se_write(0x25c,se_read(0x25c)&~1u);
    se_write(0x254,0);
    // Four MSB-first 8-bit words in each 32-bit FIFO entry.
    se_write(0x260,0x7f8fe);
    se_write(0x264,0xffefe);
    se_write(0x284,0x7f8fe);
    se_write(0x288,0xffefe);
    se_write(SE_TX_WM,0);
    se_write(0x810,0);
    se_write(0x814,((ft.report.rx>>16)&63)-2);
    se_write(SE_IRQ_EN,SE_EVENTS);
    if ((se_read(SE_MCLK)&0xfff1)!=0x41 || (se_read(SE_SEL)&7) ||
        (se_read(0x258)&1) || (se_read(0x268)&0x3ff)!=4 || !se_free()) return 61;
    return 0;
}

static unsigned se_stop(unsigned err)
{
    // Do not retry a failed transaction or consume an unbounded FIFO.
    ft.report.status=se_read(SE_STATE);
    se_write(SE_TX_WM,0);
    if (ft.report.status&1) {
        se_write(SE_CTRL,2);
        unsigned us=0;
        for (;us<5000 && !(se_read(SE_IRQ)&SE_ABORTED);++us) delay(1);
        if (us==5000) return 69;
    }
    for (unsigned i=0; i<16 && (se_read(SE_RX_COUNT)&0x1ffffff); ++i)
        (void)se_read(SE_RX);
    se_write(SE_IRQ_CLR,SE_EVENTS);
    return err;
}

// Total size includes the outgoing bytes, dummy byte (for reads), and response.
// There is no userspace command interface. Every transaction fits in 3 words.
static unsigned se_xfer(uint8_t *bytes, unsigned n)
{
    if (!n || n>10 || !se_free()) return 62;
    se_write(SE_IRQ_CLR,SE_EVENTS);
    se_write(SE_TX_LEN,n);
    se_write(SE_RX_LEN,n);
    se_write(SE_TX_WM,1);
    se_write(SE_CMD,SE_FULL_DUPLEX);
    unsigned sent=0, received=0;
    bool done=false;
    for (unsigned us=0; us<15000; ++us) {
        uint32_t irq=se_read(SE_IRQ);
        ft.report.spi_irq=irq;
        if (irq&SE_ERRORS) return se_stop(63);
        if ((irq&SE_NEEDS_TX) && !sent) {
            while (sent<n) {
                uint32_t word=0;
                for (unsigned j=0; j<4 && sent<n; ++j)
                    word|=(uint32_t)bytes[sent++]<<(8*j);
                se_write(SE_TX,word);
            }
            se_write(SE_TX_WM,0);
        }
        unsigned count=se_read(SE_RX_COUNT)&0x1ffffff;
        if (count && (!sent || count>(n-received+3)/4)) return se_stop(64);
        for (unsigned i=0; i<count; ++i) {
            uint32_t word=se_read(SE_RX);
            for (unsigned j=0; j<4 && received<n; ++j)
                bytes[received++]=(uint8_t)(word>>(8*j));
        }
        // DONE can precede the final RX data. Keep it latched in software.
        if (irq&SE_DONE) done=true;
        if (irq&SE_EVENTS) se_write(SE_IRQ_CLR,irq&SE_EVENTS);
        if (done && sent==n && received==n && se_free()) {
            ft.report.packets++;
            delay(10);
            return 0;
        }
        delay(1);
    }
    return se_stop(65);
}

static unsigned read_event(uint8_t ev[8])
{
    uint8_t p[10]={0x87};
    unsigned err=se_xfer(p,sizeof(p));
    if (!err) {
        memcpy(ev,p+2,8);
        if (ev[0]) ft.report.last=ev[0];
    }
    return err;
}

static unsigned read_id(void)
{
    uint8_t p[10]={0xfb,0x20,0,0,0};
    unsigned err=se_xfer(p,sizeof(p));
    if (err) return err;
    // Display chip ID in wire order. Bytes 2 and 3 are left uninterpreted.
    ft.report.id=((unsigned)p[6]<<8)|p[7];
    ft.report.version=((unsigned)p[8]<<8)|p[9];
    return ft.report.id==0x3639 ? 0 : 73;
}
