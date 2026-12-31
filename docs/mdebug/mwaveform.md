# Modus V0.7 波形采集（MWaveform）

在引入 [modus.mk](../../modus.mk) 前设置 `MWAVEFORM_ENABLE := 1`。波形可以独立于日志和 Shell 构建，默认使用 SEGGER RTT 的 1 号上行通道。关闭波形时用 `#if MWAVEFORM_ENABLE` 保护应用调用，Makefile 在该配置下省略波形源文件。

## 确定采样时钟

板级先配置时间源并检查 `mtime_Init(hz)` 的返回值。使用 SysTick 时，每次进入中断先调用一次 `mtime_OnSysTick()`，保留板级所需的服务，再按需调用 `modus_Clock()`。详见[时间端口与中断约束](../v0.7/architecture.md)。

只选择一个 `mwaveform.Step()` 调用源。在启动采样中断前调用 `mwaveform.Init(NULL)` 配置默认协议和 RTT 缓冲。检查返回值，成功后注册通道、设定分频，再调用 `Start()`。`modus_Init` 不代替波形初始化。

- RTT 通道配置失败时，`Init` 返回 `MODUS_EIO`，模块保持停止状态。核对 `MWAVEFORM_RTT_CHANNEL` 小于 `SEGGER_RTT_MAX_NUM_UP_BUFFERS`。通道 0 预留给控制台。
- 自定义协议需要提供 `pack_desc`，单点模式还需要 `pack_data`，缺失时返回 `MODUS_EINVAL`。打包器须遵守现有缓冲容量。传入的协议表和绑定变量必须在使用期间保持有效。

| 调用源 | 配置 |
| --- | --- |
| 默认时钟 | 使用默认弱回调时，`modus_Clock()` 每轮调用一次 `Step()`。若板级每毫秒调用一次，默认每次采一帧样本。`MODUS_CLASS_CLOCK_ENABLE=0` 仍保留波形回调 |
| 外部定时器或控制 ISR | `SetRate(0)` 关闭默认步进，在同一个生产者中更新变量并调用 `Step()`。用 `SetStreamRate(period_ns, target_hz)` 指定调用周期和目标流率 |

`modus_Run()` 在前台调用 `mwaveform.Poll()`。脱离框架单独使用时，主循环需要持续调用 `Poll()`。单核上由一个中断生产样本、一个前台任务读取。先写入完整样本再发布写计数，RTT 接受完整帧后才释放槽位。此约定不覆盖多核或多线程并发。

`Stop()` 停止新采样，前台仍可通过 `Poll()` 发送未满一批的尾部数据。直接 `Start()` 会保留已入队的样本和序号，重置分频相位并重新请求描述及元数据。改变通道布局或采样周期前应先停采、排空旧队列，避免用新配置解释旧样本。重新 `Init` 会清空队列、通道和统计，应在生产者停用时执行。

## 配置通道

- `AddVariable` 绑定长期有效的地址。`MWAVEFORM_VAR_RAW` 读取 `int16_t` 原始值，`MWAVEFORM_VAR_FLOAT` 读取 `float` 并乘以比例系数。通道到期时由 Step 读取变量。
- `AddChannel` 注册手动通道。`Push` 按比例缩放浮点值，`PushRaw` 接收已量化的 `int16_t`。两者暂存当前值，同一样本多次写入保留最新值。下次需要新样本时继续推送。
- 名称最多保留 7 字节。检查注册结果，`0xFF` 表示失败，例如空名称指针、通道满或描述帧放不进 RTT 缓冲。浮点输入应为有限值，缩放后落在 `int16_t` 范围内，调用方负责限幅。

示例假设中断周期为 50 000 ns（20 kHz）。目标流率 10 kHz，慢通道目标 1 kHz。温度使用百分之一摄氏度作为原始单位。下面的返回值反映分频结果，实际传输能力需要在板上测量。

```c
#include <stddef.h>
#include "mdebug/mwaveform.h"

#if MWAVEFORM_ENABLE
static int16_t s_hwCurrent;
static uint8_t s_chTemp;

int app_WaveInit(void)
{
    const int rc = mwaveform.Init(NULL);
    if (rc != MODUS_SUCCESS) {
        return rc;
    }
    const uint8_t current = mwaveform.AddVariable(
        "Iu", 1.0f, &s_hwCurrent, MWAVEFORM_VAR_RAW);
    s_chTemp = mwaveform.AddChannel("Temp", 100.0f);
    if (current == 0xFFU || s_chTemp == 0xFFU) {
        return MODUS_EINVAL;
    }

    mwaveform.SetRate(0U);
    if (mwaveform.SetStreamRate(50000U, 10000U) != 10000U ||
        mwaveform.SetChannelRate(s_chTemp, 1000U) != 1000U) {
        return MODUS_EINVAL;
    }
    mwaveform.Start();
    return MODUS_SUCCESS;
}

void app_Sample(int16_t current, int16_t temp_centi)
{
    s_hwCurrent = current;
    mwaveform.PushRaw(s_chTemp, temp_centi);
    mwaveform.Step();
}
#endif
```

`app_WaveInit()` 成功后，每次控制 ISR 调用一次 `app_Sample`。`SetStreamRate` 和 `SetChannelRate` 均采用整数分频，分频因子最大为 255。`SetChannelRate(ch, 0)` 取消通道分频，手动通道仍需提供值。用 `SetRate(n)`（`n > 0`）或 `SetDecimation(n)` 单独调整分频时，记得用 `SetSamplePeriodNs` 同步实际上报的样本周期。

