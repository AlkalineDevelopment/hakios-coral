#include "../loader/layout.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3) return 2;
    FILE *file = fopen(argv[1], "rb");
    if (!file) return 2;
    void *tree = malloc(FDT_MAX);
    if (!tree) return 2;
    size_t n = fread(tree, 1, FDT_MAX, file);
    if (ferror(file) || fgetc(file) != EOF) return 2;
    fclose(file);
    struct report r;
    bool ok = inspect(tree, n, &r);
    bool timer = ok && r.timer;
    bool storage = ok && r.storage;
    if (argc==3 && !strcmp(argv[2],"lmh")) {
        printf("%d\n",ok && r.lmh);
        free(tree);
        return 0;
    }
    if (argc==3 && !strcmp(argv[2],"fcc")) {
        printf("%d\n",ok && r.fcc);
        free(tree);
        return 0;
    }
    if (argc==3 && !strcmp(argv[2],"skin")) {
        printf("%d\n",ok && r.skin);
        free(tree);
        return 0;
    }
    if (argc==3 && !strcmp(argv[2],"osm")) {
        printf("%d\n",ok && r.osm);
        free(tree);
        return 0;
    }
    if (argc==3 && !strcmp(argv[2],"gauge")) {
        printf("%d\n",ok && r.gauge);
        free(tree);
        return 0;
    }
    if (argc==3 && !strcmp(argv[2],"tsens")) {
        printf("%d %d %d %d\n",ok && r.tsens,
               coral_tsens_allowed(&r,0x51df805e),coral_tsens_allowed(&r,0x414fd0b1),
               coral_tsens_allowed(&r,0x51df804e));
        free(tree);
        return 0;
    }
    if (argc==3 && !strcmp(argv[2],"banks")) {
        const struct bank_plan *p=&r.ram;
        printf("%llu %llu %llu %llu %u %d %d %d\n",
               (unsigned long long)p->low_end,(unsigned long long)p->high_start,
               (unsigned long long)p->high_end,(unsigned long long)p->pools,
               p->mask,p->valid_pools,p->clear,p->ready);
        free(tree);
        return 0;
    }
    if (argc==3) {
        printf("%llu %d %d %d\n",(unsigned long long)r.available,
               ok && r.cpus,ok && r.buttons,ok && r.touch);
        free(tree);
        return 0;
    }
    free(tree);
    printf("accepted=%u banks=%u fixed=%u pools=%u memreserve=%u arena=%u fb=%llx\n",
           ok, r.banks, r.fixed, r.dynamic, r.reserved, r.arena_free,
           (unsigned long long)r.framebuffer);
    if (!ok) return 1;
    if (!timer) return 4;
    if (!storage) return 5;
    return r.arena_free ? 0 : 3;
}
