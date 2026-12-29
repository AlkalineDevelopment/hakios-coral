// Who gets a device, as the inserted libraries see it.
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

static int state,present;
static const char *arguments;
static int fake_sysctl(const char *name,void *out,size_t *size,void *new,size_t length)
{
    (void)new; (void)length;
    if (!strcmp(name,"kern.hakios.coral_metal")) {
        if (!present) { errno=ENOENT; return -1; }
        memcpy(out,&state,4);
        *size=4;
        return 0;
    }
    assert(!strcmp(name,"kern.bootargs") && strlen(arguments)<*size);
    strcpy(out,arguments);
    return 0;
}
#include <sys/sysctl.h>
#define sysctlbyname fake_sysctl
#include "../user/metal.h"

int main(void)
{
    arguments="-v rd=md0 metal_procs=PosterBoard,MercuryPosterExtension coral_osm=2";
    assert(!coral_metal_on() && !coral_metal_for("backboardd"));    // an older kernel
    present=1;
    assert(!coral_metal_on() && !coral_metal_for("PosterBoard"));   // test failed or withdrawn
    state=1;
    assert(coral_metal_on() && coral_metal_for("backboardd") && coral_metal_for("PosterBoard") &&
           coral_metal_for("MercuryPosterExtension"));
    for (const char *const *p=(const char *const[]){"SpringBoard","Poster","PosterBoardX","coral_osm","",NULL};*p;p++)
        assert(!coral_metal_for(*p));
    arguments="metal_procs=";
    assert(coral_metal_for("backboardd") && !coral_metal_for("PosterBoard"));
    arguments="xmetal_procs=PosterBoard metal_procs2=PosterBoard";
    assert(!coral_metal_for("PosterBoard"));
    arguments="  metal_procs=Setup";
    assert(coral_metal_for("Setup"));
    puts("PASS kernel state and program list");
}