## 缓冲与发送

默认批量模式下，Step 计算本次采样的通道掩码，向单生产者、单消费者样本环写入一条记录。样本环满时丢弃本次样本。队列达到实际批量上限时，前台 Poll 立即打包。首批不足上限时从空队列的 `Start()` 计时，之后从上次成功发送数据帧计时。刷新间隔设为 0 时，Poll 每轮都尝试发送现有样本。关闭批量模式后，Step 直接打包单点帧，Poll 从 FIFO 向 RTT 写入。

| 配置项 | 默认值 | 用途 |
| --- | --- | --- |
| `MWAVEFORM_MAX_CHANNELS` | 16 | 注册容量，范围为 1 到 16 |
| `MWAVEFORM_RTT_BUFFER_SIZE` | 1024 | 波形专用 RTT 上行缓冲字节数 |
| `MWAVEFORM_DECIMATION` | 1 | 初始流分频，范围为 1 到 255 |
| `MWAVEFORM_BATCH_ENABLE` | 1 | 批量模式，设为 0 选择单点 FIFO |
| `MWAVEFORM_BATCH_SIZE` | 64 | 批量刷新阈值与每帧最多样本数 |
| `MWAVEFORM_BATCH_DEPTH` | 128 | 样本环深度，范围为 1 到 65535 |
| `MWAVEFORM_BATCH_FLUSH_MS` | 10 | 未满一批时的刷新间隔，单位为毫秒 |
| `MWAVEFORM_FIFO_DEPTH` | 16 | 单点模式的帧队列深度，范围为 1 到 65535 |

[波形实现](../../src/mdebug/mwaveform.c) 使用 `mtime_NowMs()` 和无符号时间差处理刷新、描述帧、元数据及丢样统计。描述和元数据各自在成功发送约一秒后重发。写入失败时暂缓数据帧，下一次 Poll 优先重试失败的帧。即使微秒读数回绕，毫秒视图也能独立工作。若只收到整批数据，检查 `mtime_RawFrequency()` 是否非零、毫秒读数是否递增，以及前台是否持续 Poll。

### 默认协议

| 帧头 | 内容 | 校验 |
| --- | --- | --- |
| `AA 55 FD` | 通道数、名称和比例 | 8 位异或 |
| `AA 55 FE` | 协议版本、通道数、周期和批量环深度 | 8 位异或 |
| `AA 55 FC` | 起始样本索引、样本数、周期和带通道掩码的样本 | CRC16 |
| `AA 55 [seq]` | 单点帧，含通道掩码和相应样本。序号从 `00` 递增到 `FB` 后回到 `00` | 8 位异或 |

[默认打包器](../../src/mdebug/mwaveform_protocol.c) 的批量帧固定开销为 17 B。每个样本再加 `ceil(注册通道数 / 8)` 字节掩码和每个有效通道 2 B。RTT 环形缓冲始终要留 1 B 空位。设注册通道数为 `N`，缓冲总字节数为 `B`。

- 描述帧需要 `5 + 12 × N` 字节。单点模式下至少分配 18 B，批量模式下至少分配 21 B。若要注册全部 16 个通道，缓冲至少需要 198 B。
- 每帧可容纳的密集样本数为 `floor((B - 1 - 17) / (ceil(N / 8) + 2 × N))`。实际批量上限取该值、`MWAVEFORM_BATCH_SIZE` 与 `MWAVEFORM_BATCH_DEPTH` 三者的最小值。默认缓冲 1024 B、注册 16 个通道时，每帧最多装 29 个样本。模板配置 4096 B、10 通道、每批 64 个样本时，上限为 64。
- 批量大小必须大于 0，按配置的最大通道数计算的完整批量帧长度不能超过 65535 B。超出协议数组或长度字段的配置会在编译期报错。

## 排查丢样与拥塞

OpenOCD 已定位 RTT 控制块并启动 RTT 后，可将 0 号控制台和 1 号波形分别映射到本机端口。下列轮询间隔和端口仅供示例，MStudio 应使用相同的映射。

```text
rtt polling_interval 1
rtt server start 9090 0
rtt server start 9091 1
```

1. 无数据时，核对通道注册、`Start`、Step 调用源和 Poll 调用频率，再检查 RTT 通道和上位机连接。
2. `GetDropCount()` 统计采样队列满导致的累计丢样，`GetLastIntervalDrops()` 返回最近一个统计周期内的丢样。采样中断独占累计值，前台至少间隔一秒取两次快照，用无符号差计算区间丢样数。增长时检查前台延迟和队列深度，再评估降低流率或通道刷新率。
3. `GetRTTFullCount()` 统计 RTT 拥塞等发送受阻情况。数据帧写入不足时保留队列内容，供后续 Poll 重试。每次失败都会计数，请与实际丢样数分开查看。前台调用 `ClearDropCount()` 时更新统计基准，保留待发送数据。
4. 同时记录目标板、配置、实测速率、采集时长、队列丢样、RTT 拥塞和主机端缺口或校验错误。仅靠其中一项不能判定完整链路是否无损。

仓库根目录运行 `python src/mdebug/tests/run_tests.py` 可用模拟 RTT 和可控时钟检查两种模式的初始化失败、拥塞重试、毫秒回绕、停止重启、区间丢样和 FIFO 保留序号。板级传输带宽和控制 ISR 最晚响应时间仍需单独测量。
