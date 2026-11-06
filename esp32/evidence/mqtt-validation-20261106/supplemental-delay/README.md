# 补充材料　001 延迟 ACK

本目录单列，不计入第 1–5 项及第 7 项主归档。

[001 的终端截图](01-001-hold-and-sent.png)记录了 `esp32-001` 接受指令 `3ac1e10b-e078-524e-bb20-57bdad95af45`，显示 `ACK DELAY HOLD seconds=6`，随后以同一 ID 显示 `ACK DELAY SENT`。

新上传的 [EMS 原始日志](ems-20261106-dry-run.log.gz) 来自 `ems-20261106(1).log`，覆盖 11 月 6 日 **15:42:03 至 17:26:30**（马来西亚时间）。文件有 2,501 条决策记录，均为 `commands_enabled=false`，没有上述指令 ID，也没有 `COMMAND_PENDING`、`unknown_timeout` 或 `late_after_timeout`。该文件归为 dry-run 背景。001 截图对应的 EMS 侧验收证据仍待补入，需提供实际下发实例中同一 ID 的 `COMMAND_PENDING`、`unknown_timeout` 以及 `late_after_timeout=true`。

此压缩文件解压后保留原始字节，原始 SHA-256 为 `bcb82fb261bb4cbbc36e928dd879f3955ff466dd1a9d750ddbffdca920ca3af9`。
