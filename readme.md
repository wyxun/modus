# Modus V0.7

Modus 是面向单核裸机 MCU 的 C 框架。每个对象静态分配，启动时注册，随后由同一个前台循环轮询。中断可以投递事件，前台通过 Ring 传递完整消息。需要跨轮等待的驱动用 [MPT](src/mpt.h) 保存进度，时间由 [mtime](src/mtime.h) 提供。

[架构设计](docs/v0.7/architecture.md) · [公开接口](docs/v0.7/interfaces.md) · [从 V0.6 迁移](docs/v0.7/migration.md) · [代码体积与实机验收](docs/v0.7/performance.md) · [分阶段计划](docs/superpowers/plans/2026-12-31-modus-v0.7.md) · [软件验收](docs/v0.7/verification.md)

## 先运行双实例示例

在 V0.7 仓库根目录使用 GNU Make、GCC 和 GNU ld。核心库与主机示例无需初始化子模块。

```sh
make -C example/template test
```

看到 `PASS SensorA + SensorB` 和 `PASS calibration` 两行表示两个示例均通过。第一个程序使用模拟时钟，停止 A 再重启，检查 B 仍按自己的周期采样。第二个程序检查父流程取消后能否等到硬件空闲再释放资源。Windows 下可用 MinGW 的 `mingw32-make` 替换 `make`。

| 想做的事 | 入口 |
| --- | --- |
| 编写第一个 Class 和 Driver | [扩展双实例模板](docs/template.md) · [完整代码](example/template/main.c) |
| 在原生 switch 中挂起、取消、超时并清理资源 | [校准示例](example/template/calibration.c) · [运行说明](example/template/README.md) |
| 决定何时用事件、如何给消息区定大小 | [对象注册、事件与 Ring](docs/mbase.md) |
| 在 Linux 或 WSL 上测试串口和本地 Shell | [POSIX UART](example/posix_uart/README.md) 用 Python 3 和伪终端执行 `make -C example/posix_uart test` |
| 测试串口引导接收与重传 | [BLM](example/blm/README.md) 用内存模拟执行 `make -C example/blm test`，板级更新默认关闭 |

## 接入固件

核心使用 C11，MPT 需要 GNU C 的标签地址和间接跳转扩展。建议用 `-std=gnu11`。在应用的 Makefile 中设定 Modus 源码路径和模块开关，再引入 [modus.mk](modus.mk)。

```makefile
MODUS_ROOT := lib/modus
MODUS_USE_LOG := 1
include $(MODUS_ROOT)/modus.mk

C_SOURCES  += $(MODUS_SRCS)
C_INCLUDES += $(MODUS_INCLUDES)
CFLAGS     += -std=gnu11 $(MODUS_CFLAGS)
```

所有源文件使用同一份配置。升级或修改配置后全量重编。V0.7 的对象布局和启动接口已变化，迁移前请核对[迁移清单](docs/v0.7/migration.md)。

1. **保留注册表。** `MODUS_DECLARE_OBJECT` 在 `init_infos` 段生成记录。GNU ld 脚本需按指针对齐，保留 `KEEP(*(init_infos))` 和 `__start_init_infos`、`__stop_init_infos` 边界。参考[主机链接片段](tests/init_infos.ld)和[固件链接脚本](example/blm/port/stm32g4/linker.ld)。Arm Compiler 6 工程需保留同名执行域及 Base、Limit 符号。启用 LTO 或段回收后检查链接映射中的记录。
2. **接入时钟。** 板级先配置时钟和外设，再检查 `mtime_Init(hz)` 的布尔结果。Cortex-M 使用 HCLK 驱动的 1 kHz SysTick，在中断入口先调用 `mtime_OnSysTick()`，再执行板级服务和按需调用的 `modus_Clock()`。后者负责分发回调。请核对[计时和抢占约束](docs/v0.7/architecture.md#5-时间一致性与精度)。
3. **启动对象。** 没有默认 Flash 时用 `modus_t hw = {0};` 初始化。调用一次 `modus_Init(&hw)` 并检查返回值。部分初始化失败时会返回首个错误，应用决定是否继续运行已成功的对象。注册完成后再启用会向对象投递事件的中断。
4. **轮询前台。** 主循环反复调用 `modus_Run()`。每轮先调用 `mdi_Service()`，再按 ID 降序执行对象的 `Run`，最后轮询启用的 Shell 和波形模块。需要硬件定时的控制环仍由硬件触发。

## 按需启用模块

| Make 变量 | 默认值 | 用途 |
| --- | --- | --- |
| `MODUS_CLASS_CLOCK_ENABLE` | 1 | 设为 0 省去逐对象的 Clock 调用，保留 `mdi_Clock` 和已启用的波形钩子 |
| `MODUS_HOST` | 0 | 主机编译，示例见[模板 Makefile](example/template/makefile) |
| `MODUS_USE_LOG` | 0 | [MLog 和 Trace](docs/mdebug/mlog.md)，支持 `MLOG` 和 `MLOGF` |
| `MODUS_USE_ASSERT` | 0 | 启用 `MODUS_ASSERT` |
| `MSHELL_ENABLE` | 0 | [MShell](docs/mdebug/mshell.md) 命令行，`mshell_SetIO` 可指定输入输出 |
| `MWAVEFORM_ENABLE` | 0 | [MWaveform](docs/mdebug/mwaveform.md) 波形采集和传输 |
| `MSTORAGE_ENABLE` | 0 | [MStorage](docs/template.md#mstorage-配置) 将 RAM 数据保存至 Flash，自动检查依赖对象 Clock |

[MDI](src/mdi/README.md) 通过编译期绑定访问硬件。新增芯片支持时先读[设计约定](src/mdi/DESIGN.md)，再查[公共接口](src/mdi/core/README.md)、[可组合功能](src/mdi/feature/README.md)和[应用示例](src/mdi/examples/application.c)。

[MStudio](https://github.com/wyxun/mstudio) 可查看波形、日志和 Shell。参见[用户手册](docs/mstudio/user_manual.md)、[下位机集成](docs/mstudio/mcu_integration.md)和[工作台架构](docs/mstudio/architecture_design.md)。

## 运行回归

在仓库根目录执行 `python tests/check_v07.py`。该[入口](tests/check_v07.py)串行运行时钟、MPT、消息与事件、存储、调试、MDI、模块裁剪和示例测试。主机需 Python 3、GNU Make、GCC、G++、支持 Arm 和 RISC-V 的 Clang 以及 LLVM 工具。Linux 或 WSL 还会运行 PTY 串口测试。`SKIP` 行标明需另外提供的工具和板级代码。目标编译与链接可用 `python tests/test_cross_build.py arm-clang` 单独验证。

主机回归覆盖软件行为。目标板的中断延迟、PWM 写入时刻和 Flash 擦写仍需按实际工程验证。[版本历史](docs/version.md)保留旧版记录，早期工程可查阅 [GMSI 迁移背景](docs/upgrade_guide_gmsi_to_modus.md)。

[Apache License 2.0](LICENSE)
