#include <rdk.h>
#include <stdint.h>
#include <stdbool.h>

/* ============================================================================
 * SummerCart64 Register Map (docs/01_memory_map.md)
 * ========================================================================== */
#define SC64_BASE               0x1FFF0000u
#define SC64_REG_SCR            (SC64_BASE + 0x00u)
#define SC64_REG_IDENTIFIER     (SC64_BASE + 0x0Cu)
#define SC64_REG_KEY            (SC64_BASE + 0x10u)
#define SC64_REG_IRQ            (SC64_BASE + 0x14u)
#define SC64_REG_AUX            (SC64_BASE + 0x18u)

#define SC64_ID_V2              0x53437632u /* "SCv2" */

#define SC64_KEY_RESET          0x00000000u
#define SC64_KEY_UNLOCK_1       0x5F554E4Cu /* "_UNL" */
#define SC64_KEY_UNLOCK_2       0x4F434B5Fu /* "OCK_" */

#define SC64_SCR_AUX_PENDING    (1u << 23)
#define SC64_IRQ_AUX_CLEAR      (1u << 28)
#define SC64_IRQ_AUX_ENABLE     (1u << 8)

/* Reserved AUX messages sent by sc64deployer */
#define SC64_AUX_PING           0xFF000000u
#define SC64_AUX_HALT           0xFF000001u
#define SC64_AUX_REBOOT         0xFF000002u

/* ============================================================================
 * N64 Hardware Registers (prefixed to avoid colliding with libdragon macros)
 * ========================================================================== */
#define AUX_SP_STATUS           ((volatile uint32_t *)0xA4040010u)
#define AUX_SP_DMA_BUSY         ((volatile uint32_t *)0xA4040018u)
#define AUX_SP_SET_HALT         0x00000002u

#define AUX_DP_STATUS           ((volatile uint32_t *)0xA410000Cu)
#define AUX_DP_XBUS_DMEM_DMA    (1u << 0)
#define AUX_DP_PIPE_BUSY        (1u << 5)

#define AUX_VI_V_INTR           ((volatile uint32_t *)0xA440000Cu)
#define AUX_AI_LEN              ((volatile uint32_t *)0xA4500004u)

#define AUX_PI_STATUS           ((volatile uint32_t *)0xA4600010u)
#define AUX_PI_DOM1_LAT         ((volatile uint32_t *)0xA4600014u)
#define AUX_PI_DOM1_PWD         ((volatile uint32_t *)0xA4600018u)
#define AUX_PI_DOM1_PGS         ((volatile uint32_t *)0xA460001Cu)
#define AUX_PI_DOM1_RLS         ((volatile uint32_t *)0xA4600020u)
#define AUX_PI_RESET            0x00000001u
#define AUX_PI_CLR_INTR         0x00000002u

#define SP_DMEM_BASE            0xA4000000u
#define ROM_BASE                0x10000000u

#define IPL3_ENTRY              0xA4000040u
#define IPL3_RA_NTSC            0xA4001550u
#define IPL3_RA_PAL             0xA4001554u

#define IPL3_COPY_START_WORD    16          /* 0x40 / 4 */
#define IPL3_COPY_END_WORD      1024        /* 0x1000 / 4 */

#define BOOT_RESET_TYPE_NMI     1
#define CIC_6102_SEED           0x3Fu

static volatile bool g_halted = false;

/* ============================================================================
 * Soft Reboot (reloads IPL3 from ROM into SP DMEM and jumps to 0xA4000040)
 * Uses reset_type = NMI so IPL3 leaves RDRAM intact and we can run from RAM.
 * ========================================================================== */
