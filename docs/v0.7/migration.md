# 从 V0.6.1.8 迁移至 V0.7

先为每个工程创建单独的升级分支。记录原始提交、编译参数、Flash/RAM、板级时序及通信样本。V0.6 维护线以 `45e42b6` 为起点。V0.7 不能和旧版本混用对象文件。下游在验证完成前不要更新主线。

## 一、构建与公共依赖

- [ ] 更新 Modus 到已告知的 `refactor` 提交。清理旧构建输出时只清当前新工作树生成的文件，保留用户的原工程。
- [ ] 移除应用 Makefile、Keil 工程及包含目录中 `lib/perf_counter`、`lib/plooc`、`perfc_port.*`、`perfc_port_user.*` 和相关定义。检查自动生成的项目文件和调试配置。
- [ ] 核心使用 `modus.mk`。保留 `init_infos` 起止符号及对齐。确认打开 LTO 和段回收后对象仍在，并检查实际调度次序。
- [ ] 原先 `void modus_Init(...)` 的调用即使忽略新版返回值也能编译。升级时接收 `modus_result_t` 并检查首个启动错误。已经成功注册的对象仍可用，应用决定是否允许降级运行。不要再次调用 `modus_Init` 尝试补注册。
- [ ] `MODUS_DECLARE_OBJECT` 已去掉函数指针强制转换。核对每个 `int type_Init(uintptr_t, uintptr_t)` 的声明和定义。跨文件引用自动生成的配置时改用 `extern const type_cfg_t tNameCfg;`。
- [ ] 删除 `MBLINFO_ENABLE`、`MODUS_MBLINFO`、`MODUS_ID_BLM` 及 `MBLINFO_*` 专用定义。需要旧引导信息的产品先在 V0.6 保持原协议，再单独规划板级协议。不能把常量中的 1 KiB 直接计为可用空间。
- [ ] `mcoroutine_Init/Run/Insert` 的旧弱实现已退役。迁移实际任务到拥有其上下文的 Class 或 Driver。帧率固定的硬件业务仍由 ISR 驱动。
- [ ] 保留 C11 日志标量和缓冲区转换，带格式字符串的调用用 `MLOGF`。没有 Shell 的构建单独验证仅日志模式。不要再使用 PLOOC 接口声明宏。
- [ ] 移除 `riscv_shim.c`、`MODUS_NO_RISCV_SHIM` 和相关源码清单。旧文件包含返回常量的软浮点占位函数。使用与目标 ISA、ABI 匹配的 libc 及 libgcc 或 compiler-rt，`-nostdlib` 工程须显式提供需要的符号并检查 map。
- [ ] 原全局 `this` 改用函数内的强类型对象指针。`modus.h` 不再提供或改写 `__disable_irq` 等 CMSIS 名称。需要临界区时按[接口约定](interfaces.md)保存、恢复原屏蔽状态。
- [ ] 对照 ELF 检查每个异常入口仅有一个实现。板级覆盖宏必须全工程一致。架构调试模块只在非主机同时开启 Shell 与日志时由 `modus.mk` 加入。关闭时由板级提供必要的异常入口和处理逻辑。

## 二、时间与中断

| V0.6 | V0.7 | 核对项 |
| --- | --- | --- |
| `perfc_init(true)` | `mtime_Init(clock_hz)` | 在最终时钟配置之后检查布尔结果。移除旧初始化，避免清 pending |
| 溢出 hook | `mtime_OnSysTick()` | 中断第一项，每次过零只记一次，保留必要 HAL 和安全服务 |
| `get_system_ticks()` | `mtime_RawNow()` | 64 位无符号单位，配套 `mtime_RawFrequency()` |
| `get_system_us()` | `mtime_Now()` | 改成 32 位时间差。长时统计要使用原始时间 |
| `get_system_ms()` | `mtime_NowMs()` | 32 位毫秒无符号差 |
| `perfc_is_time_out_*` | `mtime_IsExpired(start, period)` | 显式管理首次、到期、重装时机，不能把旧绝对截止时间直接当起点 |
| `perfc_delay_*` | `mtime_DelayUs/Ms` 或 `MPT_DELAY` | 合作流程用 MPT，阻塞延时只用于必要的同步准备 |
| `__IRQ_SAFE`、原保存恢复接口 | `modus_irq_save/restore` | 先保存后恢复，提前返回也要覆盖，不得跨挂起点持有 |

- [ ] Cortex-M 工程核查所有 `SysTick->CTRL`、`SysTick->VAL`、`HAL_SuspendTick`、`HAL_ResumeTick`、低功耗与重配频。必须保证独占读清标志、1 ms 内完成记账、所有可抢占记账的取时者同抢占级。M0 类缺少所需活动位时禁止更高优先级读者。
- [ ] RISC-V 工程核查重载、计数方向和状态清除位置，避免两次确认同一拍。CH592 删掉原入口写 `SysTick->SR = 0` 的语句，由 mtime 统一确认。MDI 的 Raw Tick 读取仍是静态绑定，并保持与 MFOC 的时间单位一致。
- [ ] 在目标机按相位扫描验证跨零、pending 和 ISR 抢占。比较硬件触发到电流环入口、最晚 PWM 写入和退出，测得的 ISR 函数耗时不能替代入口等待时间。

## 三、Class、Driver 与消息

