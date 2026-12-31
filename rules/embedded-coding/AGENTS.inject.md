## Embedded Coding Rules (managed by deploy-embedded-rules.ps1)

- 写改嵌入式 C 前阅读项目的 `.agents/skills/embedded-coding/SKILL.md`。Modus 仓库内的规则源文件为 `rules/embedded-coding/SKILL.md`。
- 显式处理类型转换，避免混合符号比较。switch 含 default，case 以 break 结束，if-else-if 以 else 收尾。声明时初始化局部变量，检查返回值，只读指针加 const，文件顶部放置 #include。
- C 代码每行最多 78 字符，文件和函数头用 Doxygen，行内注释说明原因。
- Modus V0.7 用 `MODUS_DECLARE_OBJECT` 声明实例。Class 内嵌 `tBase`，实例独享状态和可选 Ring。先 `mbase_CanRegister`，准备完成后再 `mbase_Init`。ISR 可在注册结束后投递事件，Ring 仅供串行前台使用。
- 同步逻辑直接调用，简单状态机用 switch。跨轮等待用 `MPT_TASK` 和实例独占的 `mpt_t`。取消时推进到终态，错误由所有者锁存，安全复位后才清除。挂起期间不持有临界区。
- 板级检查 `mtime_Init(hz)`。使用 SysTick 的端口在中断入口先调用 `mtime_OnSysTick()`。前台用 `mtime_IsExpired` 或 `MPT_DELAY(MTIME_MS(n))`，不要阻塞。需要保护共享状态时配对调用 `modus_irq_save` 和 `modus_irq_restore`。
- 业务经 Driver 和 MDI 访问硬件。命令用 `MODUS_SHELL_CMD`，日志用 `MLOG` 或 `MLOGF`。硬实时 ISR 避免格式化输出。
- 每个模块保留可独立运行的测试入口。分别记录主机、交叉编译和实机结果。
