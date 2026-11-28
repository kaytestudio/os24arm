#include "types.h"

void scheduler_init(void)
{
    /* Nothing to set up: the QEMU kernel schedules its threads in
     * kernel/src/linux/linux.c, and the board kernels run one task. */
}
