/* SPDX-License-Identifier: GPL-2.0-or-later
 * The survey forbids all writes and SE access. The engine test permits
 * only a single SE4 clock request and release. The active model validates
 * regulator order, pin states, SPI opcodes and read responses. All virtual.
 */
typedef struct CoralEngine {
    bool probe, enabled, released, active, ready, identified;
    uint32_t tcs[0x600/4], gpio[129][2], regs[0x1000/4], tx[3], rx[3];
    unsigned votes, txpos, rxpos, queries;
    bool scan;
    int64_t started;
    unsigned event;
} CoralEngine;

typedef struct CoralBlock {
    CoralEngine *engine;
    MemoryRegion mem;
    hwaddr base;
    const char *mode;
} CoralBlock;

static void coral_trace(char byte)
{
    FILE *trace = fopen("chip.trace","a");
    g_assert(trace);
    fputc(byte,trace);
    fclose(trace);
}

static void coral_rsc_write(CoralBlock *b, unsigned off, uint32_t v)
{
    CoralEngine *e = b->engine;
    uint32_t *r = e->tcs;
    unsigned slot = !strcmp(b->mode,"slot1");
    unsigned bit = 1u << slot;
    g_assert(e->active && e->gpio[127][0]==512 && !(e->gpio[127][1]&2));
    g_assert(strcmp(b->mode,"conflict"));
    if (off==0) {
        g_assert((v | bit)==0x83);
        r[0]=v;
        return;
    }
    g_assert(!(r[0]&bit));
    if (off==8) {
        g_assert(v==bit);
        r[1]&=~bit;
        return;
    }
    g_assert(off>=slot*0x2a0 && off<slot*0x2a0+0x64);
    off-=slot*0x2a0;
    r+=slot*0x2a0/4;
    if (off==0x14 && v==0x1010000) {
        const uint32_t addr=e->votes==0 ? 0x42100 : 0x41300;
        const uint32_t mv=e->votes==0 ? 1800 : 2856;
        const unsigned order[]={0,8,4}, data[]={mv,7,1};
        g_assert(e->votes<2 && r[4]==7 && r[5]==0x10000 && r[6]==1 && r[7]==7);
        for (unsigned i=0; i<3; ++i) {
            unsigned m=12+5*i;
            g_assert(r[m]==0x10108 && r[m+1]==addr+order[i] && r[m+2]==data[i]);
            r[m+3]=0x10100;
        }
        coral_trace(e->votes ? 'A' : 'D');
        ++e->votes;
        if (strcmp(b->mode,"stale")) e->tcs[1]|=bit;
    } else {
        g_assert((off==0x10 || off==0x1c) ? (v==0 || v==7) :
                 off==0x14 ? (v==0 || v==0x10000) :
                 (off>=0x30 && (off-0x30)%20<12 && !r[7]));
    }
    r[off/4]=v;
}

/* Inject real wire-format packets, not devfs records. RGB output has to
 * travel via SPI, XNU, the input queue, PID 1 and the IOSurface swap. */
static void coral_contact(CoralBlock *b)
{
    CoralEngine *e=b->engine;
    static const struct { unsigned kind, finger, x, y; } track[] = {
        {0x1f,0,320,1050}, {0x33,0,0,0},
        {0x13,1,290,1460}, {0x27,1,375,1570}, {0x23,1,520,1700},
        {0x2b,1,655,1500}, {0x2f,1,790,1320}, {0x23,1,945,1110},
        {0x23,1,1090,955}, {0x37,1,0,0},
    };
    if (!strcmp(b->mode,"quiet")) return;
    if (!strcmp(b->mode,"lost")) {
        e->rx[0]=0x00f30000;
        coral_trace('E');
        return;
    }
    if (e->event>=ARRAY_SIZE(track)) return;
    if (!strcmp(b->mode,"tap") && e->event>=2) return;
    int64_t elapsed=qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL)-e->started;
    if (elapsed<9800+e->event*120) return;
    unsigned i=e->event++, x=track[i].x, y=track[i].y;
    e->rx[0]=(track[i].kind<<16) | ((1u+(track[i].finger<<4))<<24);
    e->rx[1]=(x&255) | (((x>>8)|((y&15)<<4))<<8) | ((y>>4)<<16) | (50u<<24);
    coral_trace("dudmmmmmmu"[i]);
}