- [ ] Class 将 `modus_base_t *ptBase` 改成 `modus_base_t tBase`，单独分配各实例的硬件 context 和可选 Ring。配置使用 `const`，共享 `static const modus_interface_t`。原本把 `wParent` 写回配置的逻辑改为局部 Base 配置。
- [ ] ID 由实例指定，全局唯一且非零。检查过去依赖同 ID 后注册者接收消息的代码。注册前调用 `mbase_CanRegister`，硬件就绪后再 `mbase_Init`。失败必须回收自己的资源。
- [ ] 移除 `mbase_GetBaseList` 和可写链表操作，必要的只读诊断用 `mbase_First`。不再动态插拔，Stop/Reset 不清空 Base。
- [ ] 原 `mbase_MessagePost/Pend` 使用借用的节点，改为 `mbase_MessagePostToRing/PendFromRing` 复制载荷。移除 `MODUS_MSG_*`、`message_t`、`message_item_t`。每条消息加 2 B 长度，整个 Ring 再留 1 B。满时由调用方处理退避或丢弃，不覆盖已入队数据。
- [ ] `share_mem_t`、`mbase_ShareMemRead` 改成配置注入的强类型指针，显式指定所有者和生命周期。ISR 发送事件，消息只在前台处理。
- [ ] UART 字节队列维持单写单读。检查是否有第二个日志写入者或诊断命令和应用同时消费同一字节流。混用 ISR 与前台时禁止直接操作 `mringbuf_t` 游标。
- [ ] 普通 Driver 只保留使用的能力。Start 从头开始，Stop 推进取消直至终态，失败锁存。Reset 先确认安全输出，成功后清故障。Class 用公开操作和状态快照管理 Driver。

### 可选持久化

- [ ] 旧 `mstorage_cfg_t` 重新编译。单实例可继续选择默认 ID，多实例指定唯一 ID、独立 RAM 和擦除范围。同一控制器复用相同的 `mdi_flash_t` 地址。多个独立描述符共用硬件时，板级须自行保证统一的锁故障处理。检查 Flash 五个回调、载荷与 CRC 预留、启动读取失败和重新上锁失败的处理。
- [ ] 载荷超过 62 B 时提供独立的 `pchReadBuffer` 并设置 `wReadBufferSize` 至少为载荷长度加 2。RAM 镜像也需预留 CRC。详见[持久化接口](interfaces.md#mstorageh)。
- [ ] 定时保存由 V0.6 的 N+1 拍改成 N 拍。关闭逐 Class Clock 后要由业务显式保存。检查重置时不会再次触发自动写入。

## 四、PT 迁移

| 旧写法 | 新写法 |
| --- | --- |
| `fsm_rt_t`、`chRunPt` | `mpt_result_t`、清零的 `mpt_t tRunPt` |
| `PERFC_PT_BEGIN/END` | 函数定义加 `MPT_TASK`，`MPT(&self->tRunPt, action) { ... MPT_FINISH(); }` |
| 手工传入软时钟、`PERFC_PT_DELAY_MS` | `MPT_DELAY(MTIME_MS(n))` |
| `PERFC_PT_WAIT_UNTIL` | `MPT_WAIT` 或 `MPT_WAIT_TIMEOUT` |
| 轮询子操作 | `MPT_AWAIT` 或可取消的 `MPT_AWAIT_OP` 系列 |
| 多分支手动回收 | 同步 `MPT_DEFER`、`MPT_ERRDEFER`，异步清理由 OP 自身处理 |

- [ ] 旧 Driver 正值错误枚举不能直接强转。将错误映射成具体负数，只有进行中使用 `MPT_PENDING`。消息长度等正值先按各接口语义消费。
- [ ] 跨模块先转换不同的错误码。`MDI_TIMEOUT` 和 `MODUS_EIO` 数值都是 `-5`，直接透传会丢失超时含义。Driver 应将超时转换为 `MODUS_ETIMEDOUT`，将无法继续的忙状态转换为 `MODUS_EBUSY`。只有能安全再次推进的操作才返回 `MPT_PENDING`。
- [ ] 每个活动流程独占上下文。不要把跨挂起局部量、栈地址作为下一轮的输入。函数不能在多个翻译单元中复制。每个词法块一个清理宏，嵌套资源逆序清理。带 DEFER 或 ERRDEFER 的 switch 分支必须单独加花括号。
- [ ] 双实例分别启动，取消 A 时保持 B 运行，再次启动 A 从头计时。覆盖正常、超时、取消挂起、取消失败、清理顺序、重复 ID、队满和跨圈。

## 五、下游验收与回退

- [ ] `modus_template` 在新分支中处理模板、板级计时、构建、MDI、MFOC 桥接。保留 STM32G431 HAL 和 AT32F413 独立失帧保护，检查 CH592、AT32F407 等现有目标。禁止用主循环补跑安全检查。
- [ ] `mfoc` 在独立分支检查自有 FSM、ABI 标志、原始 Tick 及头文件依赖。可以使用既有独立后端，不能为了接入 Modus 而增加强制库依赖。切换 `MFOC_USE_PERFC_FSM` 必须全量重编所有翻译单元。
- [ ] 记录各分支、提交、命令和未测项目。下游依赖的提交必须可获得再向他人发布。用户批准前不得合入主线。
- [ ] 回退时切回原有工程分支和原 submodule 指针，恢复匹配的 V0.6 配置，重新全量编译。不要在已修改的工作树中强制重置。
