// Host test for user/bluetooth.c: which questions to BlueTool are answered here.
#define CORAL_BLUETOOTH_TEST
#include "../user/bluetooth.c"
#include <assert.h>

static bool in(void) { return true; }
static bool out(void) { return false; }
static xpc_object_t ask(const char *method,const char *script)
{
    xpc_object_t r=xpc_dictionary_create(NULL,NULL,0),a=xpc_dictionary_create(NULL,NULL,0);
    if (method) xpc_dictionary_set_string(r,"kMsgId",method);
    if (script) xpc_dictionary_set_string(a,"script",script);
    xpc_dictionary_set_value(r,"kMsgArgs",a);
    return r;
}
int main(void)
{
    (void)bt_loaded; (void)motion_note; (void)motion_wanted;
    const char *const scripts[]={"boot","init","deepsleep"};
    for (int i=0;i<3;i++) {
        xpc_object_t a=bt_answer(BT_SERVICE,ask("RunBuiltinScript",scripts[i]),in);
        assert(a && xpc_dictionary_get_int64(a,"result")==0 && xpc_dictionary_get_int64(a,"manufacturer")==29);
        assert(!bt_answer(BT_SERVICE,ask("RunBuiltinScript",scripts[i]),out));
        assert(!bt_answer("com.apple.other",ask("RunBuiltinScript",scripts[i]),in));
    }
    assert(!bt_answer(BT_SERVICE,ask("RunBuiltinScript","other"),in));
    assert(!bt_answer(BT_SERVICE,ask("RunBuiltinScript",NULL),in));
    assert(!bt_answer(BT_SERVICE,ask("Other","boot"),in));
    assert(!bt_answer(BT_SERVICE,ask(NULL,"boot"),in));
    assert(!bt_answer(BT_SERVICE,xpc_string_create("boot"),in));
    assert(!bt_answer(BT_SERVICE,NULL,in) && !bt_answer(NULL,ask("RunBuiltinScript","boot"),in));
    puts("bluetooth PASS");
}
