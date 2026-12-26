#include "../loader/layout.h"
#include <stdio.h>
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
    bool timer = ok && kernel_timer(tree);
    bool storage = ok && storage_node(tree);
    if (argc==3) {
        printf("%llu %d %d %d\n",(unsigned long long)r.available,
               ok && cpu_nodes(tree),ok && button_nodes(tree),ok && touch_nodes(tree));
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
