# RX26T 双 Bank 的另一半：一段运行中的程序能不能改变复位配置？

中文 | [English](README.en.md)

假设你已经把一版程序放进 RX26T 的 Bank 0，准备下一次升级。除了新的代码，如果还希望把 LVD0 复位阈值、独立看门狗启动模式、IDCODE 等出厂设置一起升级，只写另一个 Bank，这些设置会不会跟着过去？

这是比普通 OTA 更底层的问题：**应用代码放在 Code Flash，决定复位行为和保护策略的 Option-Setting Memory 却处在另一个地址空间。** 本仓库以一个很小的 CS+ 工程，专门探索用户程序如何发出 Flash Configuration Set 命令，并对照烧录器生成的 S-record 文件与链接结果，看清楚两条配置路径如何相交。

> **实验性质，不是完整 OTA。** 代码没有接收固件、擦写另一 Bank、校验镜像、执行 Bank 切换或实施回滚。它在 main() 里直接写入固定的选项数据和 IDCODE，且启用了 ID 保护相关 BSP 设置。直接运行或下载原始镜像可能改变调试访问权限与复位行为。先离线阅读，切勿在客户量产板或唯一开发板上盲目运行。本文不提供生产密钥，不把历史生成的文件当成本次实测结果。

![烧录器与用户程序两条配置路径](docs/images/two-paths-zh.svg)

## 1. 从哪一颗芯片开始

工程目标是 R5F526TFCxFP_DUAL，不是只有 256 KiB Code Flash 的 RX26T。工具配置与 BSP 宏互相印证：

| 项目 | 仓库中观察到的配置 | 为什么重要 |
|---|---|---|
| MCU | RX26T，R5F526TFCxFP；100-pin LFQFP，0.50 mm | 目标后缀及封装先匹配 |
| Code Flash | 512 KiB，Dual Mode 后 256 KiB/Bank | 每个 Bank 的程序和向量必须可以独立启动 |
| RAM / Data Flash | 64 KiB / 16 KiB | Flash 驱动有部分函数从 RAM 执行 |
| VCC / 主振荡 | 配置 5 V / 10 MHz 主晶振 | 不是对真实板供电或时钟的测量 |
| CPU / Flash 时钟 | ICLK 120 MHz，FCLK 60 MHz | Flash 命令超时和等待与时钟有关 |
| 其他时钟 | PCLKA/C 120 MHz；PCLKB/D、CANFDCLK 60 MHz | 均由配置计算，无实际测量 |
| IDE / 编译器 | CS+ V8.14.00（工程文件 PackageVersion）；CC-RX V3.07.00（工程及 MAP） | 尽量以历史版本导入后比较产物 |
| 组件 | r_bsp 7.70、r_flash_rx FIT 5.22（Type 5）、LVD0 CG 1.11.0 | 修改函数位于 FIT 生成目录内 |
| 调试接口 | 工程文件记录 E2 Lite 的 FINE 通信方式 | 板级接线须按实际原理图确认 |
| OS | 无 RTOS | 流程直接在 main 中运行 |