static void coral_spi_reply(CoralBlock *b)
{
    CoralEngine *e=b->engine;
    uint32_t *s=e->regs;
    g_assert(e->votes==2 && (e->gpio[127][1]&2));
    unsigned n=s[0x26c/4];
    g_assert((n==3 || n==10) && s[0x270/4]==n && s[0x48/4]==0x41);
    g_assert(s[0x260/4]==0x7f8fe && s[0x264/4]==0xffefe && s[0x268/4]==4);
    g_assert(s[0x284/4]==0x7f8fe && s[0x288/4]==0xffefe && !s[0x258/4]);
    for (int p=51; p<=54; ++p) g_assert(e->gpio[p][0]==0x84);
    g_assert(e->tx[1]==0 && e->tx[2]==0);
    memset(e->rx,0,sizeof(e->rx));
    if (n==3) {
        g_assert(e->identified && !e->scan && e->tx[0]==0xff00a0);
        g_assert(!strcmp(b->mode,"swipe") || !strcmp(b->mode,"quiet") ||
                 !strcmp(b->mode,"tap") || !strcmp(b->mode,"lost"));
        e->scan=true;
        e->started=qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL);
        coral_trace('S');
    } else if (e->scan) {
        g_assert(e->tx[0]==0x87);
        coral_contact(b);
    } else if (e->tx[0]==0x87) {
        g_assert(!e->identified);
        if (!strcmp(b->mode,"silent")) {
            e->rx[0]=0;
        } else if (e->queries==1) {
            e->rx[0]=(!strcmp(b->mode,"fault") ? 0xf3 : 3)<<16;
            e->ready=true;
            coral_trace('R');
        }
        ++e->queries;
    } else {
        g_assert(e->ready && !e->identified && e->tx[0]==0x20fb);
        e->identified=true;
        e->rx[1]=!strcmp(b->mode,"other") ? 0x35360000 : 0x39360000;
        e->rx[2]=0x3412;
        coral_trace('I');
    }
    s[0x40/4]=0;
    s[0x610/4]=1;
    s[0x804/4]=(n+3)/4;
    e->rxpos=0;
    e->txpos=0;
}

static uint32_t coral_spi_read(CoralBlock *b, unsigned off)
{
    CoralEngine *e=b->engine;
    uint32_t *s=e->regs;
    g_assert(e->active && off<0x1000);
    switch (off) {
    case 0x780:
        g_assert(s[0x804/4] && e->rxpos<3);
        s[0x804/4]--;
        return e->rx[e->rxpos++];
    case 0x28: case 0xe30: case 0x22c: case 0x224: case 0x230: case 0x268:
    case 0x25c: case 0x48: case 0x7c: case 0x258: case 0x610:
    case 0x40: case 0x800: case 0x804: return s[off/4];
    default: g_assert_not_reached();
    }
}

static void coral_spi_write(CoralBlock *b, unsigned off, uint32_t v)
{
    CoralEngine *e=b->engine;
    uint32_t *s=e->regs;
    g_assert(e->active && e->votes==2 && off<0x1000);
    switch (off) {
    case 0x600:
        g_assert(s[0x80c/4]==1 && v==(3<<27) && !s[0x40/4] && !s[0x804/4]);
        s[0x40/4]=1;
        s[0x610/4]=!strcmp(b->mode,"stall") ? 0 : 1u<<30;
        break;
    case 0x604:
        g_assert(v==2 && !strcmp(b->mode,"stall"));
        s[0x610/4]=32;
        s[0x40/4]=0;
        coral_trace('X');
        break;
    case 0x700:
        g_assert(e->txpos<3 && s[0x40/4]);
        e->tx[e->txpos++]=v;
        if (e->txpos==(s[0x26c/4]+3)/4) coral_spi_reply(b);
        break;
    case 0x618: s[0x610/4]&=~v; break;
    case 0xe18: case 0xe1c: case 0x644: case 0x258: case 0x22c:
    case 0x250: case 0x224: case 0x230: case 0x24c: case 0x7c:
    case 0x278: case 0x25c: case 0x254: case 0x810:
        g_assert(!v);
        break;
    case 0x648: case 0x28: case 0xe30: case 0x24: case 0x20: case 0x48:
    case 0x268: case 0x260: case 0x264: case 0x284: case 0x288: case 0x80c:
    case 0x814: case 0x614: case 0x26c: case 0x270: break;
    default: g_assert_not_reached();
    }
    s[off/4]=v;
}

