# V0.7 的 Cortex-M4 代码体积与实机验收

用 Clang 19.1.5 构建的最小计时程序涵盖初始化、SysTick 记账、原始 Tick 和微秒读取。它的 `.text` 从 1582 B 降到 512 B，减少 1070 B（67.6%）。单个 `modus_base_t` 少用 48 B。原始 Tick 读取连同辅助函数从 152 B 降到 148 B，两版在这条路径上只差 4 B。

**目前只有交叉编译、链接与反汇编结果。** 尚未测量板上周期数、ADC 最晚响应或 PWM 写入时刻。下列字节数与静态指令数都不能换算为最坏执行时间。

## 复现

在 Modus 根目录运行 [measure_time_codegen.py](../../tests/measure_time_codegen.py)。使用 Python 3 标准库与 Arm 裸机 LLVM 工具链。将配套的 `clang`、`ld.lld`、`llvm-size`、`llvm-objdump` 放入 PATH，工具链需提供目标 C 头文件。测旧版还需要目标编译器运行库。脚本只在临时目录构建，不执行生成的 ELF。

```sh
python tests/measure_time_codegen.py
```

若要同时测旧版，把 `../modus-0.6` 换成独立的基线源码目录。可用已检出的工作树或含两个子模块源码的归档。仅测 V0.7 时不读取旧库。

```sh
python tests/measure_time_codegen.py --baseline ../modus-0.6
```

| 本次输入 | 提交 |
| --- | --- |
| Modus V0.6.1.8 | `45e42b6a2deecf3cf06aefdf74779c853f7df745` |
| 基线 `lib/perf_counter` | `72427d711c4074d706c8ba744fd0a0948ed40b75` |
| 基线 `lib/plooc` | `b75a11671705ff5b42c2e6d20eb11938bf35a090` |

两版均使用 `--target=arm-none-eabi -mcpu=cortex-m4 -mthumb -Os -std=gnu11 -fno-lto -ffunction-sections -fdata-sections`。关闭日志、断言、Shell 和波形。每个源文件独立编译，旧版使用 Modus 的 `perfc_port.h`。链接用 LLD、`-nostdlib`、`--gc-sections` 和 Clang 选出的目标运行库。本次为 `libclang_rt.builtins.a`。换工具链或打开 LTO 后应重新测量。

两组入口分别传入 170 MHz 和 200 MHz。旧版覆盖弱时钟函数并调用 `perfc_init(true)`，新版调用 `mtime_Init(hz)`。假定板级已配置 HCLK 驱动的 1 kHz SysTick，预期 `LOAD` 分别为 169999 和 199999。频率是计时模块的运行时输入，两组代码体积和指令计数相同。脚本没有模拟寄存器或验证实际频率。

## 时间模块

`llvm-size -A` 按段求和，单位为字节。目标文件列出 `perf_counter.c + src/arch/perfc_port.c` 或 [src/mtime.c](../../src/mtime.c) 的全部代码，含未被引用的 API。最小程序只保留入口、计时函数及其链接依赖，包含旧库的构造器和实际拉入的除法例程。两种口径均不含调度器、板级服务和启动文件。

| 产物 | `.text` | `.ARM.exidx` | `.init_array` | `.data` | `.bss` |
| --- | ---: | ---: | ---: | ---: | ---: |
| V0.6 目标文件合计 | 2278 | 392 | 4 | 8 | 68 |
| V0.7 目标文件 | 734 | 80 | 0 | 0 | 16 |
| V0.6 最小程序 | 1582 | 16 | 4 | 8 | 80 |
| V0.7 最小程序 | 512 | 16 | 0 | 0 | 16 |

链接器会对齐变量，因此旧版链接后的 `.bss` 比各输入段之和大。表中 `.text` 不含展开索引、构造器表、数据初值和其他段。实际固件可能从别处引用同一除法例程，应用节省的 Flash 和 RAM 要以整板链接映射为准。

### 反汇编

`llvm-objdump` 按链接后函数符号范围统计本体，包含所有分支、填充指令和异常路径。最后一列沿具名直接分支递归统计被调函数，每个符号在该行只计一次。多行共享的函数不能重复相加。间接调用不在该统计范围内。

