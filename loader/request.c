// SPDX-License-Identifier: MIT
#include "request.h"
#include <string.h>

static bool valid_addresses(uintptr_t cmd, uintptr_t data)
{
    return cmd && data && cmd <= UINT32_MAX-sizeof(struct ucd) && data <= UINT32_MAX-GPT_BLOCK &&
           !(cmd & 127u) && !(data & 4095u) &&
           (cmd+sizeof(struct ucd) <= data || data+GPT_BLOCK <= cmd);
}

bool prepare_request(struct trd *tr, struct ucd *uc, unsigned step, uintptr_t cmd, uintptr_t data)
{
    memset(tr, 0, sizeof(*tr));
    memset(uc, 0, sizeof(*uc));
    if (step > LAST_STEP || !valid_addresses(cmd, data)) return false;
    uint32_t bytes = step == 0 ? 0 : step == 1 ? 8 : GPT_BLOCK;
    tr->control = (1u<<28) | (1u<<24) | (bytes ? 2u<<25 : 0);
    tr->status = 15;
    tr->ucd_lo = (uint32_t)cmd;
    tr->response = (128u<<16) | 128u;
    uint8_t *p = uc->command;
    p[0] = 1;
    p[3] = (uint8_t)(step+1);
    if (bytes) {
        tr->prdt = (256u<<16) | 1;
        uc->data_lo = (uint32_t)data;
        uc->last_byte = bytes-1;
        p[1] = 0x40;
        p[14] = (uint8_t)(bytes >> 8);
        p[15] = (uint8_t)bytes;
        p[16] = step == 1 ? 0x25 : 0x28;
        if (step >= 2) {
            uint32_t lba=step-1;
#if defined(CORAL_UFS_DRIVER) && CORAL_UFS_DRIVER
            if (step>=4) lba=CORAL_UFS_LAST-(step-4);
#endif
            p[18]=(uint8_t)(lba>>24);
            p[19]=(uint8_t)(lba>>16);
            p[20]=(uint8_t)(lba>>8);
            p[21]=(uint8_t)lba;
            p[24] = 1;
        }
    }
    return true;
}

// Recheck actual DMA memory independently before ringing the doorbell.
// Every unspecified input, including the LUN, must be zero.
bool permitted(const volatile struct trd *tr, const volatile struct ucd *uc,
               unsigned step, uintptr_t cmd, uintptr_t data)
{
    if (!valid_addresses(cmd,data) || step > LAST_STEP) return false;
    const volatile uint8_t *p = uc->command;
    if (tr->control != (step ? 0x15000000U : 0x11000000U) || tr->reserved || tr->status != 15 ||
        tr->reserved2 || tr->ucd_lo != cmd || tr->ucd_hi || tr->response != 0x00800080U ||
        tr->prdt != (step ? 0x01000001U : 0) || uc->data_lo != (step ? data : 0) ||
        uc->data_hi || uc->reserved || uc->last_byte != (step >= 2 ? 4095u : step ? 7u : 0) ||
        p[0] != 1 || p[1] != (step ? 0x40 : 0) || p[2] || p[3] != step+1) return false;
    for (unsigned i=4; i<512; i++)
        if (i != 14 && i != 15 && i != 16 && (i < 18 || i > 21) && i != 24 && p[i]) return false;
    uint32_t media=(uint32_t)p[18]<<24 | (uint32_t)p[19]<<16 | (uint32_t)p[20]<<8 | p[21];
#if defined(CORAL_UFS_DRIVER) && CORAL_UFS_DRIVER
    if (step>=4)
        return p[14]==16 && !p[15] && p[16]==0x28 && p[24]==1 &&
               media>=CORAL_UFS_LAST-4 && media<=CORAL_UFS_LAST &&
               CORAL_UFS_LAST-media==step-4;
#endif
    if (media>5) return false;
    if (!step) return !p[14] && !p[15] && !p[16] && !p[21] && !p[24];
    if (step == 1) return !p[14] && p[15]==8 && p[16]==0x25 && !p[21] && !p[24];
    return p[14]==16 && !p[15] && p[16]==0x28 && p[21]==step-1 && p[21] <= 5 && p[24]==1;
}

static uint32_t tagged_result(const struct trd *tr,const struct ucd *uc,unsigned tag,bool ready)
{
    if (tr->status & 255) return 0x100 + (tr->status & 255);
    const uint8_t *p = uc->response;
    if (p[0] != 0x21 || p[2] || p[3] != tag || p[6] > 1) return 15;
    // Some targets report both a failed UPIU and a SCSI CHECK CONDITION.
    // Only the initial readiness check may retry on a valid UNIT ATTENTION.
    unsigned segment = p[10]*256u + p[11], sense = p[32]*256u + p[33];
    if (ready && p[7] == 2 && sense >= 3 && segment == sense+2 && segment <= 480) {
        unsigned format = p[34] & 0x7f;
        if (((format == 0x70 || format == 0x71) && (p[36] & 15) == 6) ||
            ((format == 0x72 || format == 0x73) && (p[35] & 15) == 6))
            return UNIT_ATTENTION;
    }
    if (p[7]) return 0x200 + p[7];
    if (p[6] || (segment && (segment != 2 || sense))) return 15;
    if ((p[1] & 0x60) || p[12] || p[13] || p[14] || p[15]) return 16;
    return 0;
}

uint32_t completion(const struct trd *tr, const struct ucd *uc, unsigned step)
{
    if (step>LAST_STEP) return 15;
    return tagged_result(tr,uc,step+1,step==0);
}

#if defined(CORAL_DSU) && CORAL_DSU
uint32_t coral_slot_completion(const struct trd *tr,const struct ucd *uc,unsigned slot)
{
    if (!slot || slot>31) return 15;
    return tagged_result(tr,uc,slot,false);
}
#endif
