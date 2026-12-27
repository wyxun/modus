# MODUS 对象、事件与消息

事件表示“有事待处理”，同一位可以合并。需要保留每次投递的数据和先后顺序时，使用 Ring 消息。两种消息队列都只能在同一个串行前台上下文中操作，禁止从 ISR、重入回调或并发任务收发消息。

## 注册与调度

[`MODUS_DECLARE_OBJECT`](../src/modus.h) 将对象、配置和初始化回调写入注册记录。[`modus_Init`](../src/modus.c) 在 `mdi_Init` 后遍历这些记录。对象准备好自己的依赖后，设置 `wParent` 并调用 [`mbase_Init`](../src/mbase.c)。初始化期间的 `modus_Clock` 不调度对象，前台从 `modus_Init` 返回后再调用 `modus_Run`。

- `mbase_Init` 要求基对象、配置、`Run` 和 `Clock` 均有效。空指针、缺回调或无效的共享区返回 `MODUS_EINVAL`，`wParent == 0` 返回 `MODUS_EAGAIN`。注册失败不会插入新节点。初始化回调返回错误时，框架在启用相应日志时记录错误并继续初始化后续对象。
- 注册成功时清空事件位、初始化消息链表、绑定 Ring 并把两个游标设为 0。Ring 存储中的旧字节可以保留，绑定的共享区内容会清零。基对象、父对象、配置中的回调表、共享区和 Ring 存储都要在使用期间保持有效。
- **同一基对象**用有效配置再次注册返回 `MODUS_EBUSY`。已注册对象的事件、队列和共享区保留。
- **不同基对象使用相同 ID** 时均可注册。启动时 `mbase_DebugListBase` 在警告日志可见时报告重复 ID。`mbase_EventPost`、两种消息发送和旧接口 `mbase_ShareMemRead` 都只寻址最后成功注册的匹配对象。两者仍各自参加 `Run` 和 `Clock` 调度。

[`mlist_Insert`](../src/utilities/mlist.c) 把同键新节点插在已有同键节点之后。调度和 ID 查找都从链表尾部向前遍历，因此调度按 ID 从大到小，同 ID 按实际注册顺序的逆序执行。链接顺序可能与源码声明顺序不同。为需要独立寻址的对象分配唯一非零 ID，注册完成后再允许并发投递，并保持注册表不变。

## 事件

[`mbase_EventPost(wId, wEvent)`](../src/mbase.h) 可从前台或 ISR 调用。成功时将 32 位掩码按位或入目标对象，返回 `MODUS_SUCCESS`。零 ID 或零掩码返回 `MODUS_EINVAL`，找不到目标返回 `MODUS_ENODEV`，命中的节点缺少所属对象返回 `MODUS_EIO`。失败保留已有事件。

`mbase_EventPend(ptBase)` 一次取走并清除全部事件位。无待处理位或指针为空时返回 0。分别检查返回掩码中的每个关注位，避免只处理其中一个。重复投递同一位只保留一次，取走之后再次投递可再次读到。并发投递的位由本次或后续读取取得。不要直接修改 `wEvent`。Shell 的 [`list`](../src/mdebug/mshell.c) 仅读取快照。

编译器支持无锁 32 位操作时，投递用原子按位或，取走用原子交换。否则单核目标通过 perfc 端口保存、屏蔽并恢复中断，保护范围仅限端口能屏蔽的中断。事件操作不保护消息数据或游标。

### 通知与出队相互独立

两种队列都在成功入队后置 `Modus_Event_Transition`（位 31）。取事件不会出队，出队也不会清除或重置通知位。手动投递该位同样不会生成消息。每轮 `Run` 都应检查所用队列，即使本轮没有事件。可以像 [`example_Run`](../example/template/example.c) 一样，每轮最多读取一条，给其他对象留出执行时间。

| 操作 | 本次结果 | Ring 中剩余的消息 |
| --- | --- | --- |
| 连续投递两次 `Modus_Event01`，再依次发送 A 和 B | 各次投递成功 | A、B |
| 取事件 | `Modus_Event01 \| Modus_Event_Transition`，即 `0x80000002` | A、B |
| 读取一条 | A 的载荷字节数 | B |
| 下轮再次取事件，期间没有新投递 | 0 | B |
| 再读取一条 | B 的载荷字节数 | 空 |

## RingBuffer 消息

发送方 [`template_Run`](../example/template/template.c) 用 `mbase_MessagePostToRing` 投递，接收方用 `mbase_MessagePendFromRing` 按先进先出顺序一次取一条完整消息。发送函数返回成功前已复制载荷，调用方可以复用源缓冲区。收发缓冲区均不得与 Ring 存储重叠。

