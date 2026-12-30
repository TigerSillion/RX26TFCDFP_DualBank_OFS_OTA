# The other half of RX26T dual-bank updates: can a running application change reset-time options?

[中文](README.md) | English

Imagine that an RX26T is already booting an application from Bank 0. At the next upgrade, imagine you also need to change the LVD0 reset threshold, Independent Watchdog startup behavior, or the ID-code policy. Would programming a new application into the other bank automatically update those settings?

This is a deeper question than ordinary OTA: **application code lives in Code Flash; the Option-Setting Memory that controls reset behavior and protection occupies a separate address space.** This small CS+ project explores the user-mode Flash Configuration Set command. Comparing the linker output and programmer-generated S-records exposes two configuration paths which can easily be confused.

> **An experiment, not a complete OTA implementation.** This project contains no firmware-receive protocol, inactive-bank erase/write, image verification, bank swap invocation, or rollback. Its main() directly writes fixed options and an ID code; the BSP also enables ID-related protection. Running or programming the original image may change reset behavior and debug access. Start with an offline inspection. Do not blindly run this on a production board or your only development board. The guide does not reproduce production keys, and historical build artifacts are not new hardware measurements.

![Two paths into option-setting memory](docs/images/two-paths.svg)

## 1. Start with the right device

The project targets R5F526TFCxFP_DUAL, not a 256 KiB RX26T. The project files and BSP settings corroborate one another:

| Item | Configuration present in the repository | Why this matters |
|---|---|---|
| MCU | RX26T, R5F526TFCxFP, 100-pin LFQFP, 0.50 mm pitch | Match the device suffix and package first |
| Code Flash | 512 KiB, 256 KiB per bank in dual mode | Each bank must contain a bootable image and vectors |
| RAM / Data Flash | 64 KiB / 16 KiB | Part of the flash implementation executes from RAM |
| VCC / main oscillator | Configured 5 V, 10 MHz crystal | Configuration, not a measured supply or clock |
| CPU / Flash clock | ICLK 120 MHz; FCLK 60 MHz | Command timeouts and waiting depend on clock frequencies |
| Other clocks | PCLKA/C 120 MHz; PCLKB/D and CANFDCLK 60 MHz | All derived from configuration; not measured |
| IDE / compiler | CS+ V8.14.00 (project PackageVersion); CC-RX V3.07.00 (project and MAP) | Reconstruct this toolchain before comparing artifacts |
| Libraries | r_bsp 7.70, r_flash_rx FIT 5.22 (Type 5), LVD0 CG 1.11.0 | Customized functions are inside generated FIT source |
| Debug connection | The project records E2 Lite FINE communication | Check actual wiring against the board schematic |
| OS | No RTOS | Execution goes directly through main |

