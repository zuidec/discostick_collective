# Discostick Collective

Firmware for the collective: reads the thrust axis and grip buttons, drives the
thrust stepper, and passes packets between the controller and the
cyclic/pedals.

```
pedals ── cyclic ── collective ── controller
```

## Build and flash

Needs the Arm GNU Toolchain 14.2.Rel1 (`arm-none-eabi`, x86_64 Linux), unpacked
in `~/.local/opt`. To use another location: `make TOOLCHAIN=/path/to/bin`.

**Don't use openSUSE's packaged `arm-none-eabi-gcc`.** It builds without errors,
but its C library uses semihosting, so the board hard faults on the first
`printf` unless a debugger is attached. To check a build, this should print 0:

```
arm-none-eabi-objdump -d build/discostick_collective.elf | grep -c 'bkpt.*0x00ab'
```

```
git submodule update --init --recursive

make -j20      # build, prints flash/RAM use
make flash     # build and flash the collective (needs STM32_Programmer_CLI)
make compdb    # clean build that writes compile_commands.json (needs bear)
make V=1       # show the full compiler commands
```

`make flash` finds the collective by its chip's unique ID, so other ST-Links can
stay connected. A replacement board has to be added to
`Drivers/discostick_common/scripts/boards.conf` first.

Settings for the common library, such as the flash chip and logging, are in
`discostick_config.h`.

New source files have to be added to the lists in the `Makefile`.

## UARTs

All 115200 8N1, using DMA.

| UART | TX / RX | Connected to | Name in code | Enable pin |
|---|---|---|---|---|
| USART2 | PA2 / PA3 | Controller | `uart_console` | PA4 `UART2_EN` |
| USART3 | PC10 / PC11 | Log output | `uart_log` | none |
| UART4 | PA0 / PA1 | Cyclic (and pedals, through it) | `uart_cyclic` | PC3 `UART4_EN` |
| UART5 | PC12 / PD2 | Unused: initialized, no DMA | | |
| USART1 | PA9 / PA10 | Unused: pins set up, UART never initialized | | |

- The enable pins start low. `init_gpio_state()` sets them high.
- `COLL_COM_EN` (PA8) is set low at startup and never used after that.
- Boot messages printed before `uart_log` is set go out USART3 with blocking
  writes. After that, `printf` goes through the DMA driver.
- USB comes up as a CDC serial port, but nothing is sent over it yet.

## Pins

The generated code in `Core/` is the reference. **The `.ioc` may not be fully
up to date**, so check the diff after regenerating from CubeMX.

| Function | Pins |
|---|---|
| Thrust sensor | PC4 (ADC1 channel 14, DMA). PC5 is set to analog but not read. |
| Config flash (W25Q16) | SPI1 on PB3 / PB4 / PB5, CS on PD7 |
| Stepper | PB6 step (TIM4 CH1), PB7 direction, PB8 enable |
| Buttons on the board | PE2 `SW_OK`, PE3 `SW_CAL` (interrupt) |
| LEDs | PE4, PE5, PE6, PC13 |
| Debug | SWD on PA13 / PA14 |

- **Grip buttons** are PB10-15, PC6-9, PD8-15 and PE9-15. Whole ports are read at
  once and shifted into one 25-bit value in `update_collective_input()`, so
  moving a button to another pin also means changing the masks and offsets in
  `main.h`.
- **Pull-ups:** only `COLL_CDR` (PC7), `SW_OK` and `SW_CAL` use internal ones.
  The other grip inputs have none, so they float if nothing is connected.
- **Polarity:** every grip button is inverted in software except `COLL_CDR`.
- **LEDs** are treated as active low: writing the pin low turns them on.

## STM32F407VET6 gotchas

- **Clock:** 168 MHz from an 8 MHz crystal. APB1 is 42 MHz and APB2 is 84 MHz,
  but their timers run at double that.
- **RAM:** 128 KB of normal RAM, plus 64 KB of CCM. DMA can't reach CCM, so never
  put UART or ADC buffers there. The startup code doesn't initialize it either.
- **No JTAG:** PB3 and PB4 are JTAG pins used here for SPI1, so only SWD works.
- **PC13** can only sink about 3 mA and shouldn't source current. That's fine for
  a small active-low LED, but not much else.
- **EXTI lines are shared by pin number.** Lines 3 (PE3) and 7 (PC7) are taken, so
  no other pin 3 or pin 7 can have an interrupt.
- **DMA streams are fixed per peripheral.** On DMA1, only 0 and 7 are free, which
  are the two UART5 would need.
- **Don't call `HAL_Delay()` in an interrupt.** The tick has the lowest priority,
  so it never advances and the delay never ends.
- **The CRC unit only handles whole 32-bit words**, which is why packet payloads
  are padded to 4 bytes.

## Timers

| Timer | Use |
|---|---|
| TIM11 | Sends a report about every 2.5 ms |
| TIM4 | Step pulses |
| TIM8 | Counts step pulses and stops TIM4 after a move |
| TIM1 | Unused |

## Calibration

Press `SW_CAL`. With LED 4 blinking slowly, move to the **maximum** position and
press `SW_OK`. When it blinks faster, move to the **minimum** and press `SW_OK`
again. The result is saved to flash.

If the filesystem won't mount at boot, the log UART asks whether to reformat and
waits 10 seconds for `y`. Reformatting erases the saved calibration.
