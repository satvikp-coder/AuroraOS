/*
 * kernel/arch/aarch64/gicv3.c - ARM GICv3 driver (ARM IHI 0069), single CPU.
 *
 * Uses GICD (Distributor) + GICR (Redistributor, RD_base + SGI_base at +0x10000)
 * and ICC_*_EL1 system-register CPU interface for Non-Secure Group 1 interrupts.
 */
#include <console.h>
#include <gic.h>
#include <irq.h>
#include <mm.h>

#define GICD_CTLR       0x000u
#define GICD_TYPER      0x004u
#define GICD_IGROUPR    0x080u
#define GICD_ISENABLER  0x100u
#define GICD_ICENABLER  0x180u
#define GICD_ISPENDR    0x200u
#define GICD_ICPENDR    0x280u
#define GICD_IPRIORITYR 0x400u
#define GICD_IROUTER    0x6000u

#define GICR_WAKER      0x0014u
#define GICR_SGI_OFF    0x10000u
#define GICR_IGROUPR0   (GICR_SGI_OFF + 0x0080u)
#define GICR_ISENABLER0 (GICR_SGI_OFF + 0x0100u)
#define GICR_ICENABLER0 (GICR_SGI_OFF + 0x0180u)
#define GICR_ICPENDR0   (GICR_SGI_OFF + 0x0280u)
#define GICR_IPRIORITYR (GICR_SGI_OFF + 0x0400u)

#define IRQ_PRIORITY    0xA0u
#define PRIORITY_MASK   0xF0u

static volatile uint8_t *gicd, *gicr;
static uint32_t nlines;

static uint32_t gicv3_ack(void);
static void gicv3_eoi(uint32_t raw);
static void gicv3_enable(uint32_t id);
static void gicv3_disable(uint32_t id);
static void gicv3_clear_pending(uint32_t id);

static struct irq_controller_ops ops3 = {
    gicv3_ack, gicv3_eoi, gicv3_enable, gicv3_disable, gicv3_clear_pending, 0
};

static inline uint32_t rd32(volatile uint8_t *b, uint32_t off) { return *(volatile uint32_t *)(b + off); }
static inline void wr32(volatile uint8_t *b, uint32_t off, uint32_t v) { *(volatile uint32_t *)(b + off) = v; }
static inline void wr64(volatile uint8_t *b, uint32_t off, uint64_t v) { *(volatile uint64_t *)(b + off) = v; }

static int map_window(uint64_t base, uint64_t size)
{
    if (size < 0x1000u || ((base | size) & (PAGE_SIZE - 1u))) return -1;
    if (vmm_register_mmio(base, size) != VMM_OK) return -2;
    if (vmm_map(base, base, size, VMM_ATTR_DEVICE) != VMM_OK) return -3;
    return 0;
}

static void gicd_wait_rwp(void)
{
    for (uint32_t i = 0; i < 100000u; i++) {
        if ((rd32(gicd, GICD_CTLR) & (1u << 31)) == 0u) return;
    }
}