Check the arithmetic: 10 MHz ÷ 1 × 24 = 240 MHz PLL. Divide by 2 for 120 MHz ICLK, by 4 for 60 MHz FCLK. Start with the [CS+ project](RX26TFCDFP_DualBank_OFS_OTA.mtpj), [Smart Configurator](RX26TFCDFP_DualBank_OFS_OTA.scfg), [BSP package/memory settings](src/smc_gen/r_config/r_bsp_config.h#L73-L108), [clock settings](src/smc_gen/r_config/r_bsp_config.h#L275-L355), and [FIT version and application note reference](src/smc_gen/r_flash_rx/readme.txt).

**Hardware prerequisites (recommendations, not an observed BOM):** a recoverable standalone 512 KiB/100-pin RX26T test board, a stable current-limited supply, FINE/EMLE/RESET/VSS/VCC interfaces following the hardware manual, and an authorized programmer/debugger. The configuration assigns EMLE pin 2, FINED pin 6, XTAL pin 11 and EXTAL pin 13 ([SCFG evidence](RX26TFCDFP_DualBank_OFS_OTA.scfg#L388-L392)). Those are the device assignments, not the probe connector pin numbers. No board schematic, photograph, supply waveform, or wiring record is included. The experiment itself needs neither an inverter nor a motor.

## 2. Dual mode is not the same thing as a bank swap

Separate three ideas:

- BANKMD in MDE chooses linear or dual-bank mode.
- BANKSEL controls which physical bank appears at the high CPU address range on reset.
- The linker controls the CPU addresses of the executable and its vectors. Two banks do not mean two independent CPUs execute both programs at once.

The [BSP macros](src/smc_gen/r_config/r_bsp_config.h#L446-L462) select Dual using BSP_CFG_CODE_FLASH_BANK_MODE=0 (1 would mean Linear) and choose Bank 0 through BSP_CFG_CODE_FLASH_START_BANK=0. The generated [vecttbl.c](src/smc_gen/r_bsp/mcu/rx26t/vecttbl.c#L72-L125) combines the bank-mode setting with MDE and sets BANKSEL. This diagram is derived from configuration, not a recorded bank-swap test.

![Two banks and fixed CPU addresses](docs/images/bank-map.svg)

| CPU address range | Size | Initial mapping |
|---|---:|---|
| 0xFFF80000–0xFFFBFFFF | 256 KiB | Bank 1 |
| 0xFFFC0000–0xFFFFFFFF | 256 KiB | Bank 0 |
| 0xFFFFFF80–0xFFFFFFFB | 124 B | Exception-vector area in high bank |
| 0xFFFFFFFC–0xFFFFFFFF | 4 B | Reset vector in high bank |

Each bank has 22 erase blocks: 14 × 16 KiB plus 8 × 4 KiB = 256 KiB. The minimum Code Flash programming unit is 128 B; Data Flash programs in 4 B units with 64 B erase blocks, 256 blocks totalling 16 KiB. These numbers come from the [RX26T Flash target definitions](src/smc_gen/r_flash_rx/src/targets/rx26t/r_flash_rx26t.h#L27-L49), not from the Configuration Set command's payload length.

The [linker command file](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.clnk) locates PResetPRG at 0xFFFC0000. The historical reset-vector bytes are 00 00 FC FF, or 0xFFFC0000 in little endian. To boot from the other physical bank later, its image and vectors must point correctly to executable code after remapping. Merely changing BANKSEL cannot create a second bootable image.

The driver contains [flash_toggle_banksel_reg](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5.c#L455-L540), and the public API declares FLASH_CMD_BANK_GET and FLASH_CMD_BANK_TOGGLE ([enum](src/smc_gen/r_flash_rx/r_flash_rx_if.h#L354-L355)). The application's main function does not use these commands.

## 3. Four MOT files tell the real story

There are three option-only files as well as one executable image. MOT is Motorola S-record text: each record contains an address, data and a checksum. It does not simply lay out all 512 KiB of flash.

All four repository files were parsed record by record, checking the byte count, checksum (low eight bits of the byte sum including checksum must equal 0xFF), and uniqueness of each data address. Address fields were interpreted according to the record type; 32-bit options were decoded as little-endian target words. No physical chip was read.

| File | Data records | Explicitly addressed data | Coverage |
|---|---|---:|---|
| [111.mot](111.mot) | 12 × S3 | 192 B | 0x00120040–0x001200FF |
| [222.mot](222.mot) | 12 × S3 | 192 B | Same |
| [666.mot](DefaultBuild/666.mot) | 12 × S3 | 192 B | Same |
| [Application MOT](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.mot) | 6 × S2 + 714 × S3 | 11,378 B | 48 B options + 11,330 B Code Flash (sparse) |

All 764 records (including S0/S7) passed offline record checks. This checksum does not prove bootability, image completeness, signature, or programming success.

| 32-bit option address | Field | 111 | 222 | 666 | Application MOT |
|---|---|---|---|---|---|
| 0x00120064 | MDE | FFFFFF8F | FFFFFF8F | FFFFFF8F | FFFFFF8F |
| 0x00120068 | OFS0 | FFFFFFFF | FFFFBF21 | FFFFBF21 | FFFFFFFF |
| 0x0012006C | OFS1 | FFFFFFFA | FFFFFFFB | FEFFFFFB | FFFFFFFA |
| 0x00120090 | BANKSEL | FFFFFFFF | FFFFFFFF | FFFFFFFF | FFFFFFFF |

Only three addressed bytes change from 111 to 222 (0x120068, 0x120069, 0x12006C); only one changes from 222 to 666 (0x12006F). These are not three bootable firmware images, but different reset-configuration byte combinations. In particular, 666 clears OFS1 bit 24; the BSP comment specifies writing 1 to that reserved bit. A valid record checksum does not make it safe to program.

**A debugging trap:** OFS0 and OFS1 in the application MOT match 111, while the runtime command payload targets the values of 222. If the debugger rewrites options on the next programming operation, the settings observed after runtime modification could be overwritten. Comparing files does not establish that a particular debugger necessarily does this; the download policy must be reviewed. The application MOT's SPCC and ID-code-related area is not all FF, whereas the three small files have all FF there. They should not be treated as identical protection policies. The documentation deliberately does not reproduce the fixed identity-verification bytes.

### Why these few OFS0/OFS1 bytes matter

Decode the fields from the [BSP configuration comments](src/smc_gen/r_config/r_bsp_config.h#L372-L407):

| Field | 111 / build | 222 / runtime target | Change |
|---|---|---|---|
| OFS0.IWDTSTRT (b1) | 1 | 0 | Halted after reset → automatic start |
| OFS0.IWDTTOPS (b3:b2) | 3 | 0 | 16,384 cycles → 1,024 cycles |
| OFS0.IWDTCKS (b7:b4) | F | 2 | /128 → /16 |
| OFS0.IWDTRSTIRQS (b12) | 1 | 1 | Reset response unchanged |
| OFS0.IWDTSLCSTP (b14) | 1 | 0 | Sleep count-stop behavior changes |
| OFS1.LVDAS (b2) | 0 | 0 | Voltage monitoring enabled after reset in both |
| OFS1.VDSEL (b1:b0) | 2 | 3 | Nominal selection 2.83 V → 4.22 V |

Assuming the nominal 120 kHz IWDT oscillator value in the configuration, the new timeout scale is approximately 1024 × 16 / 120000 = 136.53 ms. This illustrates the count/divider arithmetic, not a measured time. Oscillator variation, window constraints and startup behavior need manual verification and board measurements. The application has no IWDT refresh path; if the new configuration takes effect it may repeatedly reset. The 4.22 V LVD0 selection is nominal, with actual rising/falling levels subject to specification. Do not apply that selection to a 3.3 V board without evaluating its operating range.

## 4. Why does such a small main function require a modified flash driver?

Follow the actual [main](RX26TFCDFP_DualBank_OFS_OTA.c#L36-L57):

1. Call R_FLASH_Open(); on failure, enter an infinite loop.
2. Clear PSW.I (mask maskable interrupts).
3. Call flash_LVD0_IWDT_DualMode_set() and flash_IDCODE_set().
4. Set PSW.I, then enter the final loop.

No UART protocol, host download, background scheduling, or reset instruction exists here. The local i is uninitialized and non-volatile; i++ is not a reliable execution or timing marker.

Both custom functions reside in [r_flash_type5.c, lines 542–656](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5.c#L542-L656), and their declarations are in [r_flash_type5_if.h](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5_if.h#L64-L65). The code enters DF P/E mode for Configuration Set; FSADDR is the command-specific address argument, not an ordinary Data Flash destination.

![Configuration Set transaction and RAM relocation](docs/images/configuration-sequence.svg)

**Read the sequence instead of treating it as a universal register-write method.** The command area receives 0x40, 0x08, then eight 16-bit words and 0xD0, after which code polls FSTATR.FRDY. FSADDR is 0x60 for the TMINF/MDE/OFS0/OFS1 unit, and 0x50 for the separate 16-byte ID-code-related unit. The latter function reuses the preceding function's register/address comments, which should not be accepted as actual address documentation. In the first eight-word payload MDE is 0xFF8F / 0xFFFF, OFS0 is 0xBF21 / 0xFFFF and OFS1 is 0xFFFB / 0xFFFF; the two TMINF words are FFFF. **This describes existing code, not a recommendation to program fixed values.** Each command targets a configuration unit; a production implementation must review adjacent fields, reserved bits, programming constraints and protection policy.

[flash_pe_mode_enter / exit](src/smc_gen/r_flash_rx/src/r_flash_fcu.c#L289-L374) changes between programming/erase and read modes. The custom routines poll FRDY even though both CF and DF BGO are enabled in the [Flash configuration](src/smc_gen/r_config/r_flash_rx_config.h#L34-L83). The Type 5 [timeout expression](src/smc_gen/r_flash_rx/src/r_flash_fcu.h#L61-L64) evaluates to approximately 1,120,000 iterations at 120 MHz ICLK and 60 MHz FCLK (floating-point expression then integer conversion, not 1,120,000 μs). Actual iteration time and scope measurements are unavailable. The timeout path issues a forced stop and then waits for FRDY without a second bound.

### Why flash-resident code still has to be copied to RAM

If the physical bank currently providing instructions cannot be read under the configuration programming restrictions, the critical command path cannot arbitrarily fetch instructions from it. FLASH_CFG_CODE_FLASH_RUN_FROM_ROM=1 enables the applicable ROM execution paths, but does not disable the dedicated dual-mode RAM section.

[Flash Open and the relocation routine](src/smc_gen/r_flash_rx/src/r_flash_rx.c#L108-L184) copy the PFRAM2 image into RPFRAM2. Match the historical [linker MAP](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.map#L49-L126):

| Symbol/section | Historical MAP address range or start | Size |
|---|---|---:|
| PFRAM2 (ROM image) | FFFC2977–FFFC2BC4 | 0x24E = 590 B |
| RPFRAM2 (RAM runtime) | 00001CEC–00001F39 | 590 B |
| flash_write_faw_reg | 00001CEC | 0x98 B |
| flash_toggle_banksel_reg | 00001D84 | 0x96 B |
| flash_LVD0_IWDT_DualMode_set | 00001E1A | 0x8C B |
| flash_IDCODE_set | 00001EA6 | 0x94 B |

The four function sizes sum to 590 B ([symbol table](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.map#L238-L248)), a more concrete check than inspecting a configuration macro alone. RAMDATA 0x1F33 = 7,987 B, ROMDATA 0x731 = 1,841 B and PROGRAM 0x2541 = 9,537 B are historical build statistics timestamped 2025-10-26 22:56:25, not a new CS+ build or hardware measurement. Here the ROM and RAM names are load/run locations of the same image, not two separate implementations. Call dependencies, constants, vectors, and ISRs must also be reviewed; finding the four functions in RAM does not demonstrate the safety of all execution paths.

## 5. How to inspect the project: don't press Run first

| Step | Offline check | Additional evidence required before a dedicated-board validation |
|---|---|---|
| ① Open | Open .mtpj in CS+, select RX26T Dual target, confirm CC-RX and Smart Configurator versions | Device marking, actual supply, FINE interface, tool versions |
| ② Preserve | Back up and compare src/smc_gen before regeneration; the custom functions are inside generated FIT source | Preserve existing test images, confirm authorized recovery, option readback and ID/tool policy |
| ③ Build artifacts | Inspect reset and option addresses, ROM/RAM sections, S-record ranges and checksums | Compare new MAP/MOT and build logs, without downloading this project's default options blindly |
| ④ Evaluate configuration migration | Offline comparison of MDE/OFS0/OFS1/BANKSEL/protection values, and reserved bits | Use an approved recoverable test board; record readback and reset causes before and after each operation |
| ⑤ Determine closure | No bank swap, reset command or second-boot record exists in this source | Independently verify two image contents, startup selection after reset, failure recovery and interrupted-power cases |

Remember that [main](RX26TFCDFP_DualBank_OFS_OTA.c#L40-L55) ignores the return values of both custom flash functions, and these routines ignore the result of [flash_pe_mode_exit](src/smc_gen/r_flash_rx/src/r_flash_fcu.c#L356-L374). FRDY set is not equivalent to no error; command lock, timeout and supply faults may still exist. The interrupt-masked duration is not measured. Do not attach this experiment to a running motor-control loop and claim that PWM is unaffected during updates.

A checklist for future changes, not fixes claimed as implemented here:

- Are return codes and command lock status retained through R_FLASH_Open and both calls? Is error recovery defined, flash activity serialized and termination bounded?
- Who controls authorization, custody and recovery of the protection configuration and fixed ID code? Tutorial constants are not production values.
- Are reserved bits and other fields in the same option block preserved? Are the stale IDCODE comments corrected?
- Is IWDT refreshed within its configured window after auto-start? Does the LVD threshold match the actual supply?
- After reset do MDE/BANKSEL/OFS match expectations? Does another debugger download overwrite that configuration? Are the images independently verified?

## 6. Follow the source and historical evidence, not just filenames

| Entry | What to inspect |
|---|---|
| [Application](RX26TFCDFP_DualBank_OFS_OTA.c) | Actual call sequence and terminal loop |
| [SCFG](RX26TFCDFP_DualBank_OFS_OTA.scfg) / [MTPJ](RX26TFCDFP_DualBank_OFS_OTA.mtpj) | Device, clock, option and compiler settings |
| [BSP config](src/smc_gen/r_config/r_bsp_config.h) / [Generated option constants](src/smc_gen/r_bsp/mcu/rx26t/vecttbl.c) | Build/download configuration path and option addresses |
| [FIT 5.22](src/smc_gen/r_flash_rx/readme.txt) / [Type 5 implementation](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5.c) | P/E configuration commands and bank selection |
| [Link command](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.clnk) / [Historical MAP](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.map) / [Historical MOT](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.mot) | Execution placement and address records |
| [Five historical trash snapshots](trash) | The first three Type 5 files include the LVD/IWDT routine but not the IDCODE routine; the last two include the latter. Preserved unchanged. |

There was no prior root README. The original project, old build outputs, option files and Renesas licensing headers are left intact. Further reading: [RX26T product and hardware-manual entry](https://www.renesas.com/en/products/rx26t), [RX26T Datasheet](https://www.renesas.com/en/document/dst/rx26t-group-datasheet) and [Flash FIT Application Note R01AN2184](https://www.renesas.com/en/document/apn/rx-family-flash-module-using-firmware-integration-technology) (online revision may be newer than this repository's 5.22; check the matching revision and device manual).

**Verification boundary:** documentation was prepared from project configuration, generated source, four S-record files and historical MAP at parent commit 7715353664db06a71bf03dccfab20dda15d2cb16. No fresh CC-RX compilation, download to MCU, chip changes or scope measurements were performed. Diagrams illustrate the source-derived relationships, not measured waveforms.
