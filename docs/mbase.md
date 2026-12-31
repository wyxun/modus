# V0.7 对象注册、事件与 Ring

只需通知对象检查某个条件时，调用 `mbase_EventPost`。同一位在读取前可以合并。需要保留每次发送的数据和顺序时，用 Ring 复制完整消息。**中断可以投递事件，Ring 收发只允许在同一串行前台进行。**

## 启动和调度

[`MODUS_DECLARE_OBJECT(type, Name, ...)`](../src/modus.h) 在一个 C 文件的文件作用域定义实例 `tName`、只读配置 `tNameCfg` 和一条 `init_infos` 记录。[`modus_Init`](../src/modus.c) 先调用 `mdi_Init`，绑定可选默认 Flash，再逐条调用 `type_Init`。链接顺序影响发现顺序。跨对象依赖应在启动前准备好，通过配置传入有明确类型和生命周期的指针。

1. 在实例内按值嵌入 `modus_base_t tBase`。检查对象与配置指针后，先调用 `mbase_CanRegister(&self->tBase, cfg->wId)`。通过后才可清理当前实例的私有状态或初始化硬件。检查本身不预留 ID。
2. 准备好 Driver 和接收区，再构造 `modus_base_cfg_t`。`wParent` 指向父对象，`ptInterface` 指向长期有效的 `static const modus_interface_t`。同类实例可共用接口表。`Run` 必填，`Clock` 可为 `NULL`。
3. 最后调用 `mbase_Init(&self->tBase, &base)`。成功时事件和 Ring 游标清零，接收区原有字节无需清空。`base` 可以是局部变量，父对象、Base、接口表和接收区必须在整个运行期有效。失败时只回收本实例已取得的资源。

| 注册条件 | 返回值 |
| --- | --- |
| 32 位 ID 非零且全局唯一，配置有效，注册表开放 | `MODUS_SUCCESS` |
| 空 Base、空配置、零 ID、缺少接口表或 Run、Ring 配置不匹配 | `MODUS_EINVAL` |
| 同一 Base 再次注册，或注册表已封闭 | `MODUS_EBUSY` |
| 不同 Base 使用已占用的 ID | `MODUS_EEXIST` |
| `wParent` 为 0 | `MODUS_EAGAIN` |

`mbase_Init` 失败时保留原对象和注册表。若某个 Init 先发布对象再返回错误，框架会撤销该父对象的注册，硬件清理由 Class 负责。启动继续处理其余记录，封闭注册表后返回首个错误。成功注册的实例仍可工作，应用决定是否继续。再次调用 `modus_Init` 会返回 `MODUS_EBUSY`。

启动期间 `modus_Run` 和 `modus_Clock` 都不分发回调。启动结束后，两者均按 **ID 从大到小** 遍历对象，`modus_Clock` 跳过没有 Clock 的实例。高 ID 对象向低 ID 对象发消息时，后者有机会在同一轮读到。反向发送要等下一轮。`Run` 和 `Clock` 的返回值由调度器忽略，Class 自己保存故障并处理恢复。

只读诊断可以从 `mbase_First()` 沿 `ptNext` 遍历。运行期没有增删对象的接口，停止或复位时须保留 Base。编译时用 `MODUS_CLASS_CLOCK_ENABLE=0` 可裁剪整个对象 Clock 遍历，`mdi_Clock` 与已启用的波形钩子仍然执行。

## 事件

- 注册完成后，前台或 ISR 可调用 [`mbase_EventPost(id, mask)`](../src/mbase.h)。成功返回 `MODUS_SUCCESS`，把 `mask` 按位或入目标。零 ID 或零掩码返回 `MODUS_EINVAL`，找不到目标返回 `MODUS_ENODEV`。
- 前台调用 `mbase_EventPend(&self->tBase)` 一次取走并清除全部事件位。无事件或传入空指针返回 0。用 `uint32_t` 保存结果，位 31 也有效。逐位检查业务关心的条件，互斥的启停请求要定义处理优先级。
- 投递和取走使用释放与获取语义。支持无锁 32 位原子操作时，投递执行原子按位或，取走执行原子交换。单核目标的备用路径通过 [arch/interrupt.h](../src/arch/interrupt.h) 保存并恢复中断状态，只覆盖可屏蔽的中断。并发投递的位由本次或后续读取取得。不要直接改写 `wEvent`，事件操作也不保护消息游标与业务数据。

