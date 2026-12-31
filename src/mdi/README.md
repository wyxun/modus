# MDI：面向应用的静态硬件接口

MDI（MODUS Device Interface）把 MCU 能直接完成的硬件工作抽象成**编译期资源**：
应用使用一个资源 token，编译器根据芯片实例绑定生成对应的寄存器访问。资源不通过
设备编号查找，也不保存对象、`void *` 上下文或运行时函数表，因此热路径可以展开为
与手写寄存器代码相同的 `static inline` 访问。

这套接口的目标是让上层调用硬件工作，而不是适配某一家 MCU 厂商的 HAL。GPIO、采样
帧、PWM、I2C、SPI 和 FOC 组合能力由公共契约描述；引脚、寄存器、触发源、DMA 和安全
状态由 `peripheral/<chip>/mdi/` 的芯片绑定提供。

框架的稳定设计规范见 [MDI 框架设计](DESIGN.md)；本文负责应用接入、API 速查和示例。

## 先看目录边界

```text
modus/src/mdi/
├── mdi.h                 应用默认公共入口
├── core/                 芯片无关契约与编译期绑定模板
├── feature/              可组合的协议/领域能力
├── examples/             芯片实例上的调用示例
├── tests/                最小契约、负编译和汇编检查
└── legacy/               旧对象/函数指针接口，仅供迁移期显式使用

peripheral/<chip>/mdi/
├── backend.h             芯片寄存器操作
├── instance.h            引脚、通道和资源 token 的绑定
├── state.c                DMA、Stream 等板级共享存储
├── service.c              mdi_Init/mdi_Service/mdi_Clock 的板级维护实现
└── pwm.h / i2c.h         芯片外设扩展和生命周期
```

职责边界是静态源码边界，不是运行时调用层。应用通常包含：

```c
#include "mdi/mdi.h"
#include "mdi/instance.h"       /* 由芯片工程提供 */
```

`mdi/mdi.h` 只汇总 core 契约；可选 feature 由使用它的实例或模块显式包含。它不会选择 STM32、GD32 或某一块板卡。
芯片的 `instance.h` 才选择具体资源。这样同一个应用调用可以换芯片绑定，而不用改成
厂商 HAL API。

## 公共接口按能力划分

| 能力 | 主要接口 | 语义 |
| --- | --- | --- |
| IO | `MDI_IO_Read`、`MDI_IO_Write`、`MDI_IO_WriteMasked` | 单 pin 或跨端口位向量，写入只影响绑定位 |
| IO 能力 | `MDI_IO_Width`、`MDI_IO_Capabilities` | 编译期宽度、输入/输出/开漏约束 |
| ADC/采样 | `MDI_Sample_Frame`、`MDI_Sample_Read` | 一次读取已经完成的整帧，不启动转换 |
| 稳定帧 | `MDI_Sample_ReadStable`、`MDI_Sample_ReadCompleted` | 序列号或硬件完成标志保护生产者所有权 |
| ADC/DMA feature | `MDI_ADC_Read`、`MDI_ADC_Start` | 读取已发布快照；启动转换是独立操作；均值由前台显式处理 |
| PWM | `MDI_PWM_SetDuty`、`MDI_PWM_Stage/StageFast` | Q16 占空比或 timer tick；生效时刻由资源的 preload 配置决定 |
| PWM 更新 | 可选 `MDI_PWM_StageCycle/Commit` | 仅对明确支持预装载提交的资源生成；G431 bridge 不提供 Commit |
| PWM 生命周期 | `MDI_PWM_Enable`、`MDI_PWM_SafeStop`、`MDI_PWM_ClearFault` | 输出门控、停机和故障锁存 |
| Timer | `MDI_TIMER_SetFrequency`、`MDI_TIMER_Start/Stop`、`MDI_TIMER_IsRunning` | 可配置外设计数器；不注册回调 |
| Raw tick | `MDI_TICK_Now` | 64 位原始计数，调用者保存基准。微秒超时用 `mtime_IsExpired` |
| 板级维护 | `mdi_Init`、`mdi_Service`、`mdi_Clock` | MODUS 调用的板级扩展点；不属于 `core/`，不传运行时对象 |
| 总线 | `MDI_I2C_Transfer`、`MDI_SPI_Transfer` | 有界同步事务，缓冲区只在调用期间借用；`wTimeoutUs` 是每个阻塞阶段的预算 |
| 字节流 feature | `MDI_STREAM_Write`、`MDI_STREAM_Read`、`MDI_STREAM_Available`、`MDI_STREAM_IsBusy` | 静态绑定字节流 provider；DWIN、板间链路等协议在上层 driver 实现 |
| 设备组合 | `MDI_I2C_Reg8_Read`、`MDI_SPI_EEPROM_Read/Write` | 把寄存器命令、页边界和片选规则组合到总线事务 |
| FOC 周期 | `MDI_FOC_RunCycle`、`MDI_FOC_RunCycleFast` | 一次完成采样读取、三相占空比提交和 Commit |