| 操作 | 函数 | 本体 B | 静态指令数 | `cpsid` | `__aeabi_ldivmod` 调用点 | 含辅助函数 B |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 记账 | `perfc_port_insert_to_system_timer_insert_ovf_handler` | 202 | 60 | 2 | 2 | 950 |
| 记账 | `mtime_OnSysTick` | 50 | 21 | 0 | 0 | 50 |
| 原始 Tick | `get_system_ticks` | 104 | 34 | 1 | 0 | 152 |
| 原始 Tick | `mtime_RawNow` | 148 | 56 | 0 | 0 | 148 |
| 微秒 | `get_system_us` | 138 | 44 | 1 | 1 | 920 |
| 微秒 | `mtime_Now` | 136 | 50 | 0 | 0 | 136 |

旧版的 `__aeabi_ldivmod`、`__divmoddi4`、`__udivmoddi4` 分别占 20、92、622 B。记账与微秒读取共用这 734 B。新版三个入口均未生成函数调用，微秒读取有一条 `udiv`。四个时钟状态字集中在 `s_tClock` 中，汇编用同一个基址加偏移访问它们。

`mtime_RawNow` 内联了对挂起、抢占和计数跨圈的处理，函数本体比旧版多 22 条静态指令。实际执行哪些分支、是否重采样都取决于读数时机。微秒结果从有符号 64 位变为无符号 32 位，约 71 分 35 秒回绕，迁移时按[接口约定](interfaces.md)比较无符号差值。

## 对象与中断相关代码

用目标编译器的 `sizeof` 生成独立数组，从目标文件读取长度。数组经段回收移除。ILP32 下 `modus_base_t` 从 80 B 降到 32 B，`modus_base_cfg_t` 从 28 B 降到 20 B。配置可在初始化后释放，不能把它的差额一并算作每个对象的常驻 RAM。每个活动的 `mpt_t` 占 8 B。以上不计接收区、共享接口表、Driver 和其他业务状态。

| 函数本体 | V0.6 字节 / 指令 | V0.7 字节 / 指令 |
| --- | ---: | ---: |
| `mbase_EventPost` | 82 / 32 | 68 / 27 |
| `mbase_EventPend` | 36 / 14 | 36 / 14 |
| `modus_Clock` 默认配置 | 64 / 28 | 54 / 22 |
| `modus_Clock` 关闭 Class 分发 | 无此开关 | 20 / 7 |

两版事件操作在 Cortex-M4 都生成 `ldrex` 和 `strex`，实际重试次数取决于抢占。按 ID 投递还要查找接收者。V0.7 默认的 `modus_Clock` 先调用 `mdi_Clock`，再遍历对象，对非空回调执行 `blx`。设置 `MODUS_CLASS_CLOCK_ENABLE=0` 并关闭波形后，只保留就绪检查和到 `mdi_Clock` 的尾跳转。表中本体均未计入被调用的板级代码，静态长度无法反映对象数量或回调工作量。

## 实机验收清单

| 独立记录项 | STM32G431，170 MHz | AT32F413，200 MHz |
| --- | --- | --- |
| SysTick 记账周期及完整中断占用 | 未测 | 未测 |
| 原始 Tick、微秒和未到期轮询的周期 | 未测 | 未测 |
| 硬件触发至 ADC 中断入口的最大延迟 | 未测 | 未测 |
| 相对 PWM 基准的最晚写入与退出时刻 | 未测 | 未测 |

- [ ] 固定两版的时钟、优化、存储器等待、外设、优先级、对象数量和负载。记录固件提交、链接映射和测量窗口。保持 ADC 能抢占 SysTick。按 [SysTick 接管前提](architecture.md#5-时间一致性与精度)核查所有可抢占 SysTick 且读取时间的 ISR 都处于同一抢占级。只有 mtime 可读取 `CTRL`，探针和调试窗口也须避开该寄存器。
- [ ] 用独立周期计数器或外部采集校准空测量开销。分别记录记账钩子、完整 SysTick、两种读时、未到期轮询和事件投递。报告样本数、空测量值、中位数和观测最大值。区分旧流程使用的软时钟、原始 Tick 或微秒 API。
- [ ] 扫描采样触发与 SysTick 的相对相位，覆盖过零前后、pending、记账被抢占和连续读取。用独立参考时钟检查原始计数连续、无漏拍或重复补偿，微秒按模回绕。计入所有抢占后，整条 SysTick 必须在下一次过零前结束。
- [ ] 在板级允许的测试条件下，用硬件触发或相位捕获作共同基准，分别记录 ADC 入口、最后一次 PWM 写入及控制中断退出。保留原有保护和失帧检查，按各板既有截止时间核对余量。仅有中断内部耗时无法发现入口等待，任一截止时间缺少证据时保持待验收。