static void coral_pin_write(CoralBlock *b, unsigned off, uint32_t v)
{
    CoralEngine *e=b->engine;
    unsigned pin=off/4096, word=(off%4096)/4;
    g_assert(e->active && word<2);
    if (pin>=51 && pin<=54) {
        g_assert(!word && (!v || (v==0x84 && e->votes==2)));
    } else if (pin==122) {
        g_assert(!word && !v);
    } else {
        g_assert(pin>=126 && pin<=128);
        g_assert(!v || (word ? (v==2 && pin==127 && e->votes==2) : v==512));
    }
    e->gpio[pin][word]=v;
}

static uint64_t coral_block_read(void *opaque, hwaddr off, unsigned size)
{
    CoralBlock *b = opaque;
    hwaddr pa = b->base + off;
    g_assert(size == 4 && strcmp(b->mode, "stop"));
    CoralEngine *e = b->engine;
    if (e->probe) {
        if (e->active && b->base==0x18220000 && off>=0xd00) {
            g_assert(off<0xd00+0x540);
            return e->tcs[(off-0xd00)/4];
        }
        if (b->base == 0x890000) {
            if (e->active) {
                g_assert(e->enabled);
                switch (off) {
                case 0x64: return 0;
                case 0x68: return 0x100;
                case 0xe24: return 0x20102964;
                case 0xe28: return 0x20104900;
                default: return coral_spi_read(b,off);
                }
            }
            g_assert(e->enabled && strcmp(b->mode,"halted"));
            switch (off) {
            case 0x40: return !strcmp(b->mode,"busy");
            case 0x64: return 0;
            case 0x68: return !strcmp(b->mode,"wrong") ? 0x231 : 0x131;
            case 0xe24: case 0xe28: return 0x20100000;
            case 0x800: case 0x804: return 0;
            default: g_assert_not_reached();
            }
        }
        switch (pa) {
        case 0x00117004: if (e->active) return 0; break;
        case 0x0015200c: return 0x800003c0u | (e->enabled ? 0x4000 : 0);
        case 0x00117604: if (e->active && e->enabled) return 0; return e->enabled && strcmp(b->mode,"halted") ? 1 : 0x80000000;
        case 0x0011761c: return 0x21;
        case 0x18220000: return 0x10700;
        case 0x1822000c: return 0x800c8104;
        case 0x0c3f0010: return 0x1148;
        case 0x85f200a0: return !strcmp(b->mode,"foreign") ? 0x42200 : 0x42100;
        case 0x85f200b8: return 0x41300;
        }
        if (b->base == 0x03d00000) {
            unsigned pin = off / 4096;
            if (e->active) {
                g_assert(pin<=128 && off%4096<=4);
                return e->gpio[pin][(off%4096)/4];
            }
            g_assert(!(off % 4096) && ((pin >= 51 && pin <= 54) || pin == 122 ||
                                       (pin >= 126 && pin <= 128)));
            return !strcmp(b->mode,"mux") && pin == 51 ? 4 : 0;
        }
    }
    switch (pa) {
    case 0x0015200c: return 0x3c0;
    case 0x00117004: return 1;
    case 0x00117008: return 0x80000002;
    case 0x00117604: return 0x80000000;
    case 0x0011761c: return 1;
    case 0x00117624: return 1;
    case 0x18220000: return 0x00020001;
    case 0x1822000c: return 0x80008000;
    case 0x18220d18: return 1;
    case 0x0c3f000c: return !strcmp(b->mode,"range") ? 0x85f38000 : 0x85f20000;
    case 0x0c3f0010: return 0x20000;
    case 0x85f20000: return 1;
    case 0x85f20004: return 0x0c0330db;
    case 0x85f20008: return 4;
    case 0x85f2000c: return 2 << 16;
    case 0x85f20018:
    case 0x85f2001c:
    case 0x85f2008c:
    case 0x85f200a4:
    case 0x85f200bc: return 0;
    case 0x85f20090:
    case 0x85f200a8: return 0x616f646c;
    case 0x85f20094: return 0x3431;
    case 0x85f200ac: return !strcmp(b->mode,"duplicate") ? 0x3431 : 0x3731;
    case 0x85f200a0: return 0x40300;
    case 0x85f200b8: return 0x40330;
    }
    if (b->base == 0x03d00000 && (off % 4096 == 0 || off % 4096 == 4)) {
        unsigned pin = off / 4096;
        bool io = off & 4;
        switch (pin) {
        case 51: case 52: case 53: case 54: return io ? 0 : 4;
        case 122: return io ? 1 : 0;
        case 126: case 128: return io ? 0 : 512;
        case 127: return io ? 3 : 512;
        }
    }
    g_assert_not_reached();
}