int gicv3_init(const struct fdt_platform *p)
{
    if (!p || p->gic_version != 3) return -10;
    if (p->gicv3_gicd_size < 0x10000u || p->gicr_size < 0x20000u) return -11;
    int r = map_window(p->gicv3_gicd_base, p->gicv3_gicd_size); if (r) return r;
    r = map_window(p->gicr_base, p->gicr_size); if (r) return r - 10;

    gicd = (volatile uint8_t *)(uintptr_t)p->gicv3_gicd_base;
    gicr = (volatile uint8_t *)(uintptr_t)p->gicr_base;

    /* Quiesce distributor and enable ARE_NS (affinity routing). */
    wr32(gicd, GICD_CTLR, 1u << 4);
    gicd_wait_rwp();

    nlines = 32u * ((rd32(gicd, GICD_TYPER) & 0x1Fu) + 1u);
    if (nlines > 1020u) nlines = 1020u;
    for (uint32_t i = 1u; i < nlines / 32u; i++) {
        wr32(gicd, GICD_ICENABLER + 4u * i, 0xFFFFFFFFu);
        wr32(gicd, GICD_ICPENDR + 4u * i, 0xFFFFFFFFu);
        wr32(gicd, GICD_IGROUPR + 4u * i, 0xFFFFFFFFu);
    }
    wr32(gicd, GICD_CTLR, (1u << 4) | (1u << 1)); /* ARE_NS | EnableGrp1NS */
    gicd_wait_rwp();

    /* Wake redistributor CPU 0 and route SGIs/PPIs to Non-Secure Group 1. */
    uint32_t waker = rd32(gicr, GICR_WAKER);
    waker &= ~(1u << 1);
    wr32(gicr, GICR_WAKER, waker);
    for (uint32_t i = 0; i < 100000u; i++) {
        if ((rd32(gicr, GICR_WAKER) & (1u << 2)) == 0u) break;
    }
    wr32(gicr, GICR_ICENABLER0, 0xFFFFFFFFu);
    wr32(gicr, GICR_ICPENDR0, 0xFFFFFFFFu);
    wr32(gicr, GICR_IGROUPR0, 0xFFFFFFFFu);

    /* Enable system-register CPU interface (ICC_*_EL1). */
    uint64_t sre;
    __asm__ volatile ("mrs %0, S3_0_C12_C12_5" : "=r"(sre));
    sre |= 1u;
    __asm__ volatile ("msr S3_0_C12_C12_5, %0\n isb" :: "r"(sre));
    __asm__ volatile ("msr S3_0_C4_C6_0, %0" :: "r"((uint64_t)PRIORITY_MASK));   /* ICC_PMR_EL1 */
    __asm__ volatile ("msr S3_0_C12_C12_3, %0" :: "r"(0ULL));                    /* ICC_BPR1_EL1 */
    __asm__ volatile ("msr S3_0_C12_C12_7, %0\n isb" :: "r"(1ULL));              /* ICC_IGRPEN1_EL1 */

    ops3.max_id = nlines;
    irq_set_controller(&ops3);
    return 0;
}

static void gicv3_enable(uint32_t id)
{
    if (id >= nlines) return;
    if (id < 32u) {
        *(volatile uint8_t *)(gicr + GICR_IPRIORITYR + id) = (uint8_t)IRQ_PRIORITY;
        wr32(gicr, GICR_ISENABLER0, 1u << id);
    } else {
        *(volatile uint8_t *)(gicd + GICD_IPRIORITYR + id) = (uint8_t)IRQ_PRIORITY;
        wr64(gicd, GICD_IROUTER + 8u * id, 0ULL);
        wr32(gicd, GICD_ISENABLER + 4u * (id / 32u), 1u << (id % 32u));
    }
    __asm__ volatile ("dsb sy\n isb" ::: "memory");
}

static void gicv3_disable(uint32_t id)
{
    if (id >= nlines) return;
    if (id < 32u) wr32(gicr, GICR_ICENABLER0, 1u << id);
    else wr32(gicd, GICD_ICENABLER + 4u * (id / 32u), 1u << (id % 32u));
}

static void gicv3_clear_pending(uint32_t id)
{
    if (id >= nlines) return;
    if (id < 32u) wr32(gicr, GICR_ICPENDR0, 1u << id);
    else wr32(gicd, GICD_ICPENDR + 4u * (id / 32u), 1u << (id % 32u));
}

static uint32_t gicv3_ack(void)
{
    uint64_t iar;
    __asm__ volatile ("mrs %0, S3_0_C12_C12_0" : "=r"(iar)); /* ICC_IAR1_EL1 */
    return (uint32_t)iar;
}

static void gicv3_eoi(uint32_t raw)
{
    __asm__ volatile ("msr S3_0_C12_C12_1, %0\n isb" :: "r"((uint64_t)raw)); /* ICC_EOIR1_EL1 */
}
