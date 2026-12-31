# V0.7 公开接口约定

适用纯 C 工程。推荐 `-std=gnu11`，包含 `modus.h` 可用核心、事件、Ring、MPT、mtime 和日志。MDI 功能和 `mstorage.h` 仍按需包含。生产头文件是声明的唯一来源，本页说明行为和迁移边界。

## 启动及调度

```c
modus_result_t modus_Init(modus_t *ptModus);
void modus_Run(void);
void modus_Clock(void);
void mdi_Init(void);
void mdi_Service(void);
void mdi_Clock(void);
```

启动时传入有效的 `modus_t`，没有 Flash 可用 `modus_t hw = {0};`。框架只启动一次。空指针返回 `MODUS_EINVAL`，重复启动返回 `MODUS_EBUSY`，部分失败返回首个错误，继续初始化其余对象。调用者决定是否允许降级运行。启动前 Run、Clock 无操作。Clock 不承担 mtime 记账。`MODUS_CLASS_CLOCK_ENABLE=0` 编译去掉逐对象 Clock 分发，保留板级和已启用的波形钩子。

`MODUS_DECLARE_OBJECT(type, Name, ...)` 在一个 .c 文件的文件作用域生成 `type_t tName`、只读 `type_cfg_t tNameCfg` 和链接记录。`type_Init` 接收两个 `uintptr_t`，依次转换为可写对象与只读配置。回调返回 `int`。`modus_result_t` 是 `int32_t` 的别名。初始化成功返回 0，负数原样传播，意外正值按 `MODUS_EFAIL` 处理。重复对象在回调前拒绝。Run 和可选的 Clock 均接收对象地址，Class 自行消费子流程结果，业务错误应由 Class 锁存。事件生产者必须在注册完成后才能并发访问对象。

```c
static const modus_interface_t s_tOps = {
    .Run = sensor_Run, .Clock = NULL,
};

int sensor_Init(uintptr_t addr, uintptr_t config)
{
    sensor_t *self = (sensor_t *)addr;
    const sensor_cfg_t *cfg = (const sensor_cfg_t *)config;
    if (!self || !cfg) { return MODUS_EINVAL; }
    int32_t rc = mbase_CanRegister(&self->tBase, cfg->wId);
    if (rc != MODUS_SUCCESS) { return rc; }
    const modus_base_cfg_t base = {
        .wId = cfg->wId, .wParent = addr, .ptInterface = &s_tOps,
        .pchRingBuffer = cfg->pchRingBuffer, .hwRingSize = cfg->hwRingSize,
    };
    return mbase_Init(&self->tBase, &base);
}
```

该片段假定无硬件准备。实际 Driver 应在注册前完成初始化，失败只释放本实例资源。`base` 可为临时局部变量，`s_tOps` 和接收区不可如此。`mbase_First` 返回只读链首，诊断可顺着 `ptNext` 枚举，业务不能重连。`mbase_Seal` 由框架在启动末尾调用。非零 32 位 ID 全局唯一，重复 ID 返回 `MODUS_EEXIST`，重复 Base 或封闭后注册返回 `MODUS_EBUSY`。两端都不提供运行时注销。

## 事件、消息与临界区

| 调用 | 上下文和返回值 |
| --- | --- |
| `mbase_EventPost(id, mask)` | ISR 或前台。非零掩码，成功 0。重复位合并 |
| `mbase_EventPend(&self->tBase)` | 原子取走当前全部事件。不能把返回值当有符号错误码 |
| `mbase_MessagePostToRing(id, data, len)` | 前台，不重入。复制 `const uint8_t *`，成功 0，满 `MODUS_EAGAIN`，永远放不下 `MODUS_EMAX` |
| `mbase_MessagePendFromRing(&self->tBase, dst, capacity)` | 前台。成功返回正长度，空返回 0。缓冲不足 `MODUS_EMAX`，原消息保留 |
| `modus_irq_save()` / `modus_irq_restore(state)` | 从 `arch/interrupt.h` 取得 `modus_irq_state_t`，严格配对、嵌套逆序恢复。不能跨 MPT 挂起持有 |

Ring 可省略为 `{NULL, 0}`，使用时容量至少 4 B。长度非零，最大载荷为容量减 3，源和目标不得与 Ring 自身重叠。无设备 `MODUS_ENODEV`，未配置 `MODUS_ENXIO`，参数错误 `MODUS_EINVAL`，记录损坏 `MODUS_EIO`。失败不推进游标。不要在一个位通知后只读一条就永远等待另一个通知。

