/* tests/kernel-host/uart_8250_test.c - host tests for PL011 and 8250/MTK 32-bit console driver */
#include <stdio.h>
#include <string.h>
#include <console.h>

static int passed, failed;
#define CHECK(name, cond) do { if (cond) passed++; else { failed++; printf("  FAIL: %s (line %d)\n", name, __LINE__); } } while (0)

int main(void)
{
    uint32_t mmio[16];
    memset(mmio, 0, sizeof(mmio));

    /* 8250 / MediaTek 32-bit MMIO mode: LSR at +0x14 (word 5), THR at +0x00 (word 0) */
    mmio[5] = (1u << 5); /* U8250_LSR_THRE */
    console_select(CONSOLE_8250_32, (uint64_t)(uintptr_t)mmio);
    console_putc('A');
    CHECK("8250 writes character to THR", mmio[0] == (uint32_t)'A');

    /* Busy LSR (THRE=0) must remain bounded and not hang */
    mmio[5] = 0u;
    console_putc('B');
    CHECK("8250 bounded wait completes safely", mmio[0] == (uint32_t)'B');

    /* PL011 mode: FR at +0x18 (word 6), DR at +0x00 (word 0) */
    memset(mmio, 0, sizeof(mmio));
    console_select(CONSOLE_PL011, (uint64_t)(uintptr_t)mmio);
    console_putc('Z');
    CHECK("PL011 writes character to DR", mmio[0] == (uint32_t)'Z');

    /* Null base ignored */
    console_select(CONSOLE_8250_32, 0u);
    mmio[0] = 0u;
    console_putc('Q');
    CHECK("null base is ignored safely", mmio[0] == (uint32_t)'Q');

    printf("uart_8250_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
