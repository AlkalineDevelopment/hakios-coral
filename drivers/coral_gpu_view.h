// SPDX-License-Identifier: MIT
// Names of the GPU bring-up steps and the one line about the GPU on the
// panel. Completed values only, no register is read to draw it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Order of the steps. The number and the name go on the panel first.
#define CORAL_GPU_STEPS(X) \
    X(OFF,"OFF") X(TREE,"TREE") X(HEAT,"HEAT SENSORS") X(MEMORY,"CPU MEMORY") \
    X(CLOCKS,"CLOCK STATE") X(RAILS,"COMMAND DB") X(CX,"CX POWER") X(GMU_CLOCK,"GMU CLOCK") \
    X(SMMU,"SMMU STATE") X(GMU_TABLES,"GMU TABLES") X(GMU_POWER,"GMU SEQUENCER") \
    X(GMU_LOAD,"GMU FIRMWARE") X(GMU_START,"GMU START") X(HFI,"GMU MESSAGES") \
    X(GX,"GX POWER") X(GPU_TABLES,"GPU TABLES") X(GPU_SETUP,"GPU REGISTERS") \
    X(SQE,"COMMAND CORE") X(ZAP_INIT,"ZAP METADATA") X(ZAP_MEMORY,"ZAP REGION") \
    X(ZAP_COPY,"ZAP COPY") X(ZAP_START,"ZAP START") X(SECURE,"SECURE MODE") \
    X(FENCE,"BUFFER AND FENCE") X(REACH,"GPU MEMORY") X(SERVICE,"SERVICE") X(READY,"READY")
enum coral_gpu_step {
#define X(id,text) CORAL_STEP_##id,
    CORAL_GPU_STEPS(X)
#undef X
    CORAL_STEP_COUNT
};
static inline const char *coral_gpu_step_name(unsigned step)
{
    static const char *const names[]={
#define X(id,text) text,
        CORAL_GPU_STEPS(X)
#undef X
    };
    return step<CORAL_STEP_COUNT ? names[step] : "?";
}

struct coral_gpu_view {
    uint64_t step_at,withdrawn_at,now;      // Milliseconds since boot
    uint32_t step,failed,detail,mhz,ceiling,resets,deaths;
    bool named,ready,held;
};
enum { CORAL_GPU_ROW=2912, CORAL_GPU_LINE=32, CORAL_GPU_NOTICE_MS=60000, CORAL_GPU_STUCK_MS=60000 };

// At most 25 characters, as the other rows. True for a line in amber.
static inline bool coral_gpu_line(char out[CORAL_GPU_LINE],const struct coral_gpu_view *v)
{
    if (v->withdrawn_at) {
        if (v->ready) snprintf(out,CORAL_GPU_LINE,"METAL OFF BB DIED X%u",v->deaths);
        else snprintf(out,CORAL_GPU_LINE,"METAL OFF GPU STOPPED");
        return true;
    }
    if (v->failed) {
        snprintf(out,CORAL_GPU_LINE,"GPU E%u %s",v->failed,coral_gpu_step_name(v->failed));
        return true;
    }
    if (v->step!=CORAL_STEP_READY) {
        if (v->step) snprintf(out,CORAL_GPU_LINE,"GPU %u %s",v->step,coral_gpu_step_name(v->step));
        else out[0]=0;
        return true;
    }
    snprintf(out,CORAL_GPU_LINE,"%s %u/%u R%u%s",v->named ? "METAL" : "GPU",v->mhz,v->ceiling,v->resets,
             v->held ? " HOT" : "");
    return !v->named || v->held;
}
// The step that failed has a number behind it. It goes on a line of its own.
static inline void coral_gpu_detail(char out[CORAL_GPU_LINE],const struct coral_gpu_view *v)
{
    if (v->failed) snprintf(out,CORAL_GPU_LINE,"GPU DETAIL %08X",v->detail);
    else out[0]=0;
}
// A step that never ended while the other processors still run.
static inline bool coral_gpu_stuck(const struct coral_gpu_view *v)
{
    return v->step && v->step<CORAL_STEP_READY && !v->failed && v->now>v->step_at &&
           v->now-v->step_at>=CORAL_GPU_STUCK_MS;
}