UART 等字节流使用独立的 [mringbuf](../../src/utilities/mringbuf.h)。单核上允许一个生产者和一个消费者分处 ISR 与前台，各自独占写、读游标。容量取 2 的幂，保留 1 B，批量调用可部分传输。发布前的编译器栅栏只适用于单核普通 RAM，不能代替 DMA 同步。`mbase_MessagePostToRing` 的整包操作仍限定在前台。

## mstorage.h

设置 `MSTORAGE_ENABLE=1`，显式包含 `mstorage.h`。实例用 `MODUS_DECLARE_OBJECT(mstorage, Name, ...)` 注册。`mstorage_cfg_t.wId` 为 0 时选择 `MODUS_STORAGE`，第二个实例必须另选非零 ID。`ptStorageObject->ptFlash` 为空时使用 `modus_t.ptAppFlash`。缺失设备返回 `MODUS_ENODEV`，缺少 `fnRead`、`fnWrite`、`fnErase`、`fnUnlock`、`fnLock` 任一项返回 `MODUS_EINVAL`。读写回调以 0 或准确字节数表示成功，失败用负数。

- `hwStorageLength` 只算载荷，RAM 镜像和 Flash 另外保留 2 B CRC。不同实例的 RAM 和擦除区独立。载荷至多 62 B 时可以省略暂存区。更长的记录要提供长期有效的 `pchReadBuffer` 和 `wReadBufferSize >= hwStorageLength + 2`，不得与镜像重叠。
- 启动时先暂存再校验。读失败不注册。全空白保留 RAM 默认值并投递一次初始保存。CRC 错误时保留 RAM，记录 `nLastError = MODUS_EIO`，允许应用决策。启用前核对板级擦除粒度和地址边界。
- `hwStorageTimeOut=N` 时每 N 次 Class Clock 请求一次前台比对。为 0 或 `MODUS_CLASS_CLOCK_ENABLE=0` 时不做周期检查。CRC 和擦写只在前台执行。检查可能合并。
- 通过 `mbase_EventPost` 投递 `Event_Storage`、`Event_GetData`、`Event_ResetDefault`。重置优先，擦除后等待重启或明确保存成功才恢复自动保存。保存失败但恢复上锁成功可以在下次检查重试。同一 Flash 控制器的所有记录应共用一个 `mdi_flash_t`。上锁失败时，同一描述符下所有实例同时锁存 `MODUS_EIO`，暂停读写，未执行的空白区首存和定时检查也暂停。由显式保存或重置请求尝试恢复，确认重新上锁后才允许解锁擦写。恢复后各实例保留上次错误，直至自己的下一次 I/O。独立设备可继续工作。前台读取 `nLastError`，事件投递成功只表示已请求。

## mtime.h

```c
typedef uint32_t mtime_tick_t;
typedef uint64_t mtime_raw_t;
bool mtime_Init(uint32_t wTimerFrequencyHz);
void mtime_OnSysTick(void);
mtime_tick_t mtime_Now(void);
uint32_t mtime_NowMs(void);
mtime_raw_t mtime_RawNow(void);
uint32_t mtime_RawFrequency(void);
bool mtime_IsExpired(mtime_tick_t start, mtime_tick_t period);
void mtime_DelayUs(uint32_t us);
void mtime_DelayMs(uint32_t ms);
```

