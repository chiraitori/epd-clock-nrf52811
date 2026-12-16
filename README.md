# epd-clock-nrf52811

Custom BLE E-Ink Clock firmware for **Nordic nRF52811** (SoluM Newton M3 `EL029H2WRL` 2.9" 296×128 Black/White/Red).

- **SoftDevice**: S112 v7.2.0 (`0x00000..0x18FFF`)
- **Application**: `0x19000..0x23FFF`, BLE OTA staging `0x24000..0x2FFFF` (`0xA0..0xA4`)
- **GATT Service**: `0xFF00` (`0xFF01` Read/Write/Notify 27B status, `0xFF02` Read/Notify battery mV) — compatible with `epd-clock-app`
- **Features**: 15 Vietnamese 3-color clock faces, lunar calendar, event countdown, Pomodoro, world clock, image transfer, physical buttons (`P0.28`, `P0.29`), SAADC battery & on-chip temperature.
- **License**: GNU GPL v3.0 ([LICENSE](LICENSE))