接口按能力增加，而不是把所有设备塞进一个“大 MDI 对象”。没有能力的资源不会得到
成功 stub；错误在编译期或明确的 `mdi_status_t` 返回值中暴露。

### UART stream 的调用形态

芯片后端只提供寄存器原语，实例把某个 UART 套入公共 feature；应用只使用资源 token：

```c
const uint8_t achTx[] = {0x01U, 0x02U};
uint8_t achRx[16];
uint32_t wWritten = 0U;
uint32_t wRead = 0U;
mdi_status_t eStatus = MDI_STREAM_Write(
    board_stream, achTx, sizeof(achTx), &wWritten);
if (eStatus == MDI_OK) {
    eStatus = MDI_STREAM_Read(board_stream, achRx, sizeof(achRx), &wRead);
}
bool bBusy = MDI_STREAM_IsBusy(board_stream);
uint32_t wAvailable = MDI_STREAM_Available(board_stream);
```

`MDI_STREAM_Write` 只把数据放入 TX 队列并由 UART IRQ 逐字节发送；RX IRQ 把字节放入
RX 队列，`Read` 立即返回已有字节，协议分帧由上层 driver 负责。合法的零长度、空队列和短传输返回 `MDI_OK` 与实际数量；参数错误返回 `MDI_INVALID`。队列或硬件 RX 溢出由下一次非零长度 Read 返回 `MDI_OVERRUN`，同时保留已读字节。`IsBusy` 包含最后一字节物理发送。初始化失败由后续读写返回保留的错误。
不同 UART 只需各自声明状态、缓冲区和 `MDI_UART_STREAM_BIND`，不重复实现读写逻辑。

## Core 与 feature 的扩展规则

`core/` 只保留跨芯片、跨应用都成立的硬件原语和稳定语义：编译期资源绑定、直接读写、
类型化帧、完成状态、所有权和错误码。它不放采样次数、滤波器参数、设备协议、FOC
策略或某块板卡的配置表。

`feature/` 用来组合这些原语，表达 DMA 采集组、tick 调度、均值/中值/IIR 滤波、软件
I2C、EEPROM 等可选能力。feature 可以通过绑定宏接受编译期参数，也可以维护自己的
同步状态，但不能把运行时对象分派重新引入热路径，更不能改变 core 接口的含义。

## 原始计数与超时

板级在完成时钟配置后检查 `mtime_Init(hz)` 的返回值。使用 SysTick 的目标在每次
1 ms 中断入口首先调用 `mtime_OnSysTick()`。该步骤独立于 `modus_Clock()`。
板级可以在 `instance.h` 中把 `raw_tick` 绑定到同一个计时源。

```c
#include "mdi/mdi.h"
#include "mtime.h"

MDI_INLINE mdi_tick_t raw_tick_tick_Now(void)
{
    return mtime_RawNow();
}
```