- 板级配置时钟并检查 `mtime_Init` 是否成功。所有端口均须传入真实计数频率，单位 Hz，必须非零且能被 1000 整除。Cortex-M 使用 HCLK、1 kHz 中断。`mtime_OnSysTick` 放在异常入口第一项，不能与其他溢出钩子重复记账。适用条件见[时间一致性](architecture.md#5-时间一致性与精度)。
- `mtime_Now` 返回 32 位微秒。`mtime_NowMs` 是独立毫秒视图，不能用已经回绕的微秒数除以一千代替。`mtime_RawNow` 的单位由 `mtime_RawFrequency` 给出。MDI 直接绑定原始计数。
- `MTIME_US(n)`、`MTIME_MS(n)` 接收非负间隔，溢出饱和到 `UINT32_MAX`，实际业务必须给轮询留余量。`mtime_IsExpired` 用无符号差比较，不修改起点，零立即到期。阻塞延时只用于允许 SysTick 正常执行的前台同步流程。禁止在中断或屏蔽时钟的临界区内阻塞等待。MPT 用 `MPT_DELAY`。
- 主机可用 `-DMTIME_RAW_SOURCE=board_ReadRaw` 注入 `uint64_t board_ReadRaw(void)`，返回单调原始 Tick，频率与初始化参数一致。所有翻译单元配置一致。自定义源使用期间不能跨 64 位物理回绕，起点接近上限时先由板级减掉初始偏移。
- CH592 使用 HCLK 驱动的向上计数 SysTick，自动重装、开启中断、`CMP = Hz / 1000 - 1`，高位清零。`mtime_OnSysTick` 独占清 `SR`，不要在入口再次清除。其他裸机 RISC-V 若硬件不匹配须显式指定 `MTIME_RAW_SOURCE`。主机默认用 Windows 性能计数器或 POSIX 单调时钟。
- 初始化前读数和频率为 0，阻塞延时不等待。尚未接管时遇到 pending，先让正常处理程序完成本拍再尝试接入，禁止清除标志掩盖错误。已经接管后相同频率重复初始化保持原基准，换频返回失败。

## mpt.h

`mpt_t` 含 `void *pResume` 和 `uint32_t wStartTick`。首次使用前清零，活动期间地址和函数体固定。`mpt_result_t` 为 `int32_t`。`MPT_COMPLETE = 0`，`MPT_PENDING = 1`，负数为具体错误。非 PT 接口的正数（长度、旧错误枚举）先映射再使用。`MPT_TRY` 和 `MPT_FAIL` 会原样传播负值。MDI 和 Modus 的错误码含义不同，Driver 必须在边界处显式转换。例如将 `MDI_TIMEOUT` 映射为 `MODUS_ETIMEDOUT`，需要立即失败的 `MDI_BUSY` 映射为 `MODUS_EBUSY`。

| 写法 | 语义 |
| --- | --- |
| `MPT_TASK` | 标在每个可恢复函数的定义上。禁用内联，保留标签身份。仅一个 .c 定义，不在头文件中定义可挂起 inline。编译器不能可靠诊断遗漏标记，审核时需检查 |
| `MPT(&self->tPt) { ... }` | 无取消入口，等价于固定传入 `MPT_ACTION_RUN` |
| `MPT(&self->tPt, action) { ... }` | `MPT_ACTION_RUN` 推进，`MPT_ACTION_CANCEL` 取消。未启动或已结束的上下文取消直接完成 |
| `MPT_YIELD()` | 主动让出一次 |
| `MPT_DELAY(us)` | 非零至少挂起一次，零立即完成。内部取时 |
| `MPT_WAIT(test)` | 每次推进重新判断条件，不阻塞系统 |
| `MPT_WAIT_TIMEOUT(test, us)` | 同轮满足条件优先，否则到期失败 `MODUS_ETIMEDOUT` |
| `MPT_TRY(expr)` | 同步 0 成功，负数自动向上返回 |
| `MPT_AWAIT(expr)` | 底层返回 PENDING 时挂起，错误自动传播。无自动取消，适合没有跨挂起资源的子流程。父取消后如要重用普通子流程，其拥有者须处置残留上下文 |
| `MPT_AWAIT_OP(fn, self, ...)` | 生成 `fn(self, ..., action)`，自动向活动子流程传递取消 |
| `MPT_AWAIT_OP_RESULT(out, fn, self, ...)` | 捕获普通运行的结束结果，调用者决定是否重试。外部取消仍按取消语义退出 |
| `MPT_AWAIT_OP_TIMEOUT(us, fn, self, ...)` | 初次尝试 RUN。若已挂起，继续推进前先检查总时间，到期先取消，清理结束再报超时 |
| `MPT_DEFER(expr)` | 注册点后的显式完成、错误、取消均执行同步清理 |
| `MPT_ERRDEFER(expr)` | 只在错误或取消回滚 |
| `MPT_FAIL(negative)`、`MPT_FINISH()` | 清理并复位当前上下文，再返回错误或成功 |

OP 形参中的 action 放最后。子操作取消返回 PENDING 时下一轮继续 CANCEL，直到成功或失败。取消途中不会再恢复 RUN。外部取消优先于普通超时，子操作清理失败优先于两者。取消成功的返回值表示清理已完成。`MPT_DEFER` 表达式是同步语句，清理错误需显式锁存。每个词法块只允许一个 DEFER 或 ERRDEFER，嵌套块逆序清理。原生 `switch` 可以直接挂起。带清理宏的 `case` 必须单独加花括号，避免下一个分支跳过资源获取却继承清理。普通右花括号不构成清理点。禁止用 `return`、`break` 或 `goto` 越过清理。所有结束分支必须显式结束。跨挂起的条件、超时参数、OP 目标和缓冲区必须稳定，不能依靠栈局部初值。

```c
MPT_TASK static mpt_result_t start(sensor_t *s, mpt_action_t a)
{
    MPT(&s->tStartPt, a) {
        MPT_TRY(power_on(s));
        MPT_ERRDEFER(power_off(s));
        MPT_DELAY(MTIME_MS(5));
        MPT_AWAIT_OP_TIMEOUT(MTIME_MS(100), calibrate, &s->tDriver);
        MPT_TRY(driver_start(&s->tDriver));
        MPT_FINISH();
    }
}
```

此片段中的硬件函数由 Class 实现。单独验证取消路径和重启路径。父与子不能共享同一个 `mpt_t`。普通算法和不挂起的硬件访问仍可内联。

## 编译和工具链

使用 `modus.mk` 提供的 `MODUS_SRCS`、`MODUS_INCLUDES`、`MODUS_CFLAGS`。所有模块使用同一配置、重新全量编译。打开优化或 LTO 时须用最终发布配置运行 MPT、启动表和错误路径的回归。GNU ld 示例见 `tests/init_infos.ld`，嵌入式脚本把记录对齐后放入只读段，不照搬主机地址。Keil 需保留 `init_infos` 执行域及其 Base/Limit 符号。Arm Compiler 6.21 开启 LTO 时，按符号保留 `--keep=init_info_*`、`--keep=shell_init_*` 和 `--keep=SysTick_Handler`。检查输出的 map 和向量表。自定义命名的表项也必须保留。

### 手工维护的 Keil 工程

`MODUS_USE_LOG`、`MODUS_USE_ASSERT`、`MODUS_HOST` 是 Make 变量。手工建工程时按 `modus.mk` 展开的源文件、头文件路径和编译宏配置所有文件，避免把 Make 变量直接填入 C 预处理器。

| 最小 MCU 工程 | 内容 |
| --- | --- |
| 源文件 | `src/modus.c`、`src/mbase.c`、`src/mtime.c`、`src/mlog.c`、`src/utilities/mringbuf.c`，另加板级启动和业务代码 |
| 包含目录 | 仓库根目录、`src`、`src/mdi`、`src/arch`、对应架构目录 |
| 统一编译宏 | `MSHELL_ENABLE=0`、`MWAVEFORM_ENABLE=0`、`MSTORAGE_ENABLE=0`、`MODUS_CLASS_CLOCK_ENABLE=1`、`__NO_USE_LOG__`、`__NO_USE_ASSERT` |

打开日志或断言时删除对应的禁用宏，定义成 0 仍会禁用。打开 Shell 时需将 `MSHELL_ENABLE=1` 传给调度器和所有其他翻译单元，并按 Makefile 加入 Shell、Trace、传输和 RTT 源文件。仅添加 `mshell.c` 不会启用调度器轮询。

### 主机和板级覆盖

`MODUS_HOST=1` 选择主机构建，Windows GNU ld 使用 `tests/init_infos.ld` 保持空表合法。板级三个 MDI 函数都由应用提供时可定义 `MODUS_EXTERNAL_MDI=1`，MinGW 下应显式选择。`MODUS_USE_ASSERT=1` 提供默认停止处理，ELF 板级可覆盖 `assert_failed`。启用日志和 Shell 的非主机工程才由 `modus.mk` 选择架构调试命令。手工维护工程文件时，仅启用 Shell 也要编译 `trace_fmt.c`，内置回复走当前控制台。使用板级异常处理时全工程统一设置 `CORE_DEBUG_OVERRIDE_FAULT_HANDLER`。RISC-V 的异常入口调用 `mdebug_riscv_DumpException` 时须确保调试实现已链接，裁剪配置由板级保留自己的异常处理。