已知实例的前台调用者可以直接使用 [模板控制函数](template.md#在前台控制已知实例)，例如 `template_class_Stop(&tSensorA)` 返回时这个模拟端口已停机。投递 `TEMPLATE_STOP` 则由下一轮 `Run` 调用同一函数。事件发送成功只说明已投递。中断里只投递事件，不直接调用前台控制函数。

## 一次通知可能对应多条消息

入队成功后，框架置位 `Modus_Event_Transition`（位 31）。取事件不出队，出队也不会重置通知。每轮 `Run` 都要按预算检查 Ring，即使该轮没有收到新通知。

[双实例示例](../example/template/main.c) 向 A 连发两个单字节增益，再投递一次 `TEMPLATE_START`。在 [Class](../example/template/template_class.c) 每轮最多接收一条的条件下，A 的处理顺序如下。

| 时刻 | `mbase_EventPend` 返回 | 读到的增益 | 队列中剩余 |
| --- | --- | --- | --- |
| 第 0 µs | `0x80000001`，含启动和消息通知 | 2 | 3 |
| 第 1 µs | 0 | 3 | 空 |

如果只在通知位为 1 时读取，第二个增益就会滞留。手动投递通知位也不会产生消息。

## Ring 容量和失败处理

在 [Base 配置](../src/mbase.h) 中同时省略 `pchRingBuffer` 和 `hwRingSize` 即关闭消息。开启时给接收实例一段独占的存储，容量用 `uint16_t` 表示，范围为 4 到 65535 B。两端的缓冲区都不能与 Ring 存储重叠。禁止在 ISR、重入回调或并发任务中收发。

每条记录包含两字节小端长度和非空载荷，二者都允许跨越数组末尾。整个 Ring 留 1 B 区分空满。要容纳 K 条载荷长度为 L 的消息，至少分配 `K × (L + 2) + 1` 字节。模板给 A 和 B 各传入一块独立的 8 B 数组，每块可排队两条单字节消息。[POSIX UART](../example/posix_uart/main.c) 用 131 B 容纳一条最长 128 B 的消息。

| 结果 | `mbase_MessagePostToRing(id, src, len)` | `mbase_MessagePendFromRing(&self->tBase, dst, capacity)` |
| --- | --- | --- |
| 成功 | `MODUS_SUCCESS`，载荷已复制，可复用源缓冲区 | 返回最早一条的载荷字节数，空队列返回 0 |
| `MODUS_EINVAL` | 空指针、零 ID 或零长度 | 空指针或零容量 |
| `MODUS_ENODEV` | 找不到目标 | 按 Base 指针接收 |
| `MODUS_ENXIO` | 未绑定存储或容量不足 4 B | 同左 |
| `MODUS_EAGAIN` | 空间暂时不足，可稍后重试 | 不适用 |
| `MODUS_EMAX` | 单条载荷超过 Ring 容量减 3 | 目标区太小，换大缓冲区重试 |
| `MODUS_EIO` | 游标越界 | 游标越界、队首长度头不全、长度为零或载荷不全 |

[实现](../src/mbase.c) 在失败时保留队列、游标、接收目标区和已有事件。损坏的队首会阻塞后续消息，调用方须处理恢复。**只有返回正数时才能读取对应长度内的字节**，目标区其余部分可能保留旧内容。普通字节流可使用独立的 [mringbuf](../src/utilities/mringbuf.h)。

模板中 `TEMPLATE_RING_BYTES` 是应用选择的容量预算。模板接受 4 B 到该预算的 Ring，也允许同时省略指针和容量，此时跳过接收。[模板接收代码](../example/template/template_class.c) 为单次载荷预留 `TEMPLATE_RING_BYTES - 3U` 字节。这样即使发送了多字节增益，也能先完整出队，再按业务规则拒绝。此时队首记录本身是完整的。长度头损坏等底层错误仍需单独处理，复位业务状态无法修复队列。

## 主机回归

在 Linux 或 WSL 的仓库根目录运行，需要 Python 3、GCC、GNU ld 和支持屏障的 pthread。

```sh
python3 tests/test_message_ring.py
python3 src/tests/run_mbase_events.py
```

[注册与消息测试](../src/tests/test_mbase.c)覆盖容量边界、跨圈整包和失败重试。[调度与事件测试](../src/tests/test_mbase_events.c)覆盖初始化失败撤销、重复 ID、分发顺序、Clock 开关和事件竞争。线程回归只检查事件位，板级中断屏蔽与时序仍需实测。

[返回首页](../readme.md) · [编写 Class 和 Driver](template.md) · [迁移旧工程](v0.7/migration.md)
