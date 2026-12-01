#include <stdio.h>
#include <ulib.h>

static volatile int shared_data = 0x12345678;

int
main(void)
{
    int local_data = 0x24681357;
    int code;
    shared_data = 0x11111111;

    int pid = fork();
    assert(pid >= 0);
    if (pid == 0)
    {
        assert(shared_data == 0x11111111);
        assert(local_data == 0x24681357);
        shared_data = 0x33333333;
        local_data = 0x44444444;

        int child = fork();
        assert(child >= 0);
        if (child == 0)
        {
            assert(shared_data == 0x33333333);
            assert(local_data == 0x44444444);
            shared_data = 0x55555555;
            exit(0);
        }

        assert(waitpid(child, &code) == 0 && code == 0);
        assert(shared_data == 0x33333333);
        assert(local_data == 0x44444444);
        exit(0);
    }

    assert(waitpid(pid, &code) == 0 && code == 0);
    assert(shared_data == 0x11111111);
    assert(local_data == 0x24681357);
    cprintf("cowtest pass.\n");
    return 0;
}