static void coral_block_write(void *opaque, hwaddr off, uint64_t val, unsigned size)
{
    CoralBlock *b = opaque;
    CoralEngine *e = b->engine;
    g_assert(e->probe && size == 4 && !e->released);
    if (e->active && e->enabled) {
        switch (b->base) {
        case 0x18220000:
            g_assert(off>=0xd00);
            coral_rsc_write(b,off-0xd00,val);
            return;
        case 0x03d00000: coral_pin_write(b,off,val); return;
        case 0x890000: coral_spi_write(b,off,val); return;
        }
        for (unsigned i=0; i<129; ++i) {
            g_assert(!e->gpio[i][0] && !e->gpio[i][1]);
        }
        if (strcmp(b->mode,"stale")) {
            g_assert(e->tcs[0]==0x83 && e->tcs[1]==0x80);
            if (e->votes) {
                unsigned base=!strcmp(b->mode,"slot1") ? 0x2a0/4 : 0;
                for (unsigned i=0; i<3; ++i) {
                    unsigned m=base+12+5*i;
                    g_assert(e->tcs[m]==0x88 && !e->tcs[m+1] && !e->tcs[m+2]);
                }
                g_assert(!e->tcs[base+4] && !e->tcs[base+5] && !e->tcs[base+7]);
            }
        }
    }
    g_assert(b->base+off==0x15200c);
    g_assert(val == (e->enabled ? 0x800003c0u : 0x800043c0u));
    e->released = e->enabled;
    e->enabled = !e->enabled;
    fprintf(stderr,"Coral test SE4 clock %s\n",e->enabled ? "voted" : "released");
    FILE *trace = fopen("clock.trace","a");
    g_assert(trace);
    fputc(e->enabled ? '+' : '-',trace);
    fclose(trace);
}

static const MemoryRegionOps coral_block_ops = {
    .read = coral_block_read,
    .write = coral_block_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void coral_touch_map(Object *dev, const char *mode)
{
    static const struct { hwaddr base, size; } map[] = {
        { 0x00100000, 0x1f0000 }, { 0x00890000, 0x4000 },
        { 0x03d00000, 0x90000 }, { 0x0c3f0000, 0x1000 },
        { 0x18220000, 0x4000 }, { 0x85f20000, 0x20000 }
    };
    CoralEngine *e = g_new0(CoralEngine, 1);
    e->active = !strcmp(mode,"swipe") || !strcmp(mode,"tap") ||
                !strcmp(mode,"quiet") || !strcmp(mode,"lost") ||
                !strcmp(mode,"ftm5") || !strcmp(mode,"other") ||
                !strcmp(mode,"conflict") || !strcmp(mode,"stale") ||
                !strcmp(mode,"slot1") || !strcmp(mode,"fault") ||
                !strcmp(mode,"stall") || !strcmp(mode,"silent");
    if (e->active) {
        e->tcs[0]=0x83;
        e->tcs[1]=0x80;
        for (unsigned t=0; t<2; ++t) {
            unsigned base=t*0x2a0/4;
            e->tcs[base+6]=1;
            for (unsigned i=0; i<3; ++i) e->tcs[base+12+5*i]=0x88;
        }
        if (!strcmp(mode,"slot1")) e->tcs[4]=7;
        if (!strcmp(mode,"conflict")) {
            e->tcs[0x2a0/4+7]=1;
            e->tcs[0x2a0/4+13]=0x41308;
        }
    }
    e->probe = e->active || !strcmp(mode, "se4") || !strcmp(mode, "busy") ||
               !strcmp(mode, "wrong") || !strcmp(mode, "halted") ||
               !strcmp(mode, "foreign") || !strcmp(mode, "mux");
    for (unsigned i = 0; i < ARRAY_SIZE(map); i++) {
        CoralBlock *b = g_new0(CoralBlock, 1);
        b->engine = e;
        b->base = map[i].base;
        b->mode = mode;
        memory_region_init_io(&b->mem, dev, &coral_block_ops, b, "coral-touch", map[i].size);
        memory_region_add_subregion_overlap(get_system_memory(), b->base, &b->mem, 2);
    }
}
