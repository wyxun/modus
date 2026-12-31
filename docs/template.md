# 用模板编写 Class 和 Driver

[双实例示例](../example/template/README.md)用同一个驱动管理两个模拟传感器。Class 负责启停、消息和故障，Driver 负责等待、采样和输出。先在仓库根目录用 GNU Make、GCC 和 GNU ld 运行原例。

```sh
make -C example/template test
```

看到 `PASS SensorA + SensorB: ring, sampling, restart, reset` 后，可以在自己的示例副本中试着添加第三个传感器。

第二个 `PASS calibration` 来自[异步校准示例](../example/template/calibration.c)。其中的 `sensor_Start` 展示原生 `switch` 分支里使用 `MPT_AWAIT_OP_TIMEOUT`。停机或超时会撤销转换请求，等硬件空闲后依次释放临时参考和电源。成功完成则保留电源。单独运行用 `make -C example/template calibration`。

## 在前台控制已知实例

[模板 Class](../example/template/template_class.h) 提供下列类型化接口。注册成功后，在调用 `modus_Run()` 的同一前台使用它们。传入空指针或未注册的静态实例会返回 `MODUS_EINVAL`。

| 调用 | 行为 |
| --- | --- |
| `template_class_Start(&tSensorA)` | 从当前时刻开始等待一个周期。已启动时保持原期限。故障未清时返回已锁存的错误 |
| `template_class_Stop(&tSensorA)` | 同步取消当前等待并将输出归零。重复停止无副作用，停止保留故障 |
| `template_class_Reset(&tSensorA)` | 只在已停止、端口恢复且输出为零时清除故障，否则返回 `MODUS_EBUSY`。成功后回到空闲 |
| `template_class_GetStatus(&tSensorA, &tStatus)` | 把状态、故障码和增益复制到 `template_class_status_t`，不取走事件 |

已知目标 ID 或在中断内发起控制时，调用 `mbase_EventPost(id, TEMPLATE_START)`，也可以投递 `TEMPLATE_STOP` 或 `TEMPLATE_RESET`。成功表示事件已送达。下一轮 [Class.Run](../example/template/template_class.c) 调用同一套控制函数，同轮启停以停止为先。故障期间只响应复位，重新启动需要另行请求。直接调用不会清除待处理事件。

## 给现有模板增加一个实例

在 [main.c](../example/template/main.c) 的文件作用域，紧接 `SensorB` 声明后加入以下代码。新实例每 5 µs 采样一次，使用独立端口，不需要消息环。

```c
#define SENSOR_C_ID (((uint32_t)MODUS_ID_SENSOR << MODUS_ID_BASEOFFSET) | 3U)

static template_port_t s_tPortC = {.hwInput = 9U};

MODUS_DECLARE_OBJECT(template_class, SensorC,
    .wId = SENSOR_C_ID,
    .tDriverCfg = {.ptPort = &s_tPortC, .wPeriodUs = MTIME_US(5U)},
)
```

宏生成 `tSensorC`、只读配置 `tSensorCCfg` 和一条初始化记录。将下列检查加到 `main` 最后的 `puts` 之前，沿用示例的 `CHECK`、`tStatus` 和模拟时钟。

```c
    const uint8_t chGainC = 3U;
    CHECK(mbase_MessagePostToRing(SENSOR_C_ID, &chGainC, 1U) == MODUS_ENXIO);
    template_PollAt(50U);
    CHECK(template_class_Start(&tSensorC) == 0);
    template_PollAt(54U);
    CHECK(s_tPortC.wSamples == 0U);
    template_PollAt(55U);
    CHECK(s_tPortC.wSamples == 1U && s_tPortC.wOutput == 9U);
    CHECK(template_class_Stop(&tSensorC) == 0);
    CHECK(template_class_GetStatus(&tSensorC, &tStatus) == 0);
    CHECK(tStatus.tState == TEMPLATE_IDLE && tStatus.chGain == 1U);
    CHECK(s_tPortC.wOutput == 0U && s_tPortC.wStops == 1U);
```