时钟树可自行验算：10 MHz ÷ 1 × 24 = 240 MHz PLL；再 ÷2 = 120 MHz ICLK，÷4 = 60 MHz FCLK。参考 [CS+ 工程](RX26TFCDFP_DualBank_OFS_OTA.mtpj)、[Smart Configurator](RX26TFCDFP_DualBank_OFS_OTA.scfg)、[BSP 配置 L73–108](src/smc_gen/r_config/r_bsp_config.h#L73-L108)、[时钟参数 L275–355](src/smc_gen/r_config/r_bsp_config.h#L275-L355)、[Flash FIT 版本和应用说明编号](src/smc_gen/r_flash_rx/readme.txt)。

**硬件准备（建议验证条件，不是仓库里已记录的 BOM）**：独立可恢复的 512 KiB/100-pin RX26T 实验板、稳定限流电源、符合手册的 FINE/EMLE/RESET/VSS/VCC 接口和合法授权的烧录器。配置文件列出的引脚分配为 EMLE 2、FINED 6、XTAL 11、EXTAL 13（[SCFG](RX26TFCDFP_DualBank_OFS_OTA.scfg#L388-L392)）；这是芯片配置，不是探针插头的脚号。仓库没有板级原理图、实物照片、供电波形或外设接线证据。此实验本身不需要电机和逆变器。

## 2. Dual Mode 不等于 Bank Swap

先把三件事分开：

- MDE 中的 BANKMD 决定 Flash 是线性地址还是双 Bank 模式。
- BANKSEL 决定复位后哪个物理 Bank 映射到高地址、成为启动 Bank。
- 代码镜像与向量所在的 CPU 地址由链接器决定。两 Bank 不是两套同时执行的 CPU。

[BSP 配置](src/smc_gen/r_config/r_bsp_config.h#L446-L462) 里 BSP_CFG_CODE_FLASH_BANK_MODE=0 是 Dual，1 才是 Linear；BSP_CFG_CODE_FLASH_START_BANK=0 选 Bank 0。生成的 [vecttbl.c](src/smc_gen/r_bsp/mcu/rx26t/vecttbl.c#L72-L125) 将双 Bank 模式合入 MDE 值，并选择 BANKSEL。下面是配置/源码推导的地址映射，而不是本仓库已经执行的切换结果。

![双 Bank 地址映射](docs/images/bank-map-zh.svg)

| CPU 地址范围 | 大小 | 初始化映射 |
|---|---:|---|
| 0xFFF80000–0xFFFBFFFF | 256 KiB | Bank 1 |
| 0xFFFC0000–0xFFFFFFFF | 256 KiB | Bank 0 |
| 0xFFFFFF80–0xFFFFFFFB | 124 B | 高 Bank 的异常向量区域 |
| 0xFFFFFFFC–0xFFFFFFFF | 4 B | 高 Bank 的复位向量 |

每个 Bank 共 22 个擦除块（14 × 16 KiB + 8 × 4 KiB = 256 KiB）；Code Flash 最小编程单位 128 B，Data Flash 最小编程单位 4 B、擦除块 64 B，256 块共 16 KiB。这些是 [RX26T Flash target 定义](src/smc_gen/r_flash_rx/src/targets/rx26t/r_flash_rx26t.h#L27-L49)，不是 Configuration Set 命令的传输长度。

链接器 [clnk](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.clnk) 把 PResetPRG 放在 0xFFFC0000，历史镜像的复位向量正好是原始字节 00 00 FC FF，即 little-endian 的 0xFFFC0000。如果未来你要把另一个物理 Bank 作为启动 Bank，必须确认它的映像及向量在重新映射后也正确指向代码。**只改 BANKSEL 不会凭空生成第二份可启动程序。**

驱动另有 [flash_toggle_banksel_reg](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5.c#L455-L540)，公共接口也定义 FLASH_CMD_BANK_GET / FLASH_CMD_BANK_TOGGLE（[枚举](src/smc_gen/r_flash_rx/r_flash_rx_if.h#L354-L355)），但是当前 main 并不调用这些接口。

## 3. 四份 MOT 文件藏着的差别

最容易忽视的是工程里同时存在三份只有选项区的文件，以及一份完整程序镜像。MOT 是文本形式的 Motorola S-record；它记录地址、数据和校验字节，不是把整个 512 KiB Flash 平铺在文件中。

以下是从本仓库四份文件逐条解析的结果，核对了每行字节计数与 8-bit 校验和（含校验字节的低 8 位字节和为 0xFF），也排除了重复数据地址。地址字段按记录格式表示，32 位选项值则按当前 little-endian 目标解释。没有读取实际芯片。

| 文件 | 数据记录 | 实际有地址的数据 | 覆盖范围 |
|---|---|---:|---|
| [111.mot](111.mot) | 12 × S3 | 192 B | 0x00120040–0x001200FF |
| [222.mot](222.mot) | 12 × S3 | 192 B | 同上 |
| [666.mot](DefaultBuild/666.mot) | 12 × S3 | 192 B | 同上 |
| [程序 MOT](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.mot) | 6 × S2 + 714 × S3 | 11,378 B | 48 B 选项区 + 11,330 B Code Flash（稀疏地址） |

四份合计 764 条记录（含 S0/S7），全部离线通过记录校验。记录校验并不能证明镜像的启动能力、内容完整性、签名或写入成功。

| 32 位选项地址 | 字段 | 111 | 222 | 666 | 完整程序 MOT |
|---|---|---|---|---|---|
| 0x00120064 | MDE | FFFFFF8F | FFFFFF8F | FFFFFF8F | FFFFFF8F |
| 0x00120068 | OFS0 | FFFFFFFF | FFFFBF21 | FFFFBF21 | FFFFFFFF |
| 0x0012006C | OFS1 | FFFFFFFA | FFFFFFFB | FEFFFFFB | FFFFFFFA |
| 0x00120090 | BANKSEL | FFFFFFFF | FFFFFFFF | FFFFFFFF | FFFFFFFF |

111 → 222 只有 3 个数据字节改变（0x120068、0x120069、0x12006C）；222 → 666 只有 1 个字节改变（0x12006F）。这说明三份小文件不是三套能启动的固件，而是决定复位配置的不同字节组合。特别是 666 将 OFS1 bit 24 从 1 改为 0；BSP 注释要求该保留位写 1，不能由于记录校验正确就把它当作可安全烧录的镜像。

**调试陷阱：** 完整程序 MOT 里的 OFS0/OFS1 和 111 一致；runtime 写入的数据却和 222 的 OFS0/OFS1 相同。如果调试器下次下载时重新编程 option memory，刚才看到的 runtime 状态可能被覆盖。对照文件不等于证明某个工具默认一定重写，实际要看下载策略。完整程序 MOT 的 SPCC 和 IDCODE 相关区也不是全 FF；三份小文件该区全 FF，不能视为等价的保护策略。本文不展开固定身份校验字节。

### 为什么 OFS0 和 OFS1 的这几个字节值得盯紧

从 [r_bsp_config.h 字段定义](src/smc_gen/r_config/r_bsp_config.h#L372-L407) 可解读：

| 字段 | 111 / build | 222 / runtime 目标 | 差异 |
|---|---|---|---|
| OFS0.IWDTSTRT (b1) | 1 | 0 | 复位后由停止改为自动开始 |
| OFS0.IWDTTOPS (b3:b2) | 3 | 0 | 从 16,384 周期设置变为 1,024 周期设置 |
| OFS0.IWDTCKS (b7:b4) | F | 2 | /128 变 /16 |
| OFS0.IWDTRSTIRQS (b12) | 1 | 1 | 复位方式不变 |
| OFS0.IWDTSLCSTP (b14) | 1 | 0 | 睡眠计数停止控制改变 |
| OFS1.LVDAS (b2) | 0 | 0 | 均选择复位后启用电压检测 |
| OFS1.VDSEL (b1:b0) | 2 | 3 | 名义选择值 2.83 V → 4.22 V |

如 IWDT 振荡器为配置文件列出的名义 120 kHz，新的超时数量级可估算为 1024 × 16 / 120000 ≈ 136.53 ms；此公式只演示计数与分频，振荡器实际偏差、窗口限制、启动时序均需按手册和板上实测确认。当前工程没有 IWDT 刷新逻辑，因此若这些新设置确实生效，可能引发复位循环。LVD0 的 4.22 V 是名义选择值，实际下降/上升阈值有规格范围；也不适合不经评估在 3.3 V 板上使用。

## 4. 为什么这么小的主程序，却涉及 Flash 驱动改造

从 [main](RX26TFCDFP_DualBank_OFS_OTA.c#L36-L57) 跟下去：

1. 调 R_FLASH_Open()，失败进入死循环。
2. 清 PSW.I（屏蔽可屏蔽中断）。
3. 调 flash_LVD0_IWDT_DualMode_set() 和 flash_IDCODE_set()。
4. 置 PSW.I，进入最终循环。

没有串口协议、下载主机、后台调度或 reset 指令；另外局部变量 i 未初始化且不是 volatile，i++ 不能充当可靠的计时/执行证据。

两个自定义函数在 [r_flash_type5.c L542–656](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5.c#L542-L656)，声明在 [r_flash_type5_if.h](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5_if.h#L64-L65)。代码使用 DF P/E 模式执行 Configuration Set，FSADDR 是 Flash 命令的地址参数，不能直接当普通 Data Flash 写入地址。

![Flash Configuration Set 命令和 RAM 重定位](docs/images/configuration-sequence-zh.svg)

**读命令序列，而不是把它当万能写寄存器：** 代码向命令区发送 0x40, 0x08，接下来是 8 个 16-bit word，最后 0xD0，等待 FSTATR.FRDY。两次命令的 FSADDR 分别为 0x60（TMINF/MDE/OFS0/OFS1 组合）和 0x50（IDCODE 对应 16 B 区域）；后一函数的注释沿用上一函数的寄存器名称和地址，不应照抄当成真实目的地址。前一次发送的 8 个半字中 MDE 为 0xFF8F / 0xFFFF，OFS0 为 0xBF21 / 0xFFFF，OFS1 为 0xFFFB / 0xFFFF，其余 TMINF 半字写 FFFF。**这是对已有代码的静态解释，不是建议直接复制固定数据进行烧录。** 每个操作会覆盖一个配置单元，因此生产实现要核对同单元其他字段、保留位、写入约束与保护政策。

[flash_pe_mode_enter / exit](src/smc_gen/r_flash_rx/src/r_flash_fcu.c#L289-L374) 实现 P/E 与 Read Mode 的迁移；自定义函数轮询 FRDY，即使 [FLASH 配置](src/smc_gen/r_config/r_flash_rx_config.h#L34-L83) 中 CF/DF BGO 都开启也没有变成异步处理。Type 5 驱动 [超时公式](src/smc_gen/r_flash_rx/src/r_flash_fcu.h#L61-L64) 在 ICLK 120 MHz、FCLK 60 MHz 下得到约 1,120,000 次计数（源码浮点计算再转换，非 1,120,000 μs）；没有实际 CPU 单次循环耗时、也没有示波器记录。超时分支发强制停止，但随后还存在没有第二个边界的 FRDY 等待。

### ROM 中的代码，为什么还需要复制到 RAM

如果正在执行的代码所在的物理 Bank 不能同时满足配置操作的读写限制，执行 FLASH 指令的关键路径就不能在该 Bank 内随意取指。项目中 FLASH_CFG_CODE_FLASH_RUN_FROM_ROM=1 允许相应 Flash 路径从 ROM 工作，却没有关闭 Dual Mode 专用 RAM 段。

[Flash Open 和代码复制函数](src/smc_gen/r_flash_rx/src/r_flash_rx.c#L108-L184) 会将 PFRAM2 的内容复制到 RPFRAM2。与历史 [linker MAP](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.map#L49-L126) 对上：

| 归属 | 历史 MAP 起止地址 | 大小 |
|---|---|---:|
| PFRAM2（ROM 原像） | FFFC2977–FFFC2BC4 | 0x24E = 590 B |
| RPFRAM2（RAM 执行段） | 00001CEC–00001F39 | 590 B |
| flash_write_faw_reg | 00001CEC | 0x98 B |
| flash_toggle_banksel_reg | 00001D84 | 0x96 B |
| flash_LVD0_IWDT_DualMode_set | 00001E1A | 0x8C B |
| flash_IDCODE_set | 00001EA6 | 0x94 B |

四个函数尺寸相加刚好 590 B（[符号表](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.map#L238-L248)），是比仅看配置宏更直观的链接证据。链接输出 RAMDATA 0x1F33 = 7,987 B、ROMDATA 0x731 = 1,841 B、PROGRAM 0x2541 = 9,537 B，是 2025-10-26 22:56:25 历史构建统计；它不是一次新的 CS+ 编译，更不是硬件测量。ROM/RAM 两个名字指向同一段函数镜像的装载与运行位置，不是两个独立实现。还需审查调用链、常数、向量和中断处理；仅凭 MAP 中这几个函数在 RAM，不能证明所有执行路径安全。

## 5. 导入和阅读顺序：不要一来就按 Run

| 步骤 | 离线验证 | 若以后需要专用样板验证，应该额外留下的证据 |
|---|---|---|
| ① 打开工程 | CS+ 打开 .mtpj，选 RX26T Dual 目标，确认 CC-RX 版本与 Smart Configurator | 芯片丝印、真实供电、FINE 接口、工具版本 |
| ② 保护已有实验 | 先备份并比较 src/smc_gen；自定义函数不在用户业务层，重新生成可能覆盖它们 | 不覆盖样板原镜像；确认合法恢复途径、选项区读回与 ID/工具策略 |
| ③ 编译产物检查 | MAP 中检查 Reset、option addresses、ROM/RAM 段；核对 MOT 的稀疏范围与记录校验 | 比较新的 MAP/MOT，保留编译日志，但不要直接烧录本项目默认选项 |
| ④ 评估配置迁移 | 离线比较 MDE、OFS0、OFS1、BANKSEL 与保护设置，保留合法保留位 | 在可恢复的专用样板上由负责人审批后验证，记录每次操作的前后读回和复位原因 |
| ⑤ 判断有没有闭环 | 当前源码没有 BANK 切换、复位或第二次启动证据 | 单独验证两份镜像的完整性、复位后的启动选择、失败恢复及断电场景 |

运行前还要记住：[main](RX26TFCDFP_DualBank_OFS_OTA.c#L40-L55) 没有处理两个自定义 flash 函数的返回值；[命令退出](src/smc_gen/r_flash_rx/src/r_flash_fcu.c#L356-L374) 的返回值也未被自定义函数捕获。FRDY 置位并不等于无错误，底层锁定、超时和供电问题都可能存在。当前屏蔽中断的时间也未量化，不可把这段实验接到运行中的电机控制环上，更不能宣称“升级过程中 PWM 不受影响”。

将来修正的检查单：

- R_FLASH_Open 及两个函数的返回和锁状态是否逐级保留？出错是否有安全退路？两个 P/E 命令是否串行互斥且终止有界？
- 保护区和固定 IDCODE 由谁负责授权、保管和恢复？不能用教程常量作为量产配置。
- Option 值变更中的保留位、同一配置块其他值是否保留？IDCODE 函数的陈旧注释是否修正？
- IWDT 自动启动后是否已有与窗口匹配的刷新路径？LVD 复位阈值是否匹配系统实际电压？
- 复位后的 MDE/BANKSEL/OFS 是否符合预期？下一次调试下载是否覆盖此前的设置？镜像是否独立校验？

## 6. 读源码及历史证据，不要只读文件名

| 入口 | 用于什么 |
|---|---|
| [主程序](RX26TFCDFP_DualBank_OFS_OTA.c) | 实际调用链与停止位置 |
| [SCFG](RX26TFCDFP_DualBank_OFS_OTA.scfg) / [MTPJ](RX26TFCDFP_DualBank_OFS_OTA.mtpj) | 设备、时钟、选项、编译设置 |
| [BSP 配置](src/smc_gen/r_config/r_bsp_config.h) / [生成的选项常量](src/smc_gen/r_bsp/mcu/rx26t/vecttbl.c) | 编译/下载路径、选项字地址 |
| [FIT 5.22](src/smc_gen/r_flash_rx/readme.txt) / [Type 5 实现](src/smc_gen/r_flash_rx/src/flash_type_5/r_flash_type5.c) | P/E 配置命令及 Bank 选择函数 |
| [链接命令](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.clnk) / [历史 MAP](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.map) / [历史 MOT](DefaultBuild/RX26TFCDFP_DualBank_OFS_OTA.mot) | 对照执行地址及地址记录 |
| [五份 trash 快照](trash) | 实验过程历史：前三份 Type 5 文件包含 LVD/IWDT 设置函数但无 IDCODE 函数；后两份出现 IDCODE 函数；保留不覆盖 |

仓库没有 README 原稿，本文保持已有源、历史二进制、选项文件及 Renesas 原始许可头不变。官方继续阅读：[RX26T 产品和硬件手册入口](https://www.renesas.com/en/products/rx26t)、[RX26T Datasheet](https://www.renesas.com/en/document/dst/rx26t-group-datasheet)、[Flash FIT Application Note R01AN2184](https://www.renesas.com/en/document/apn/rx-family-flash-module-using-firmware-integration-technology)（版本可能新于仓库的 5.22；以目标版本文档和实际 MCU 手册为准）。

**复核范围：** 本文按父提交 7715353664db06a71bf03dccfab20dda15d2cb16 的项目配置、生成源、四份 S-record 与历史 MAP 静态整理；没有进行新的 CC-RX 编译、没有下载 MCU、没有改动目标芯片或测量波形。图是依据资料绘制的解释图，非实测示波器截图。
