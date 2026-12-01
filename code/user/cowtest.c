#include <stdio.h>
#include <ulib.h>

static volatile int initialized_data = 17;
static volatile int zero_initialized_data;
static volatile int wait_result;

int
main(void)
{
    volatile int stack_data = 23;
    int code;

    int pid = fork();
    assert(pid >= 0);
    if (pid == 0)
    {
        assert(initialized_data == 17);
        assert(zero_initialized_data == 0);
        assert(stack_data == 23);
        initialized_data = 31;
        zero_initialized_data = 37;
        stack_data = 41;

        int grandchild = fork();
        assert(grandchild >= 0);
        if (grandchild == 0)
        {
            assert(initialized_data == 31);
            assert(zero_initialized_data == 37);
            assert(stack_data == 41);
            initialized_data = 53;
            exit(0x55);
        }

        assert(waitpid(grandchild, &code) == 0 && code == 0x55);
        assert(initialized_data == 31);
        assert(zero_initialized_data == 37);
        assert(stack_data == 41);
        exit(0xC0);
    }

    assert(initialized_data == 17);
    assert(zero_initialized_data == 0);
    assert(stack_data == 23);
    assert(waitpid(pid, (int *)&wait_result) == 0);
    assert(wait_result == 0xC0);
    assert(initialized_data == 17);
    assert(zero_initialized_data == 0);
    assert(stack_data == 23);

    // Once the child exits, the remaining COW mappings should become writable.
    initialized_data = 43;
    zero_initialized_data = 47;
    stack_data = 53;
    assert(initialized_data == 43);
    assert(zero_initialized_data == 47);
    assert(stack_data == 53);
    cprintf("cowtest pass.\n");
    return 0;
}
