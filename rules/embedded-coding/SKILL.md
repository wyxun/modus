---
name: embedded-coding
description: 嵌入式 C 项目安全规则、78 字符与 Doxygen 风格、Modus V0.7 的 Class、Driver、MPT、mtime、MDI、日志和独立测试要求
whenToUse: 编写或审查 STM32、ARM、RISC-V 嵌入式 C 代码、状态机和板级适配，以及修改 Modus 或 grblHAL 业务代码时
---

# Embedded Coding Rules（Modus / grblHAL）

编写或审查嵌入式 C 代码前先读项目 AGENTS.md。L0 和 L1 用于业务代码，第三方库内部沿用其自身规范。L2 和 L3 的 Modus 接口适用于 V0.7，声明以 Modus 仓库的 `src/` 头文件为准。迁移旧工程先读 `docs/v0.7/migration.md`，不要向 V0.6 维护工程直接套用新接口。

## L0 项目安全规则

以下约束参考 MISRA C:2012。按项目约定逐项检查，正式合规审查另行记录适用规则和偏差。

| 检查项 | 要求 |
| --- | --- |
| 整数转换 | 转换前确认范围和符号，缩窄或跨符号转换须显式表达 |
| 比较 | 禁止混用有符号和无符号数。先验证值域，避免把大无符号数直接转为有符号数 |
| 条件与副作用 | 条件中不赋值。同一表达式不多次修改同一变量。自增和自减从复杂表达式中拆出 |
| 分支 | if-else-if 链以 else 结束。switch 含 default，每个 case 以 break 结束，禁止隐式贯穿 |
| 函数原型 | 显式声明参数，无参数写 `(void)`。只读数据通过指向 const 的指针传入 |
| 初始化 | 局部变量声明即初始化。首次使用前清零 MPT 上下文 |
| 返回值 | 检查实际接口约定的状态和数量，处理失败路径。可用多处返回，项目启用单一出口规则时遵循项目设置 |
| 预处理 | `#include` 放文件顶部，不用 `#undef` 改写公共接口，常量优先用 const 或枚举 |

允许按需使用 `memset`、`memcpy`、`memcmp` 和 `strlen`。DMA 缓冲的字节偏移先检查边界，再转成字节指针计算，例如 `(uint8_t *)buffer + offset`。不得对已注册对象整体清零。

## L1 代码风格

- C 代码每行最多 78 字符，续行缩进 4 空格，优先在运算符或逗号后换行。跨行宏用 `\` 续行。
- 文件头用 Doxygen 填写 `@file`、`@brief`、`@author`、`@date`。函数头说明 `@brief`、`@param` 和 `@return`，必要时加 `@note` 标示调用上下文、取值范围或中断限制。
- 行内注释说明硬件限制、性能考量、副作用或失败原因。函数沿用 `module_Action()` 风格，例如 `motor_Start()`。类型以 `_t` 结尾，宏全大写。

## L2 状态机与协作式流程

先确定哪个实例拥有状态、资源和清理责任。同步计算、硬件访问和有固定截止时间的控制 ISR 直接调用强类型函数。简单状态迁移可用 switch。需要跨前台多轮等待、超时或取消的操作使用 `mpt.h`。同一等待只在所属层实现一次。普通同步 Class 无需 MPT，也不需要额外调度器。

### 可取消操作

初始化时将实例内的 `tWaitPt` 清零。前台拥有者在每次推进前更新就绪状态。这里以等待 20 ms 为例，实际时限由设备时序和业务要求决定。

```c
#include "mpt.h"

typedef struct {
    mpt_t tWaitPt;
    bool bReady;
} sensor_t;

/** @brief Wait for a fresh ready indication.
 *  @param self Initialized instance owned by the foreground.
 *  @param action Run or cancel the current operation.
 *  @return Pending, complete on readiness or cancel, or a timeout. */