static void __attribute__((noreturn)) sc64_soft_reboot(void) {
    disable_interrupts();

    /* Halt RSP and wait for SP DMA / RDP XBUS to finish */
    *AUX_SP_STATUS = AUX_SP_SET_HALT;
    while (*AUX_SP_DMA_BUSY) {}
    if (*AUX_DP_STATUS & AUX_DP_XBUS_DMEM_DMA) {
        while (*AUX_DP_STATUS & AUX_DP_PIPE_BUSY) {}
    }

    /* Silence VI interrupts and AI DMA */
    *AUX_VI_V_INTR = 0x3FFu;
    *AUX_AI_LEN = 0;

    /* Reset PI and apply the newly uploaded ROM's PI DOM1 timing */
    *AUX_PI_STATUS = AUX_PI_RESET | AUX_PI_CLR_INTR;

    uint32_t pi_config = io_read(ROM_BASE);
    *AUX_PI_DOM1_LAT =  pi_config        & 0xFFu;
    *AUX_PI_DOM1_PWD = (pi_config >> 8)  & 0xFFu;
    *AUX_PI_DOM1_PGS = (pi_config >> 16) & 0x0Fu;
    *AUX_PI_DOM1_RLS = (pi_config >> 20) & 0x03u;

    /* Copy ROM[0x40 .. 0x1000) into SP DMEM */
    volatile uint32_t *dmem = (volatile uint32_t *)SP_DMEM_BASE;
    for (int i = IPL3_COPY_START_WORD; i < IPL3_COPY_END_WORD; i++) {
        dmem[i] = io_read(ROM_BASE + (uint32_t)i * 4u);
    }

    int tv = get_tv_type();
    register uint32_t boot_device asm("s3") = 0; /* cartridge */
    register uint32_t tv_type     asm("s4") = (tv == TV_PAL)  ? 0u
                                            : (tv == TV_MPAL) ? 2u
                                                              : 1u;
    register uint32_t reset_type  asm("s5") = BOOT_RESET_TYPE_NMI;
    register uint32_t seed        asm("s6") = CIC_6102_SEED;
    register uint32_t version     asm("s7") = (tv == TV_PAL)  ? 6u
                                            : (tv == TV_MPAL) ? 4u
                                                              : 1u;

    uint32_t ra = (tv == TV_PAL || tv == TV_MPAL) ? IPL3_RA_PAL : IPL3_RA_NTSC;

    __asm__ __volatile__(
        "move  $t1, $zero      \n"
        "li    $t2, 0x40       \n"
        "move  $ra, %[ra]      \n"
        "li    $t3, %[entry]   \n"
        "jr    $t3             \n"
        "nop                   \n"
        :
        : [ra] "r"(ra), [entry] "i"(IPL3_ENTRY),
          "r"(boot_device), "r"(tv_type), "r"(reset_type),
          "r"(seed), "r"(version)
        : "t1", "t2", "t3", "ra", "memory"
    );

    __builtin_unreachable();
}

/* ============================================================================
 * SummerCart64 CART Interrupt Handler for AUX
 * ========================================================================== */
static void sc64_cart_irq_handler(void) {
    if (!(io_read(SC64_REG_SCR) & SC64_SCR_AUX_PENDING)) {
        return;
    }

    uint32_t msg = io_read(SC64_REG_AUX);
    io_write(SC64_REG_IRQ, SC64_IRQ_AUX_CLEAR);

    switch (msg) {
        case SC64_AUX_HALT:
            g_halted = true;
            io_write(SC64_REG_AUX, msg); /* ACK so deployer starts uploading */
            break;

        case SC64_AUX_REBOOT:
            io_write(SC64_REG_AUX, msg); /* ACK before rebooting */
            sc64_soft_reboot();          /* Does not return */
            break;

        case SC64_AUX_PING:
        default:
            io_write(SC64_REG_AUX, msg); /* Echo ACK */
            break;
    }
}

static bool sc64_aux_init(void) {
    /* Unlock SC64 registers */
    io_write(SC64_REG_KEY, SC64_KEY_RESET);
    io_write(SC64_REG_KEY, SC64_KEY_UNLOCK_1);
    io_write(SC64_REG_KEY, SC64_KEY_UNLOCK_2);

    if (io_read(SC64_REG_IDENTIFIER) != SC64_ID_V2) {
        return false;
    }

    /* Clear any stale AUX IRQ and enable AUX interrupts */
    io_write(SC64_REG_IRQ, SC64_IRQ_AUX_CLEAR | SC64_IRQ_AUX_ENABLE);

    register_CART_handler(sc64_cart_irq_handler);
    set_CART_interrupt(1);
    return true;
}

/* ============================================================================
 * Main
 * ========================================================================== */
/* ============================================================================
 * Main
 * ========================================================================== */
#define MAX_X                24   /* 64-col console minus 39-char longest line */
#define MAX_Y                23   /* 28-row console minus 3 text lines         */
#define MOVE_INTERVAL_FRAMES 30   /* Move once every ~0.5 seconds              */

static void draw_status(int x, int y, bool has_sc64) {
    console_clear();
    for (int i = 0; i < y; i++) {
        printf("\n");
    }
    printf("%*sJoeTJ's SC64 AUX Reboot ROM\n", x, "");
    printf("%*sSummerCart64 detected: %s\n", x, "", has_sc64 ? "YES" : "NO");
    printf("%*sRun: sc64deployer upload --reboot <ROM>\n", x, "");
    console_render();
}

int main(void) {
    console_init();
    console_set_render_mode(RENDER_MANUAL);
    debug_init_usblog();

    bool has_sc64 = sc64_aux_init();
    debugf("Booted! SC64=%d\n", has_sc64);

    int x = 0, y = 0;
    int dx = 1, dy = 1;
    draw_status(x, y, has_sc64);

    uint32_t frame = 0;
    while (1) {
        /* While halted, stop all ROM/PI activity and wait for REBOOT IRQ */
        if (g_halted) {
            wait_ms(16);
            continue;
        }

        frame++;

        if ((frame % MOVE_INTERVAL_FRAMES) == 0) {
            x += dx;
            y += dy;

            if (x <= 0 || x >= MAX_X) {
                dx = -dx;
            }
            if (y <= 0 || y >= MAX_Y) {
                dy = -dy;
            }

            draw_status(x, y, has_sc64);
        }

        if ((frame % 60) == 0) {
            debugf("Alive: %lu s\n", (unsigned long)(frame / 60));
        }

        wait_ms(16);
    }
}