每条记录由两字节小端载荷长度和非空载荷组成，长度头与载荷都可能跨越缓冲区末尾。容量为 N 字节的 Ring 保留一个空槽，最小容量为 4，单条载荷上限为 N−3。多条消息共用一个保留槽，每条各占用载荷长度加 2 字节。

| 情况 | 发送 | 接收 |
| --- | --- | --- |
| 成功 | `MODUS_SUCCESS` | 返回载荷字节数，空队列返回 0 |
| 空指针、零长度或零容量 | `MODUS_EINVAL` | `MODUS_EINVAL` |
| 目标 ID 无效 | 0 返回 `MODUS_EINVAL`，找不到对象返回 `MODUS_ENODEV` | 按基对象指针接收 |
| 未绑定存储或存储容量小于 4 | `MODUS_ENXIO` | `MODUS_ENXIO` |
| 读写索引越界 | `MODUS_EIO` | `MODUS_EIO` |
| 数据异常 | 节点无所属对象返回 `MODUS_EIO`，不扫描已有消息 | 队首长度头不完整、声明长度为 0 或载荷不足返回 `MODUS_EIO` |
| 超过容量 | 单条载荷超过 N−3 返回 `MODUS_EMAX` | 目标太小返回 `MODUS_EMAX`，可换大缓冲区重试 |
| 剩余空间不足 | `MODUS_EAGAIN`，可在接收方腾出空间后重试 | 不适用 |

失败时保留队列、游标、目标区和已有事件。损坏的队首不会自动跳过，调用方需要处理恢复。接收返回正值时，**只有返回长度内的字节有效**。较短的消息会留下上次接收的尾部字节，返回 0 或负值时整个目标区都可能仍是旧内容。普通字节流使用独立的 [`mringbuf`](../src/utilities/mringbuf.h)。

## 旧链表消息

[`mbase_MessagePost` 和 `mbase_MessagePend`](../src/mbase.h) 已标记为弃用。维护旧代码时注意以下区别。

- 发送端依次使用 `MODUS_MSG_ITEM_DECLARE`、`MODUS_MSG_ITEM_INITIALISE_LIST` 和 `MODUS_MSG_ITEM_UPDATE` 准备节点。投递只挂接发送方的节点，成功出队前必须保持节点、长度和载荷有效且不变。同一有效节点重复投递返回 `MODUS_EBUSY`，即使目标 ID 不同。
- 接收端使用 `MODUS_MSG_DECLARE` 和 `MODUS_MSG_GET_HANDLE`。队列按 `tListItem.wItemValue` 从大到小取，**同键后发先取**。按上述顺序初始化的新节点通常同为键 0。链表与 Ring 各自排队，两者之间没有统一的出队顺序。
- 两端均需设置 `hwMaxSize`。发送载荷为空、长度为 0 或超出发送容量返回 `MODUS_EINVAL`。接收目标太小返回 `MODUS_E2BIG` 并保留节点，空队列返回 `MODUS_ENODEV`。失败保留目标原有的 `hwLength` 和数据，只有返回正值才读取这次的有效载荷。

## 宿主回归

在 MODUS 根目录用 GCC、GNU ld 和支持屏障的 pthread 运行以下命令。

```sh
python tests/test_message_ring.py
python src/tests/run_mbase_events.py
```

[消息测试](../src/tests/test_mbase.c) 以真实投递生成跨界记录，覆盖满队、截断、重试、残留和两种队列的顺序。[事件测试](../src/tests/test_mbase_events.c) 从空注册表启动实际调度器，验证同 ID 寻址、两路调度、跨轮取消息和线程交错。宿主线程测试只覆盖事件位竞争，不能验证目标板中断屏蔽路径或 ISR 时序。

## 协程默认行为

[`mcoroutine.c`](../src/mcoroutine.c) 中的弱实现使 `mcoroutine_Init`、`mcoroutine_Run` 和 `mcoroutine_Insert` 都返回 0。默认实现不挂接节点，也不执行协程回调。依赖协程的工程应核对实际链接的实现。

## 结构示意

以下图示保留原版设计背景。消息边界、事件取走顺序与协程的默认实现以本文契约和当前源码为准。

[对象布局](mbase.assets/base_t.png) · [消息队列](mbase.assets/message.png) · [事件](mbase.assets/event-17200177187851.png) · [协程](mbase.assets/coroutine.png)