MPT_TASK mpt_result_t sensor_Wait(sensor_t *self, mpt_action_t action)
{
    MPT(&self->tWaitPt, action) {
        MPT_WAIT_TIMEOUT(self->bReady, MTIME_MS(20U));
        MPT_FINISH();
    }
}
```

- 核心按 C11 构建。MPT 额外使用 GNU C 标签地址和间接跳转，使用 `-std=gnu11`。目标编译器为 GCC、Clang 或 Arm Compiler 6。每个可挂起函数的定义带 `MPT_TASK`，仅在一个 C 文件定义。
- 每个活动流程独占一个 `mpt_t`，地址与函数体保持固定。不得复制、持久化或在父子流程间共用活动上下文。跨挂起数据保存在实例中，避免栈指针、自动变量初值和 VLA。条件、延时和子操作参数应能安全地重新求值。
- `MPT_COMPLETE` 为 0，`MPT_PENDING` 为 1，错误为具体负值。同步操作返回 0 或负值时可用 `MPT_TRY`。先处理消息长度、旧正值错误枚举等接口特有的返回值。
- `MPT_DELAY(MTIME_MS(n))` 协作等待。`MPT_WAIT_TIMEOUT` 在同轮先检查条件。`MPT_AWAIT` 不向子流程转发取消，有跨挂起资源的子操作应使用 `MPT_AWAIT_OP` 系列，`mpt_action_t` 放在子操作参数末尾。
- 成功取得资源后用 `MPT_DEFER` 登记同步清理，或用 `MPT_ERRDEFER` 仅在失败或取消时回滚。每个词法块至多一个清理宏，嵌套资源逆序释放。异步清理交由可取消子操作处理。
- 结束路径用 `MPT_FINISH()` 或 `MPT_FAIL(负错误码)`。普通右花括号不会执行清理。禁止裸 return 或跨越清理点的跳转。含清理的 switch 分支须另加作用域，不能用 break 跳出清理范围。
- Start 从头启动，IDLE 不自行恢复。Stop 在前台传递 `MPT_ACTION_CANCEL`，若仍为 PENDING 则保持 STOPPING 并继续取消，清理期间不可重新 Start。清理失败优先，所属 Class 进入 ERROR 并锁存原因。Reset 确认输出安全后才能清除故障。

## L3 Modus V0.7 接口与移植

构建前设定模块开关，使用 `modus.mk` 的 `MODUS_SRCS`、`MODUS_INCLUDES` 和 `MODUS_CFLAGS`，各翻译单元配置一致。链接时保留 `init_infos` 和边界符号。工具链的 C 库及运行库须匹配目标 ABI。升级后全量重编译，移除旧的 PLOOC、perf_counter、协程调度与 MBLInfo 依赖。

### 对象、事件和消息

1. 在一个 C 文件的文件作用域用 `MODUS_DECLARE_OBJECT` 声明实例和只读配置。Class 内嵌 `modus_base_t tBase`，共享 `static const modus_interface_t`。Run 必选，Clock 可空。实例独享 Driver 状态和可选 Ring，独占硬件不能交给多个并发实例。
2. 清空实例或改动硬件前先调用 `mbase_CanRegister` 检查 Base 地址和全局唯一的非零 ID。完成可能失败的准备后再 `mbase_Init`。失败只回收本实例取得的资源。`modus_Init(&hw)` 返回首个错误并继续检查其余对象，应用决定是否降级。启动结束后不动态增删对象。
3. 注册结束后 ISR 可用 `mbase_EventPost` 投递事件。前台 `mbase_EventPend` 一次取走全部标志，重复位会合并。消息仅限串行前台使用 `mbase_MessagePostToRing` 与 `mbase_MessagePendFromRing`，按预算持续取消息。满时拒绝新消息，接收区不足时原消息保留。
4. 需要短临界区时包含 `arch/interrupt.h`，配对调用 `modus_irq_save()` 和 `modus_irq_restore(state)`，所有出口按嵌套逆序恢复。禁止在临界区等待或挂起。单一前台独占的状态无需每次迁移都关中断。

### 时间与板级接口

- 板级先配置时间源，再调用 `mtime_Init(hz)` 并检查布尔结果。频率为真实原始计数频率，非零且能被 1000 整除。使用 SysTick 的端口在每次中断入口先执行一次 `mtime_OnSysTick()`。`modus_Clock()` 仅分发板级、可选 Class 和波形钩子。
- Cortex-M 使用 HCLK、1 kHz SysTick，`LOAD + 1 = hz / 1000`。接管时不能有待处理的 SysTick。接管后只有 mtime 可读 CTRL，其他代码不写 VAL、不清 pending、不停表或切换时钟。整个中断连同被抢占时间必须在下一次过零前结束。能抢占 SysTick 的取时者只允许一个抢占级，缺少 SYSTICKACT 的内核禁止此类读者。保留必要的 HAL 与板级保护服务。
- CH592 的 SysTick 由计时钩子确认 CNTIF，板级不可重复清除。其他裸机 RISC-V 可用 `-DMTIME_RAW_SOURCE=board_ReadRaw` 绑定返回单调原始计数的 `uint64_t board_ReadRaw(void)`。主机可用单调时钟或注入确定性测试时间。端口实现在 `src/arch/mtime_port.h`，业务只需 `mtime.h`。
- `mtime_Now()` 返回 32 位微秒。以 `mtime_IsExpired(start, period)` 比较无符号差，间隔用 `MTIME_US` 或 `MTIME_MS`，须在完整回绕前轮询。毫秒用独立的 `mtime_NowMs()`。长时间统计和 MDI Tick 使用 `mtime_RawNow()` 与 `mtime_RawFrequency()`。
- `mtime_DelayUs` 和 `mtime_DelayMs` 是阻塞等待，限必要的同步板级准备，保持系统时钟中断可运行。业务经 Driver 和 MDI 访问硬件，芯片 HAL 和寄存器留在板级端口。接入 grblHAL 的工程经适配层使用运动控制接口。

## 调试与验证

- 状态迁移和错误码可通过实例快照、计数器或前台日志观测。用 `MLOG` 输出标量或整数数组及元素个数，格式化文本用 `MLOGF`。日志参数不能包含必需的副作用。`MODUS_SHELL_CMD` 注册命令，`mshell_Write` 直接回复当前 Shell 后端。
- 高频 ISR 避免格式化日志。需要波形时明确唯一的 Step 生产者和前台 Poll 消费者，记录丢样与拥塞。使用 aitrace 的项目可按其调试流程关联状态、波形、故障现场和链接映射。先保留错误现场，避免依赖故障时 RTT 一定可写。
- 每个业务模块保留独立测试入口。修改行为时先补回归用例，或提供可执行验证脚本。用可注入的端口检查双实例隔离、计时回绕、超时与取消、清理失败、恢复和重启，按受影响的功能选取用例。
- 在 Modus 根目录按需运行 `python tests/test_mpt.py`、`python tests/test_mtime.py`、`python tests/test_message_ring.py`、`python src/tests/run_mbase_events.py` 及 `python src/mdebug/tests/run_tests.py`。优化或 LTO 配置下复查启动表和挂起恢复路径。
- 记录实际运行的测试、跳过项和配置。区分主机模拟、目标代码编译与板上时序。实机上应记录触发至中断入口的延迟、最晚输出写入和退出时刻，参考 `docs/v0.7/performance.md`。
