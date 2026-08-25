# PD-Pro-STM32

Firmware workspace for a USB-C PD bench power supply built around the
STM32G031G8, Hynetek HUSB238A PD controller, TI INA238 power monitor, LM5060
gate driver, ILI9341 display, and WS2812B status LED.

## Current Source Of Truth

Development progress and product context live in `docs/`:

- `docs/README.md`: documentation map.
- `docs/product/overview.md`: product goal and safety contract.
- `docs/product/hardware.md`: hardware contract and pin roles.
- `docs/product/firmware-plan.md`: detailed imported firmware plan.
- `docs/product/roadmap.md`: phase order and validation plan.
- `docs/stories/`: implementation work packets.
- `docs/decisions/`: durable decisions.

`goals.md` is retained only as a pointer to the docs.

## Build

The firmware build check is:

```powershell
pio run -e genericSTM32G031G8
```

Latest local build result: success, 37,408 bytes flash and 4,556 bytes RAM.
Hardware bench validation is still required before trusting electrical behavior.
