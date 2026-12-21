### object

![](mbase.assets/base_t.png)

#### register

```c
modus_base_cfg_t s_tTemplateBaseCfg = {
    .wId = TEMPLATE,                        // Set the ID to TEMPLATE
    .wParent = 0,                           // Set the parent to 0
    .FcnInterface = {
        .Clock = template_Clock,            // Set the Clock function to template_Clock
        .Run = template_Run,                // Set the Run function to template_Run
    },
};

int template_Init(uintptr_t wObjectAddr, uintptr_t wObjectCfgAddr)
{
    // Convert the given addresses to pointers
    template_t *ptThis = (template_t *)wObjectAddr;
    template_cfg_t *ptCfg = (template_cfg_t *)wObjectCfgAddr;

    // Check if the pointers are not NULL
    if (ptThis == NULL || ptCfg == NULL) {
        MLOG_PRINTF("Error: ptThis or ptCfg is NULL.");
        return MODUS_EFAIL;
    }

    /* Copy the configuration members to the object */

    /* Initialize the hardware */

    // Register the object in the MODUS list
    ptThis->ptBase = &s_tTemplateBase;
    if (ptThis->ptBase == NULL) {
        return MODUS_EAGAIN;
    } else {
        s_tTemplateBaseCfg.wParent = wObjectAddr;
        return mbase_Init(ptThis->ptBase, &s_tTemplateBaseCfg);
    }
}
```

### message

![](mbase.assets/message.png)

#### create

```c
// 创建一个有限长度的消息项
#define MODUS_MSG_ITEM_DECLARE(OBJECT,NAME,SIZE)                             \
        uint8_t ch##NAME##_Buffer[SIZE] = {0};                              \
        message_item_t t##NAME##item = {                                    \
            .tListItem.xItemValue = OBJECT,                                 \
            .pchMessage = ch##NAME##_Buffer,                                \
            .hwLength = 0,                                                  \
            .hwMaxSize = SIZE                                               \
        };                                                                  \
```

#### update data

```c
#define MODUS_MSG_ITEM_UPDATE(NAME, MESSAGE, LENGTH)                         \
    do{                                                                     \
        if((t##NAME##item).hwMaxSize >= LENGTH)                             \
        {                                                                   \
            memcpy((t##NAME##item).pchMessage, MESSAGE, LENGTH);            \
            (t##NAME##item).hwLength = LENGTH;                              \
        }                                                                   \
        else                                                                \
        {                                                                   \
            (t##NAME##item).hwLength = 0;                                   \
        }                                                                   \
    }while(0)
```

#### rev_send data

```c
// 发送消息
int mbase_MessagePost(uint32_t wId, message_item_t *ptMsgItem)
{
    // 根据id遍历object链表
    
    // 找到对应id的object后，将ptMsgItem挂在目标object上；
    /* 注意：该ptMsgItem所有权在post方源object，目标object只有读权限*/
    
    // 同时置位公共事件Modus_Event_Transition；这个是保留设计，当前不对该事件处理
}
// 接收消息
if(mbase_MessagePend(ptThis->ptBase, MODUS_MSG_GET_HANDLE(TemplateBufferGet)) > 0)
{
    uint16_t hwLength = MODUS_MSG_ITEM_GET_LENGTH(TemplateBufferGet);
    uint8_t *pchData = MODUS_MSG_ITEM_GET_BUFFER(TemplateBufferGet);
    // 处理数据
}
```



### event

![img](mbase.assets/event-17200177187851.png)

对象注册完成后才允许并发投递，运行期间注册表保持不变。`mbase_EventPost` 支持前台和 ISR，重复置同一位会合并。`mbase_EventPend` 一次取走并清除所有位，并发到达的位由本次或下一次读取取得。Shell 列表只读取快照。不要直接修改 `wEvent`。

编译器支持无锁 32 位操作时，投递使用原子按位或，取走使用原子交换。否则在单核目标上用已有 perfc 端口保存、屏蔽并恢复中断。该路径仅覆盖受端口屏蔽的中断。

### RingBuffer 消息

链表和 Ring 收发只允许在同一串行前台上下文中调用，禁止 ISR 访问、重入或并发任务访问。事件位保护不覆盖消息数据。连续投递可合并为一次通知，建议每轮 Run 主动尝试接收一条，不依赖每条消息都有独立事件。

Ring 保留 v0.6.1.5 的完整消息格式。每条消息存储两字节小端长度和非空载荷。N 字节的 Ring 保留一个空槽，单条载荷上限为 N−3。收发缓冲区不得与 Ring 存储重叠。

| 情况 | 发送 | 接收 |
| --- | --- | --- |
| 成功 | `MODUS_SUCCESS`，入队后设置 `Modus_Event_Transition` | 取走一条消息，返回载荷字节数。空队列返回 0 |
| ID 为 0、参数指针为空或长度为 0 | `MODUS_EINVAL` | `MODUS_EINVAL`（接收不使用 ID） |
| 未找到对象 | `MODUS_ENODEV` | 不适用 |
| 未绑定存储或容量小于 4 | `MODUS_ENXIO` | `MODUS_ENXIO` |
| 读写索引越界 | `MODUS_EIO` | `MODUS_EIO` |
| 记录异常 | 节点无所属对象返回 `MODUS_EIO`，不扫描已有消息 | 队首长度头不完整、声明长度为 0 或载荷不足返回 `MODUS_EIO` |
| 容量上限 | 单条载荷超过 N−3 返回 `MODUS_EMAX` | 目标容量不足返回 `MODUS_EMAX`，可换大缓冲区重试 |
| 剩余空间不足 | `MODUS_EAGAIN`，不覆盖旧消息 | 不适用 |

所有失败路径保留队列、游标、接收缓冲区及已有事件。损坏的队首不会自动跳过或清空，调用方须处理恢复。普通字节流使用独立的 `mringbuf` 工具。

### coroutine

![coroutine](mbase.assets/coroutine.png)

#### create

```c
mcoroutine_handle_t tGcoroutineTemplateHandle = {
    // 记录运行状态，当其运行时不可再次挂入协程链表
    .bIsRunning = false,
    .pfcn = NULL,
};
```

#### run

```c
// 将协程函数挂载到协程链表运行
if(MODUS_SUCCESS != mcoroutine_Insert(&tGcoroutineTemplateHandle, \
                                     (void *)ptThis, template_mcoroutine))
{
    MLOG_PRINTF("Error: mcoroutine_Insert failed.");
}

```

#### delete

```c
int mcoroutine_Run(void)
{
    // ...
    if(fsm_rt_cpl == tFsm)
    {
        // 当其运行结束时删除节点
        mcoroutine_Delete(ptHandle);
    }
}
```



