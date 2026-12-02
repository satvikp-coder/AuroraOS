/* kernel/console.c - UART console: PL011 (QEMU virt default) and 8250/MTK 32-bit MMIO. */
#include <console.h>

#define PL011_DEFAULT_BASE 0x09000000UL
#define PL011_DR_OFF       0x00u
#define PL011_FR_OFF       0x18u
#define PL011_FR_TXFF      (1u << 5)

#define U8250_THR_OFF      0x00u
#define U8250_LSR_OFF      0x14u
#define U8250_LSR_THRE     (1u << 5)

static uint64_t uart_base = PL011_DEFAULT_BASE;
static enum console_kind uart_kind = CONSOLE_PL011;

void console_select(enum console_kind kind, uint64_t base)
{
    if (!base) return;
    uart_kind = kind;
    uart_base = base;
}

void console_putc(char c)
{
    volatile uint32_t *regs = (volatile uint32_t *)(uintptr_t)uart_base;
    if (uart_kind == CONSOLE_8250_32) {
        for (uint32_t spin = 0; spin < 1000000u; ++spin) {
            if (regs[U8250_LSR_OFF / 4u] & U8250_LSR_THRE) break;
        }
        regs[U8250_THR_OFF / 4u] = (uint32_t)(unsigned char)c;
        return;
    }
    while (regs[PL011_FR_OFF / 4u] & PL011_FR_TXFF)
        ;
    regs[PL011_DR_OFF / 4u] = (uint32_t)(unsigned char)c;
}

void console_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') console_putc('\r');
        console_putc(*s++);
    }
}

void console_hex(uint64_t v)
{
    static const char d[] = "0123456789abcdef";
    console_puts("0x");
    for (int i = 60; i >= 0; i -= 4) console_putc(d[(v >> i) & 0xF]);
}

void console_dec(uint64_t v)
{
    char buf[21]; int n = 0;
    if (v == 0) { console_putc('0'); return; }
    while (v) { buf[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) console_putc(buf[--n]);
}