重新运行 `make -C example/template test`。C 同时省略了 `pchRingBuffer` 和 `hwRingSize`，发送增益返回 `MODUS_ENXIO`。Class 跳过接收，仍能正常启动。第 55 µs 以默认增益 1 输出 9，直接停止后立即归零。检查失败会打印行号并返回非零状态。

## 编写自己的 Class

- 每个实例按值拥有 `modus_base_t tBase`、Driver、业务状态和故障码。应用提供独占端口。需要接收消息时，配置一块独立的静态数组和对应容量，生命周期覆盖整个注册期。A 和 B 各有一块，C 省略。
- [template_class.c](../example/template/template_class.c) 的 Init 先检查参数和 `mbase_CanRegister`，再初始化 Driver。用局部 `modus_base_cfg_t` 传入实例 ID、`wParent`、可选接收区和长期有效的只读接口表，最后调用 `mbase_Init`。注册失败时只释放本实例已取得的资源。详见[注册规则](mbase.md)。
- 空闲和运行时每轮最多接收一条增益消息，即使没有新通知也检查已启用的 Ring。应用常量 `TEMPLATE_RING_BYTES` 同时限定模板的接收区和单次读取容量。默认每个 Ring 为 8 B，临时数组为 5 B，能完整取出任意可入队的载荷。若要增大容量，调整这一常量并检查栈预算。框架的 Ring 容量范围见[消息规则](mbase.md#ring-容量和失败处理)。
- 模板只接受 1 B 增益。成功出队的其他长度会触发 `MODUS_EINVAL`，Class 停止并锁存故障。复位保留 Base、注册关系和后续消息。原例第 48 µs 取出错误长度的增益，复位后第 49 µs 正常读到下一条增益 5。

## 让 Driver 跨轮等待

[template_driver.h](../example/template/template_driver.h) 为每个实例分配一个 `mpt_t tRunPt`。初始化时将它清零，校验端口和周期，只保存执行所需的 `ptPort` 和 `wPeriodUs`。下面是 [template_driver.c](../example/template/template_driver.c) 中的采样流程。

```c
MPT_TASK mpt_result_t template_driver_Run(template_driver_t *ptThis,
                                          mpt_action_t tAction)
{
    MPT(&ptThis->tRunPt, tAction) {
        MPT_DEFER(template_driver_Stop(ptThis));
        for (;;) {
            MPT_DELAY(ptThis->wPeriodUs);
            MPT_TRY(template_driver_Sample(ptThis));
            template_driver_Apply(ptThis);
        }
    }
}
```

`MPT_DELAY` 把控制权交还前台。下次调用时检查是否到期，采样后从当前时刻重新等待。主循环迟到时不会连续补采。`MPT_TRY` 将采样错误传回 Class，`MPT_DEFER` 在失败或取消时同步停止输出。

模板可以同步取消。若驱动需要多轮释放资源，Class 应保留停止中的状态，持续传入 `MPT_ACTION_CANCEL` 直到返回 `MPT_COMPLETE` 或负错误码。清理失败要保留故障，停止完成前不能再次启动。父操作通过 `MPT_AWAIT_OP` 向活动子操作传递取消。

每个活动流程独占一个稳定的上下文。用 `MPT_TASK` 标记可挂起函数，只在一个 C 文件中定义。跨挂起仍要用的数据存入实例。有限流程用 `MPT_FINISH()` 或 `MPT_FAIL(error)` 退出，避免直接 `return` 跳过清理。更多用法见 [MPT 接口](v0.7/interfaces.md#mpth)。

## 接入目标板

[模板 Makefile](../example/template/makefile) 用 `MTIME_RAW_SOURCE=template_ClockRaw` 注入 1 MHz 主机时钟。移植到 Cortex-M 时去掉主机选项和模拟时间源，用[板级 MDI](../src/mdi/README.md)替换模拟端口。先配置时钟，检查 `mtime_Init(hclk_hz)` 和 `modus_Init(&hw)`，再启动业务并在主循环调用 `modus_Run()`。

1 kHz SysTick 中断入口先调用 `mtime_OnSysTick()`，保留必要的板级服务。示例的 Class 没有中断工作，`Clock` 留空。按[时钟约束](v0.7/architecture.md#5-时间一致性与精度)安排取时和抢占。示例中的微秒数来自模拟时钟，目标板的实际响应还取决于前台轮询间隔。自行计时时用 `mtime_Now()` 保存起点，再用 `mtime_IsExpired(start, MTIME_MS(5U))` 检查 5 ms 是否到期。微秒计数按 32 位回绕，须在一整圈内检查到期。

## MStorage 配置

需要保存参数时，在引入 `modus.mk` 前设置 `MSTORAGE_ENABLE := 1`。板级提供 [`mdi_flash_t`](../src/mdi/legacy/mdi_types.h) 设备及专用可擦除区域。以下示例假设板级头文件已定义常量 `SETTINGS_FLASH_ADDR`，并由板级代码提供 `g_tSettingsFlash`。

```c
#include "modus.h"
#include "mstorage.h"

extern mdi_flash_t g_tSettingsFlash;
static uint8_t s_achMirror[80];
static uint8_t s_achRead[sizeof(s_achMirror)];

static const mstorage_data_t s_tData = {
    .ptFlash = &g_tSettingsFlash,
    .wFlashAddr = SETTINGS_FLASH_ADDR,
    .pchStorageStartAddr = s_achMirror,
    .hwStorageLength = sizeof(s_achMirror) - 2U,
};

MODUS_DECLARE_OBJECT(mstorage, Settings,
    .ptStorageObject = &s_tData,
    .hwStorageTimeOut = 5000U,
    .pchReadBuffer = s_achRead,
    .wReadBufferSize = sizeof(s_achRead),
)
```

- `hwStorageLength` 只计算载荷。RAM 镜像和 Flash 记录还要给 CRC-16 各留 2 B。载荷最多 62 B 时可省略两个读取缓冲字段。**超过 62 B 时，必须提供至少为载荷长度加 2 B 的独立读取缓冲区**，不得与 RAM 镜像重叠。示例的载荷为 78 B，两块 RAM 各 80 B。
- `ptFlash` 留空会使用 `modus_Init` 时传入的 `hw.ptAppFlash`。设备须提供读、写、擦除、解锁和加锁操作。读写操作成功时返回 0 或完整字节数，失败时返回负数。每个实例使用独立的 RAM、擦除区域和 ID。省略 `wId` 时使用 `MODUS_STORAGE`。
- 启动时先暂存读取结果，校验通过才覆盖 RAM。空白 Flash 会保留默认值并排队首次保存。CRC 错误保留 RAM，`tSettings.nLastError` 记录 `MODUS_EIO`。设备读取失败则该实例不注册。
- `hwStorageTimeOut` 的单位是对象 Clock 调用次数。每毫秒分发一次时，5000 次对应 5 秒。设为 0 或关闭对象 Clock 会停用周期检查。CRC 比较和实际擦写都在前台执行。向实例投递 `Event_Storage` 可请求保存，`Event_GetData` 请求读取。`Event_ResetDefault` 优先擦除 Flash、保留 RAM 并暂停自动保存，直到重启或显式保存成功。

在仓库根目录用 `python3 tests/test_mstorage.py` 运行[内存设备测试](../src/tests/test_mstorage.c)。板级仍需验证擦除边界、写入对齐、同步操作的阻塞时间和掉电恢复策略。

[返回首页](../readme.md) · [MStorage 接口](../src/mstorage.h) · [迁移清单](v0.7/migration.md)
