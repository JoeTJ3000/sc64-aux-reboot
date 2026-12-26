# SummerCart64 AUX Reboot ROM

Minimal `RDK` (`libdragon`) ROM implementing the **SummerCart64 (SC64)** AUX interrupt handler for hands-free USB ROM uploads and soft-reboots via `sc64deployer upload --reboot`.

The code can also be incorporated into your own game, allowing for streamlined development without having to physically interact with (or reset) the console. Useful for AI-based development and debugging as well.

## Prerequisites

- **Hardware:** Nintendo 64 + SummerCart64 connected via USB-C
- **Toolchain:** `RDK` (`$N64_INST` configured)
- **CLI:** `sc64deployer` in your `PATH`

## Quick Start

1. **Build and upload the first time** (requires one physical Reset on the N64 if booting from `sc64menu.n64`, or you can replace `sc64menu.n64` with this ROM if the cart is only used for SDK work):
   ```bash
   make
   sc64deployer upload joetj-aux.z64
   ```
2. **Subsequent builds** (uploads and reboots automatically):
   ```bash
   make run
   ```
3. **View `debugf()` output:**
   ```bash
   sc64deployer debug
   ```

## How It Works

Because the cartridge slot cannot toggle the N64's physical reset line, `sc64deployer --reboot` uses a software handshake over the SC64 AUX register (`0x1FFF0018`) and the CART interrupt:

1. **Ping (`0xFF000000`):** Verifies the running ROM is listening on AUX.
2. **Halt (`0xFF000001`):** Sets `g_halted = true` so the ROM parks in RDRAM and stops all PI/cartridge bus activity.
3. **Upload:** `sc64deployer` streams the new `.z64` into SC64 SDRAM over USB.
4. **Reboot (`0xFF000002`):** Tears down SP/DP/VI/AI/PI, reloads IPL3 into SP DMEM, and jumps to IPL3 (`reset_type = NMI`).

## Integrating Into Your Game

- Gate the handler behind `#ifdef DEBUG` (or a dev flag) so release builds remain standard ROMs.
- When `g_halted` is `true`, stop all PI/ROM/USB calls (`dfs_*`, `sprite_load`, `mixer_try_play()`, `dma_read()`, `debugf()`).
- Keep interrupts enabled while halted so `SC64_AUX_REBOOT` can fire.
- Always check `AUX_IRQ_PENDING` (`SC64_REG_SCR` bit 23) in the CART ISR, as the interrupt is shared across SC64 sources.
- Reference `main.c` for IRQ setup and soft reboot functions. If incorporated into your game, it allows for future reboots to happen without interacting with the N64.

*Note: A physical Reset is still required if the CPU hard-locks with interrupts disabled.*

## License

MIT