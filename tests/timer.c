// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdint.h>
static uint32_t test_ppi, test_size;
#define main original_tests
#include "workbench/gic_v3_irq_test.c"
#undef main

int main(int argc, char **argv)
{
    if (argc != 3) return original_tests(argc, argv);
    test_ppi = (uint32_t)strtoul(argv[1], NULL, 0);
    test_size = (uint32_t)strtoul(argv[2], NULL, 0);
    controller(0x1f);
    if (test_ppi < 16 || test_ppi > 31 || test_size != 4) {
        assert(!init() && !gicd_base && !gicr_base && !nwrites);
        assert(strstr(panic_text, "invalid virtual timer"));
    } else {
        assert(init());
        const uint32_t bit = 1u << test_ppi;
        assert((reg32(gicr_mem, 0x20000 + GICR_ISENABLER0) & 0xffff0000u) == bit);
        iar_queue[iar_count++] = test_ppi;
        iar_queue[iar_count++] = test_ppi == 27 ? 19 : 27;
        take_interrupts();
        assert(timer_ticks == 1 && gic_unhandled_count == 1);
        assert(written("ICC_EOIR1_EL1", test_ppi));
        gic_v3_irq_sleep_enter();
        uint8_t *priority = (uint8_t *)gicr_mem + 0x20000 + GICR_IPRIORITYR(test_ppi);
        assert(*priority == GIC_PRIORITY_SLEEP_TIMER);
        gic_v3_irq_sleep_exit();
        assert(*priority == GIC_PRIORITY_DEFAULT);
        gic_v3_irq_cpu_shutdown();
        set32(gicr_mem, 0x20000 + GICR_ISENABLER0, 0);
        assert(init());
        assert(reg32(gicr_mem, 0x20000 + GICR_ISENABLER0) & bit);
    }
    printf("PASS timer INTID %u size %u\n", test_ppi, test_size);
    return 0;
}
