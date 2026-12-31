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
| MPT | 原生 switch、交错实例、超时、取消等待、错误优先级、重试及逆序清理通过。Windows 的 Clang 21.1.8 缺同目录 LLD，主机 Clang LTO 在 Ubuntu 完成。Arm Clang 19.1.5 和 AC6.21 的 Cortex-M4 产物已在 QEMU 执行，含 LTO |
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

## 尚需实板验收

软件验收未连接硬件，未烧录、使能电机、擦写真实 Flash 或执行固件跳转。G431、F413 的最坏中断响应和 PWM 写入余量需在实际时钟、外设和负载下测量。CH592 的 SysTick 重装与清标志、各板低功耗及时钟重配也需按产品配置确认。请按[性能记录与实机清单](performance.md)分开核对模拟器统计、静态代码体积和硬件周期。产品切换与回退步骤见[迁移清单](migration.md)。
