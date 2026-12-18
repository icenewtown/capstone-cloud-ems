# STM32L072 firmware source

This directory is a source snapshot of the separate local Keil project `E:\1.MCU\libersolar_keil` at commit `ce58dbb406a80070c67f66b98ecfbb9a178da0d0` (2026-11-26). The original project and its Git history remain in that local repository. This snapshot lets the cloud EMS and ESP32 collaborators review the UART protocol and run cross-project tests in one private repository.

- `libersolar.uvprojx`: Keil project for the MPPT-1210 STM32L072 board.
- `App/`: firmware modules, including `mppt_esp_link.c` and its header for the CRC-protected STM32/ESP32 UART link.
- `ESP32_UART_LINK.md`: wiring, frame, and board-test evidence. Its opening references to the ESP32 branch describe the state when the document was written; current ESP32 code is proposed separately in PR #7.
- `tools/test_host.ps1` and `tests/test_core.c`: host-side unit tests. Run `powershell -File tools/test_host.ps1` from this directory on a Windows machine with the configured MinGW GCC, or pass `-Compiler` with its path.
- `STM32CubeMX/`: vendor-generated project sources and bundled driver licenses. Check the license files before redistributing these third-party components.

The firmware remains in a locked monitoring/rejection configuration. This source upload does not arm the power stage, authorize live control, deploy a server image, or establish a full hardware control loop. See `MIGRATION_STATUS.md` and `BRINGUP_MPPT1210.md` for the current hardware evidence and limits. Build outputs and machine-local settings are excluded by `.gitignore`.
