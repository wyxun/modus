# Modus V0.7 软件验收

本轮运行代码固定到 `7e7ae5515af8c103ddfb54ef9f1bc16edf152fc5`。维护基线是 `V0.6` 的 `45e42b6a2deecf3cf06aefdf74779c853f7df745`。两个版本可独立检出。`refactor` 上的验收记录可以晚于模板引用的提交，检查差异时以 `src/`、`modus.mk` 和 `example/` 为准。所有主线保持原状。

## 可重复的测试

从候选提交分别导出 Windows 和 Linux 测试副本，不复制旧库、历史构建目录或子模块。执行以下命令时先进入仓库根目录，为归档和解压选择新的输出路径。回归脚本会调用 GNU Make、GCC、G++、Clang、LLD 和 LLVM 工具。带 `--require-qemu` 的命令要求安装 ARM 用户态 QEMU。

```sh
git archive --format=zip --output=../modus-src.zip HEAD src tests example modus.mk
python -m zipfile -e ../modus-src.zip ../modus-check
cd ../modus-check
python -B tests/check_v07.py
```

本次另在 Windows 使用 Keil 的 armclang 和 Ubuntu 下的 QEMU。Linux 下单独覆盖 Clang 的主机构建组合。板级 MDI 回归使用与 V0.7 适配的模板检出目录，包含所需的 CMSIS 文件。

```powershell
python -B tests/check_v07.py --armclang armclang --wsl Ubuntu --require-qemu
python -B tests/test_mringbuf.py --arm-gcc arm-none-eabi-gcc
$env:MODUS_TEMPLATE_ROOT = '../modus_template-v07'
python -B src/mdi/tests/run_tests.py
```

```sh
python3 -B tests/check_v07.py --require-qemu
python3 -B tests/test_build.py --cc clang
python3 -B tests/test_build.py --cc clang --lto
```

| 检查 | 本轮结果 |
| --- | --- |
| 主机和模块裁剪 | Windows MinGW GCC 15.2 与 Ubuntu GCC 13.3 分别通过完整入口。Ubuntu Clang 18.1.8 也通过 8 个主机组合，普通、LTO 各一次。组合含无对象、断言、日志、Shell、波形、存储、全功能和故意错位的启动表 |
| mtime | 170/200 MHz 等多组寄存器模型通过。覆盖过零、pending、可抢占发布点、微秒与毫秒回绕。M0、M4、RV32 汇编检查未发现时钟路径屏蔽中断或调用 64 位除法库 |
| MPT | 原生 switch、交错实例、超时、取消等待、错误优先级、重试及逆序清理通过。Windows 聚合入口因 Clang 21.1.8 同目录缺 LLD 跳过该项，另用临时的同版 LLD 调用 `test_mpt.py` 的 `host`，Windows 和 Ubuntu 均已跑通 Clang LTO。Arm Clang 19.1.5 和 AC6.21 的 Cortex-M4 产物已在 QEMU 执行，含 LTO |
| 对象与通信 | 验证初始化失败回滚、重复 ID、不可重入启动、降序调度、整包跨圈及短接收区。每种 Class Clock 开关各执行 100000 轮并发投递与取走 |
| UART 字节流 | Arm GCC 8.2 在 `-O2` 和 `-O3` 的固定队列内联场景均先访问数据再发布游标。覆盖单字节、批量、窥读、丢弃、跨圈和 32 KiB 队列 |
| 持久化 | 正常启动、短读、坏 CRC、超时保存、重置、超长记录、共享设备上锁失败及显式恢复通过。共享故障还用 Clang ASan、UBSan 和 LTO 复测 |
| 调试与 MDI | Trace 格式、RTT、无日志时的 Shell 回显、波形反压和停采排空通过。单独指定模板根目录后，主机 GCC 和 Clang 均通过模板及 G431 的 MDI 集成测试 |
| 示例 | 双实例、校准的取消和超时、Linux PTY 原始串口与 Shell 恢复通过。BLM 两配置各 19 项内存模拟通过 |

聚合入口的 `SKIP` 行只声明该次运行缺少的可选条件。Linux 负责 POSIX 串口，Windows 负责 AC6。未指定模板目录时，只执行独立 MDI 测试。

## 固件编译与链接

目标编译器须提供匹配的 C 库与运行库，AC6 需配套 armlink。按已安装的可执行文件名调整 `--cc`。每条命令都构建 7 种配置，并对每种配置开关一次 LTO。

```sh
python -B tests/test_cross_build.py arm-clang
python -B tests/test_cross_build.py arm-gcc --cc arm-none-eabi-gcc
python -B tests/test_cross_build.py ac6 --cc armclang
python -B tests/test_cross_build.py rv32 --cc riscv32-wch-elf-gcc --march rv32imac_zicsr
make -C example/blm arm-check
make -C example/blm arm-check ARM_OPT="-Oz -flto"
```

- Cortex-M4 使用 Arm Clang 19.1.5、GNU Arm 8.2 和 Arm Compiler 6.21，共 42 项。RISC-V 采用 WCH GCC 12.2 与 15.2，分别选取 `rv32imac_zicsr`、`rv32imc_zicsr`、`rv32imac_zicsr_xw`，共 84 项。**合计 126 项均通过**。检查了链接表边界、逐条记录、异常入口、未解析符号和意外的运行库依赖。`tests/cross_build/firmware.c` 只供链接检查。
- 补充用 QEMU 8.2.2 运行 GNU Arm 和两版 WCH GCC 编译的 `src/tests/test_mpt.c`。Cortex-M4 与标准 RV32IMAC、RV32IMC 共五种工具链和指令集组合，每组覆盖五种优化选项及两种条件编译布局，50 次运行通过。WCH 专有指令集只做编译链接检查。
- BLM 的 `at32f4` 对应 AT32F407，`stm32g4` 对应 STM32G431。`-Oz` 的二进制大小分别为 4664 B 和 4220 B，`-Oz -flto` 下分别为 3624 B 和 3324 B。向量表和注册记录检查通过，保持默认禁止板级更新。