`MDI_TICK_Now(raw_tick)` 返回原始计数，频率由 `mtime_RawFrequency()` 给出。
测量耗时请保存 `mdi_tick_t` 起点并做无符号减法。需要超时时，调用者单独保存
`mtime_tick_t start = mtime_Now();`，后续轮询 `mtime_IsExpired(start, MTIME_MS(5U))`。
微秒起点按 32 位回绕，请在整圈过去前检查到期。详见
[时间接口](../../docs/v0.7/interfaces.md#mtimeh)。

## 板级维护回调

MODUS core 只声明并调用三个无参数边界：

```c
void mdi_Init(void);     /* modus_Init() 校验参数后、日志和对象 Init 前 */
void mdi_Service(void);  /* modus_Run() 前台路径 */
void mdi_Clock(void);    /* modus_Clock() 的 1 ms 路径 */
```

目标板在 `peripheral/<chip>/mdi/service.c` 中实现这三个函数。MODUS 提供弱空实现。
需要显式指定外部实现的工具链可定义 `MODUS_EXTERNAL_MDI=1` 并提供全部三个函数。

有效的首次 `modus_Init(&hw)` 会先执行 `mdi_Init()`，然后绑定可选的默认 Flash 并
初始化对象。注册表封闭前，`modus_Run()` 和 `modus_Clock()` 都不分发回调。
应检查 `modus_Init` 返回值。某个对象初始化失败时，框架返回首个错误，已成功的对象
仍可运行。由应用决定是否进入前台循环。

每轮 `modus_Run()` 先执行 `mdi_Service()`，再运行各对象。前台服务可处理 ADC DMA
数据块、更新均值或启动下一批采样。`modus_Clock()` 先调用板级 `mdi_Clock()`，
再调用有 Clock 的对象。`MODUS_CLASS_CLOCK_ENABLE=0` 只裁剪逐对象的 Clock 分发。

`peripheral/<chip>/mdi/state.c` 只定义由 `instance.h` 静态绑定引用的共享存储，例如 DMA
缓冲、发布序号、均值快照和 Stream 队列。它不是运行时硬件对象，也不替代 `service.c`
的调度职责。

应用通过 `MDI_ADC_Read` 读取单通道结果。`core/adc.h` 定义单值读取，
`feature/adc_dma.h` 负责完成发布与缓冲区所有权，`feature/adc_mean.h` 负责批量均值。
`SAMPLE_COUNT` 由芯片实例或构建配置在编译期提供，改变它会同时改变 DMA 布局和
生成代码。轮询采样由板级 `mdi_Service()` 统一调度和发布结果。

G431 和模板的轮询采样频率通过板级 `mdi/service.h` 的
`mdi_service_SetAdcFrequency(wHz)` 设置。它修改实际软件周期，从调用时刻重新计时；首次 Service 立即启动，DMA 忙时保留到期请求，成功启动后重新计时，不追赶积压次数。范围为 1..1000000 Hz，周期向上取整为微秒；主循环延迟与 DMA 耗时决定实际频率，这个范围不是硬件保证。非法设置保留旧周期。setter 与 Service 限定前台串行调用。真实硬件触发资源可以独立提供 `MDI_ADC_SetSampleFrequency`，均值绑定不会生成这一能力。

DMA 块处理按发布序号确认：`MDI_ADC_MeanUpdate` 只确认本次处理开始时捕获的发布号，
处理期间新完成的块会继续保持 pending。GPIO 绑定按能力生成接口；input-only 资源不
生成 `MDI_IO_Write`，output-only 资源不生成 `MDI_IO_Read`。

### 编译期绑定不等于自动零开销

`MDI_*` 宏只是调用外观，不能单凭宏名称判断实现效率。一个错误的后端完全可能把
宏展开成下面这种隐藏链路：

```text
MDI_IO_Write(token, value)
    -> 资源对象查找
    -> void * 上下文
    -> 函数指针
    -> 通用分发器
    -> 厂商 HAL
    -> 寄存器
```

这种实现只是把低效调用藏在宏后面，不属于 MDI 的静态热路径。实时资源必须满足：

- token 在编译期确定，不能转换成运行时设备编号或描述符查找；
- provider 使用 `static inline`、编译期寄存器表达式或直接寄存器访问；
- 热路径不能经过 `void *`、函数指针、虚表、字符串命令或通用能力分发器；
- 多路操作应在一个类型化帧或一次资源操作中完成，不能让应用重复进入同一层；
- 对 `*_Fast` 路径必须检查最终汇编，确认没有 `bl`/间接调用和不需要的临时对象。

协议状态机、超时轮询、DMA 同步和故障处理本身可能需要真实指令和循环；这里要求的
是它们直接位于对应 provider/feature 中，而不是再套一层运行时对象分派。新增后端时，
至少同时做预处理展开、`-O2/-Os` 汇编检查和一次目标构建，不能只通过“宏能编译”来
宣称零开销。

## 芯片层接入步骤

芯片或板级工程按下面顺序接入 MDI：

1. 在 `instance.h` 中用 X-list 或绑定宏声明资源 token，例如 `phase_current`、
   `bridge`、`encoder_i2c`。
2. 在芯片后端把 token 映射到寄存器、触发标志、DMA 发布序列和输出门控。后端可以
   使用 CMSIS 寄存器，但公共 `core/` 不得包含厂商头文件。
3. 在板级启动代码完成时钟、GPIO 模式、外设使能、预装载和总线所有权。MDI 读写接口
   不会猜测这些初始化，也不会在第一次调用时偷偷初始化硬件。
4. 在实时中断中只调用已完成帧和快速路径：先读完整采样帧，再写整组 PWM；仅在资源要求时提交。
   前台任务负责 I2C/SPI 等有界事务；不要在 FOC 中断里轮询外部设备。
5. 故障路径使用 `MDI_PWM_SafeStop`、`MDI_PWM_FaultActive` 和
   `MDI_PWM_ClearFault`，由芯片后端决定 MOE、Break、COMP 和实际门控顺序。

以 G431 为例，`peripheral/stm32g431/mdi/instance.h` 绑定三相 ADC、TIM1 三相 PWM、
AS5600 I2C 设备和蜂鸣器；板级 `port_sys.c` 的 `port_i2c1_Init()` 负责 I2C1 的时钟、PB7/PB8
开漏复用、时序和使能。USART2 配置也在该文件中，队列准备成功后才开启对应 IRQ。初始化属于板级启动，不是运行时 MDI 能力。
G431 的 FOC 三相电流当前使用 TIM1 触发的 ADC 注入组和 JEOS 完成边界，直接读取
JDR 寄存器，并不强制使用 DMA；DMA 扫描、批量均值和其他滤波属于可选 feature。它们都
可以通过同一个稳定帧契约提供给 FOC，选择哪一种由芯片实例的实时性和缓冲区所有权决定。

如果需要从零参考一个多外设芯片实例，可查看模板工程的
`peripheral/template/README.md`。它使用抽象的 32 位
寄存器模型，同时展示 GPIO、并口 DAC、三相 ADC、PWM、硬件/软件 I2C 和 SPI EEPROM
如何绑定到同一套 MDI 应用接口。

## 示例：应用如何调用

`examples/application.c` 是可编译的芯片实例调用示例。下面的代码展示了应用只关心
资源语义：

```c
/* G431 instance.h 中实际存在的 GPIO 资源。 */
MDI_IO_Write(status_led, 1U);

/* 一次读取三相已完成帧；接口不启动 ADC，也不等待转换。 */
MDI_Sample_Frame(phase_current_completed) tCurrent = {0};
mdi_status_t eStatus = MDI_Sample_ReadCompleted(
    phase_current_completed, &tCurrent);

/* 普通路径做单位转换和范围检查。 */
MDI_PWM_DutyFrame(bridge) tDuty = {
    .u = 32768U, .v = 32768U, .w = 32768U
};
if (eStatus == MDI_OK) {
    eStatus = MDI_PWM_SetDuty(bridge, &tDuty);
    /* G431 bridge preload 关闭，直接更新 CCR；不生成 UG。 */
}
```

严格时限的 FOC 路径可以在进入中断前验证范围，随后使用 tick 帧快速提交：

```c
MDI_Sample_Frame(phase_current_completed) tCurrent = {0};
const MDI_PWM_Frame(bridge) tCompare = {
    .u = wUCompare, .v = wVCompare, .w = wWCompare
};

/* 读取未完成时返回 MDI_BUSY，PWM 保持不变。 */
mdi_status_t eStatus = MDI_Sample_ReadCompleted(
    phase_current_completed, &tCurrent);
if (eStatus == MDI_OK) {
    /* 控制计算在采样与输出之间执行。 */
    MDI_PWM_StageFast(bridge, &tCompare);
}
```

变频 PWM 使用频率和占空比分开的契约；频率属于定时器组，占空比属于通道组：

```c
const MDI_PWM_DutyFrame(buzzer) tDuty = {.value = 32768U};
(void)MDI_PWM_SetFrequency(buzzer, 2000U);
(void)MDI_PWM_SetDuty(buzzer, &tDuty);
```

AS5600 这类 8-bit 寄存器设备通过设备 feature 组合到 I2C：

```c
uint8_t achRaw[2] = {0U, 0U};
mdi_status_t eStatus = MDI_I2C_Reg8_Read(
    encoder_angle, 0x0CU, achRaw, 2U);
uint16_t hwAngle = (uint16_t)((achRaw[0] << 8U | achRaw[1]) & 0x0FFFU);
```

实际芯片工程仍需先完成自己的 I2C 初始化和总线所有权；设备 feature 不保存 I2C
对象，也不替应用管理并发。

## 调用开销和检查边界

- 资源 token 在预处理阶段拼接成具体函数名；绑定宏生成 `static inline` 函数和类型。
- 生产代码不经过 `void *`、对象索引或函数指针。使用 `-O2/-Os` 时，IO、采样和 PWM
  热路径可以与直接寄存器版本产生相同指令；`tests/run_tests.py` 会检查这一点。
- 带检查的接口会保留空指针、范围、状态和超时逻辑。`*_Fast` 只在调用者已经满足
  非空、范围、更新窗口和资源所有权前提时使用，不能用来绕过安全停机。
- 协议本身的工作不会消失：I2C 的 START/ACK/时钟拉伸、SPI 的传输、DMA 同步和故障
  处理仍然需要周期。MDI 消除的是抽象层调度和重复的对象访问，不是硬件本身的延迟。

## 迁移旧接口

旧的对象、`pPriv` 和函数指针实现位于 `legacy/`，默认入口不会包含它们。迁移时先让
芯片绑定提供同一语义资源，再把上层调用改成 `MDI_*` 宏；不要把旧的函数指针表重新
包一层宏继续放回实时路径。FOC 可以保持自己的独立端口契约，芯片适配器只把采样、
PWM、Fault 和位置读取绑定成直接调用。

## 验证和维护

在 Modus 仓库根目录运行以下命令。工具链需要 Python 3、主机 GCC 与 GNU ld、
支持 Cortex-M4 的 Clang 和 `llvm-objdump`。如果工具不在 PATH 中，用 `HOST_CC`、
`ARM_CC`、`ARM_OBJDUMP` 指定可执行文件。

```sh
python src/mdi/tests/run_tests.py
```

独立运行使用测试寄存器和真实的公共接口，所有编译产物都写入临时目录。

- 主机检查公共头文件依赖、IO、计时、采样、DMA、PWM、FOC、UART、软件 I2C 和 SPI EEPROM。
- 启动测试通过 [链接脚本](../../tests/init_infos.ld) 链接实际的 `modus.c` 和 `mbase.c`，
  验证板级回调顺序、失败对象隔离、日志开关和对象 Clock 裁剪。
- 负编译检查资源类型、单位、缺失的能力及越界参数，并核对失败原因。
- Cortex-M4 检查以 `-O2` 和 `-Os` 编译，关闭 LTO，比较直接访问与 MDI 的指令和
  符号引用，检查热路径是否存在额外调用。

如果 Modus 是模板工程的直接子模块，脚本自动从父目录加载板级测试。独立检出时，
将 `MODUS_TEMPLATE_ROOT` 指向配套的模板工程根目录，保持本仓库的源码参与编译。
在 PowerShell 中可这样运行。

```powershell
$env:MODUS_TEMPLATE_ROOT = (Resolve-Path ../modus_template).Path
python src/mdi/tests/run_tests.py
Remove-Item Env:MODUS_TEMPLATE_ROOT
```

板级组额外运行模板和 G431 的寄存器、ADC、PWM、物理引脚映射负编译、跨端口写及
应用示例检查。没有找到模板时会显示 `SKIP board suite`。显式指定的目录缺失或不完整
会使测试失败。板级测试仍需配合目标构建和实测，详见 [MDI 设计](DESIGN.md) 与
[Modus 文档索引](../../readme.md)。

MDI 的 C/C++ 头文件、示例和文档统一使用 CRLF；宏续行反斜杠固定在第 81 列，便于
Windows 工具链和代码审查保持一致。
