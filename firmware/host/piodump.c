/* piodump: prints the firmware's bus PIO program (core/buspio.h) as hex words, for piosim.py */
#include <stdio.h>
#include "buspio.h"
int main(void)
{
    uint16_t prog[BUSPIO_LENGTH];
    buspio_build(prog, 15);
    for (int i = 0; i < BUSPIO_LENGTH; i++)
        printf("%04x\n", prog[i]);
    return 0;
}