另用 Unicorn 2.1.4 对同一份 `src/mtime.c` 编译出的五份 Cortex-M4 ELF 做指令边界插入测试。Clang 19.1.5 和 GCC 8.2 各测 `-Os`、`-O2`，AC6.21 测 `-Os`。通过 770 次记账过程中高优先级嵌套读时，以及 9560 次前台读时过程中过零。模型分别让中断保持 pending 或完整执行，比较原始计数、微秒和毫秒。又在独立副本中分别移除 pending 补偿、COUNTFLAG 处理、读者重试、半圈补偿或调换发布与确认的顺序，五种错误均被检出。模拟中各次采样使用指定相位，不代表总线时间或实机最坏响应。

## 下游交付与复查

联合构建从下表所列提交导出，使用模板所固定的厂商 SDK。未读取现有工程的 `config.local.mk` 或历史目标文件。三个项目均在独立工作树，均未合入主线。

| 仓库 | 分支 | 基线 | 本轮核对提交 |
| --- | --- | --- | --- |
| `modus` | `refactor` | `45e42b6` | `7e7ae5515af8c103ddfb54ef9f1bc16edf152fc5` |
| `mfoc` | `compat/modus-v07` | `885f075` | `338dcaee66a770cdd09b03b0f5d12fc6fb018450` |
| `modus_template` | `codex/modus-v07` | `4e0110d` | `3c33746f79b4b20c6ee1596320e1fd6c1b411140` |

模板中 `modus` 和 `mfoc` 的 gitlink 分别指向表中运行代码和算法库。`refactor` 后续仅补充文档。MFOC 使用独立 C11 状态机，高频 `Step` 保持同步，MPT 只参与前台操作。`MFOC_USE_PERFC_FSM=1` 仅供自备旧头文件的兼容工程显式选择。V0.7 不启用该选项。切换前端、数值后端或 ABI 选项时，应全量重编应用、算法库、板级适配和中断代码。

- MFOC 工作树的独立验收覆盖 45 组构建、14 组虚拟电机、48 组联调及 16 组目标链接。另从提交导出，复跑 32 次联合测试，包含 FLOAT、FIXED、170/200 MHz、两种预装载配置、LTO 和 ASan/UBSan。两组结果有重叠，分别计数。
- 模板窗口记录五个目标共 102 份 ELF 检查，含同配置的重复构建。另从提交复编 15 份 ELF，全部通过中断向量、启动表和相应 ABI 检查，另验 AC6.21 下 F407 的四份 AXF。MDI 接入模板后，GCC、Clang 各通过 70 项检查。
- 用 11 条命令回放 G431 的 HAL 时钟、ADC2 初始化失败与 PWM 预装载，F413 的 Hall、失帧、Break 和辨识命令，F407 的 DMA 与 Bank 2 短写，F421 的 UART 交接，CH592 的异常入口和时钟失败。对 G431、F413 两份 ELF 内的时基函数再做 336 次记账抢占和 3680 次读时过零注入。均在模拟器内完成。

### 复查方法

确保本地能获取三个提交和相应的 SDK。发布前先提供 Modus 和 MFOC 的提交，再提供引用它们的模板。只验证本地开发版本时，从各自的本地仓库取得提交，不要把未发布的子模块当成远端已有的依赖。进入模板工作树核对以下输出。

```sh
git ls-tree HEAD -- modus mfoc
git submodule status -- modus mfoc
python -B tools/tests/test_template_v07.py -v
python -B tools/tests/test_uart_shell.py -v
python -B tools/tests/test_f407_dma.py -v
```

板级命令见模板提交的 `docs/modus-v07.md`。本轮复查有三项容易漏掉的条件。

1. CH592 使用相同版本的 Clang 和 LLD。本次 PATH 里的 LLD 19.1.5 无法链接 Clang 21.1.8 生成的位码，切换到 LLD 21.1.8 后通过。回放时除 ELF 外另需同目录下的 `template.bin`。
2. F407、F421 串口交接回放均须用 `OPT="-Os -DUSERCONFIG_MSHELL_ON_SERIAL=1"` 编译。验证 F407 NVS 时另建目录，传入 `'--eval=LDFLAGS+=-Wl,-u,port_nvs_read,-u,port_nvs_write'`。确认回放报告 `F407 NVS`，防止未使用的函数被裁掉而跳过验证。
3. F413 诊断回放启用 `MFOC_COMMISSIONING_ENABLE=1 MFOC_RS_DIAGNOSTIC=1` 和日志、Shell，使用 `--hall-check`。确认带尾参的查询不会启动辨识，合法命令在 Break 有效时被阻止。

厂商启动汇编在 AC6 有 A1950W 弃用告警，CH592 SDK 的 `_sbrk` 有空指针算术告警。本轮未修改厂商代码。

恢复旧项目时，取回旧工程原始的两个子模块指针，使用与之配套的库配置。`V0.6` 可继续单独维护。禁止在已链接的工程中混用两个版本的对象布局或复用旧的 MPT 上下文。

## 尚需实板验收

软件验收未连接硬件，未烧录、使能电机、擦写真实 Flash 或执行固件跳转。G431、F413 的最坏中断响应和 PWM 写入余量需在实际时钟、外设和负载下测量。CH592 的 SysTick 重装与清标志、各板低功耗及时钟重配也需按产品配置确认。请按[性能记录与实机清单](performance.md)分开核对模拟器统计、静态代码体积和硬件周期。产品切换与回退步骤见[迁移清单](migration.md)。
