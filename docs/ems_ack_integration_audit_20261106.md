# EMS 指令与 ACK 联调审计（2026-11-06）

时间均为马来西亚时间（UTC+8）。本报告区分服务器日志、源码、隔离模拟测试和真实硬件执行；测试环境不连接实际 ESP32/STM32。

## 结论

同学在 `/home/ning292/cloud_ems_mqtt_codex_20261019/cloud_ems_python/mqtt_ems.py` 实现了待确认指令、`command_id`/`boot_id` ACK 关联和超时处理，该目录没有 Git，审计开始时也没有部署到运行中的 EMS。11 月 6 日 15:24 已将审计版部署到 `emsdev`，command 保持关闭。她的 `cloud-ems-mqtt:dev` 镜像创建于 10 月 19 日，早于 11 月 5 日的源码修改；线上 `cloud-ems-ecs` 属于另一 Docker daemon（用户 `emsdev`），镜像为 `cloud-ems-ecs:8aa8529`。

生产 EMS 在审计前及 15:24 首次更新后均配置为 `MQTT_DEVICE_ID_MAP=1:esp32-001,2:esp32-002,3:pending-node-3`、`MQTT_COMMANDS_ENABLED=false`、`MQTT_MAX_COMMAND_POWER_W=0`。常驻生产容器当时的日志显示等待 `pending-node-3` 遥测，没有该容器的生产决策、command PUBACK 或 node1 ACK。但后来审计发现 `ning292` 另起的测试 EMS 实例曾对真实 Broker 的设备 Topic 发布大量 command；详见下文。15:28 经用户确认，映射已更新为 `3:esp32-003`，但两个设备的实时遥测仍缺失。node1 的 status 能到达，但 11 月 6 日 06:00–06:46（UTC）出现 2373 条重复或乱序遥测告警，另有过期遥测。常驻生产链路在有效三节点遥测与发布开关两处受阻；同学另起的测试实例则主要被 Broker 对开发账号的 command 写入 ACL 阻断。

## 时间轴

| 时间（UTC+8） | 证据与事件 | 解释 |
| --- | --- | --- |
| 10 月 19 日 19:10 | `ning292` Docker 镜像 `cloud-ems-mqtt:dev` 创建。 | 此镜像不包含后来的 11 月 5 日源码改动。 |
| 10 月 27 日 10:39 左右 | `emsdev` 的 `cloud-ems-ecs:8aa8529` 容器创建；镜像 ID `sha256:43726ce...`。 | 这是实际运行的 EMS，与 `ning292` 镜像 ID `sha256:2475cc...` 不同。 |
| 11 月 4 日 20:00 | `ning292` 源码目录留下 `mqtt_ems.py.bak.20261104200021`。 | ACK 逻辑修改过程中有本地备份。 |
| 11 月 5 日 18:48 | Broker 记录 `esp32-001` 账号的一次成功连接。 | 仅证明客户端登录成功。 |
| 11 月 5 日 18:52、18:54 | Broker 记录同类客户端 `not authorised`。 | 这两次失败发生在 MQTT 登录阶段，不能证明 command 订阅或接收。 |
| 11 月 5 日 19:19 | `ning292` 的 `mqtt_ems.py` 最后修改。 | 新增 ACK 关联逻辑，尚未部署。 |
| 11 月 6 日 13:45–13:46 | EMS 日志从等待 `esp32-002` 和 `pending-node-3` 变为仅等待 `pending-node-3`。 | 三节点决策的输入未齐。 |
| 11 月 6 日约 14:08–14:31 | node1 遥测出现过期、重复或乱序告警；status 继续到达。 | Topic 上行可达，但遥测有效性不稳定。 |
| 11 月 6 日 15:13–15:14 | 独立 Broker 和新版 EMS 完成模拟三节点闭环。 | 证明软件 MQTT 收发与 ACK 关联可以运行；不证明真实硬件执行。 |
| 11 月 6 日 15:24 | 审计版镜像 `cloud-ems-ecs:ack-audit-20261106` 部署到 `emsdev`，旧容器重命名为 `cloud-ems-ecs-prev-20261106` 保留。 | 新容器连接生产 Broker，订阅被接受；command 仍关闭，第三节点仍缺失。 |
| 11 月 6 日 15:28 | 经用户确认，将线上映射改为 `3:esp32-003`；保留变更前容器 `cloud-ems-ecs-pre-map-20261106`。 | Broker 接受新订阅，command 仍为 false，功率上限仍为 0。 |
| 11 月 6 日 15:25 | Broker 因 keepalive 超时断开 `pcsim-esp32-001-11280d2925`。 | node1 模拟客户端未保持连接；此前另一 node1 客户端于 14:30 主动断开。当天未见 `esp32-003` 登录记录。 |
| 11 月 6 日约 15:29 | 生产 Broker 只读采样 10 秒。 | 仅 `esp32-002` 有 10 条遥测，`esp32-001` 和 `esp32-003` 在该窗口没有遥测。 |
| 11 月 6 日约 15:40 | 独立 Mosquitto 2.0 ACL 测试。 | 只读账号发布 `/command` 被 Broker 拒绝，MQTT 3.1.1 QoS1 客户端仍显示 PUBACK RC0。 |
| 11 月 6 日 15:42 | 更新常驻 EMS 的 PUBACK 日志措辞。 | 新镜像 `cloud-ems-ecs:ack-audit-20261106-puback` 已运行，原三节点映射及 command=false/上限0 未变。 |

## 实际阻断链

1. `ning292` 与 `emsdev` 使用不同的 Rootless Docker daemon；更改她的源码或镜像不会更新线上容器。审计后已授予 `ning292` 切换为 `emsdev` 的权限，并在 15:24 将审计版部署到线上；该阻断已解除。
2. 线上 EMS 原先映射 `pending-node-3`，该错误已于 15:28 修正为 `esp32-003`。算法仍要求三节点均有新鲜遥测；15:29 的采样窗口缺少 node1 和 node3，故不能生成决策。
3. node1 遥测的 `sequence` 若不大于上次值会被忽略；时间戳超过 `MQTT_STALE_AFTER_S=5` 秒亦被忽略。status 日志不能替代遥测有效性的证据。
4. 新版源码原先用全部 256 条记录作为容量上限，已完成 ACK 的记录仍保留 300 秒；每秒两条指令时约 128 秒会抑制新指令。独立工作树已改为只统计待确认记录，定向测试先复现失败、修正后通过。
5. 常驻线上容器 `MQTT_COMMANDS_ENABLED=false`，只会记录 dry run；当前还设置功率上限 0。此限制不约束同一服务器上另起的测试 EMS 实例：同学的独立测试日志证明这些实例曾向真实 Broker 发布 command。
6. 旧线上 ACK 处理只记录收到的字段，不维护 pending-command 关联。旧日志中的 ACK 不足以证明对应某条 EMS 指令。

## 隔离复现

- 位置：服务器 `/home/emsdev/apps/cloud-ems-ack-audit-20261106`，Git 分支 `codex/ack-integration-audit-20261106`。
- Broker：仅监听服务器 loopback `127.0.0.1:18884`，独立短期 CA、账号和与生产相同方向的 Topic ACL。
- EMS：单独测试容器挂载新版源码，三节点映射为 `node-a/b/c`，仅对隔离 Broker 启用 command，功率上限 500 W；未修改生产容器。
- 节点：三个 Python 软件模拟器持续发送新鲜遥测和 `boot_id` status；node-a、node-b 接收 command 并以 `execution_mode=simulated`、`controller_applied=false` 回 ACK。
- 结果：原有及新增测试共 16 项通过。隔离 EMS 日志记录 7 次 `DECISION_AUDIT`、14 条 `COMMAND_PENDING`、14 次 Broker command PUBACK、14 条已关联的 `COMMAND_ACK accepted`；0 条未匹配、0 条超时。隔离测试原始日志保存在 `evidence/isolated_ems_20261106.log` 和 `evidence/isolated_broker_20261106.log`。模拟器停止后，出现一次遥测过期抑制决策，符合预期。
- 范围：以上 ACK 由软件模拟器生成，不能证明 ESP32 收到、STM32 执行或电力硬件动作。

## 后续生产验收门槛

1. ACK 实现已按 Git 审计、构建并部署到 `emsdev`，command 保持关闭；新容器已连接 Broker。三节点生产 dry-run 决策仍待有效第三节点遥测验证。
2. 第三节点 ID 与 `MQTT_DEVICE_ID_MAP` 已确认并修正。仍需稳定发送三节点新鲜遥测，修正 node1 序号与时间戳，观察 `DECISION_AUDIT` 与 dry run 指令。
3. 确认指令字段、功率上限、设备保护和 mock/真实执行标识后，才启用生产 command；逐条核对 Broker PUBACK、设备接收、相同 `command_id`/`boot_id` 的 ACK 与状态反馈。
4. 若要证明硬件闭环，须另取 ESP32/STM32 日志及执行测量；本报告没有这些证据。

## 取证局限

Docker 和日志能证明账户、容器及消息事件，不能确认某条客户端操作由哪位同学亲自执行。Broker PUBACK 仅证明 Broker 收到发布，ACK `accepted` 在模拟器中不代表硬件执行。历史日志没有完整的所有容器配置快照，故不能断言 command 自部署以来从未开启过。

## 生产部署后复核（15:24）

运行容器 `cloud-ems-ecs` 使用镜像 `cloud-ems-ecs:ack-audit-20261106`，旧容器 `cloud-ems-ecs-prev-20261106` 保留供回退。新容器订阅获 Broker 接受；截至 15:24:23 的复核窗口，收到 3 条 node1 status、0 条生产决策、0 条 dry-run 指令及 0 条 ACK，日志继续等待 `pending-node-3`。原有环境配置 `MQTT_COMMANDS_ENABLED=false`、`MQTT_MAX_COMMAND_POWER_W=0` 未变。

## 第三节点映射及实时采样（15:28–15:29）

用户确认第三节点为 `esp32-003` 后，生产 EMS 重建为 `MQTT_DEVICE_ID_MAP=1:esp32-001,2:esp32-002,3:esp32-003`。`MQTT_COMMANDS_ENABLED=false`、`MQTT_MAX_COMMAND_POWER_W=0` 保持不变；订阅被 Broker 接受。10 秒只读订阅采样收到 `esp32-002` 遥测 10 条（最近 5 条时间戳年龄约 1.29–2.71 秒，序号递增），`esp32-001` 和 `esp32-003` 为 0。该结果只描述这一采样窗口，不能推断设备全天状态。Broker 记录 node1 电脑模拟客户端在 15:25:17 因 keepalive 超时断开；当天未找到 `esp32-003` 的登录记录。

## 补充发现：独立测试 EMS 曾向真实 Broker 发布指令

重新审计 `ning292` 目录下的 `ack-*` 日志后，必须更正“服务器没有任何指令发布”的宽泛说法。该说法只适用于当时核查的常驻 `cloud-ems-ecs` 容器，不适用于另起的测试实例。以下日志均记录连接 `120.55.184.134:8883`，TCP 路由为 `127.0.0.1`，TLS 主机验证开启；时间由日志 UTC 转为马来西亚时间。

| 测试日志 | Broker command PUBACK | 时间范围（UTC+8） | 目标 Topic | 设备 ACK 日志 |
| --- | ---: | --- | --- | ---: |
| `ack-step2-ems.log` | 142 | 11 月 5 日 19:24:44–19:25:55 | `esp32-001`、`esp32-002-pc-test` | 0 |
| `ack-step3-ems.log` | 128 | 11 月 5 日 19:34:16–20:06:11 | 主要为 `esp32-001`、`esp32-002-pc-test`，末尾有 2 条至 `esp32-002` | 0 |
| `ack-delay-20261105-ems.log` | 762 | 11 月 5 日 23:24:30–23:38:14 | `esp32-001`、`esp32-002` | 0 |
| `ack-delay-live-20261105-ems.log` | 1874 | 11 月 5 日 23:51:23–11 月 6 日 00:09:50 | `esp32-001`、`esp32-002` | 0 |
| `ack-timeout-late-ems.log` | 4846 | 11 月 5 日 23:14:34–11 月 6 日 14:23:33 | `esp32-001`、`esp32-002` | 0 |

这些文件可能记录重叠测试，**不可把计数相加**。原始日志仍位于 `ning292` 私有目录；其 SHA-256、首末事件和计数见 `evidence/teammate_live_command_audit_20261106.txt`。Broker PUBACK 只证明 Broker 接受发布，不能证明 ESP32 订阅、接收、回 ACK 或 STM32 执行。上述测试日志没有设备 ACK 记录。当前常驻生产 EMS 仍保持 command 关闭。

## 主因定位：开发账号没有设备 command 写权限，PUBACK 造成假成功

同学独立测试 EMS 的 Broker 登录记录使用 MQTT 用户 `emsdev-ning292`。生产 ACL 对该用户只授予设备 `telemetry`/`status`/`ack` 的读取权限，并将写入限制在 `capstone/v1/dev-ning292/#`、`capstone/dev/ning292/#`；`capstone/v1/esp32-001/command`、`esp32-002/command` 和 `esp32-002-pc-test/command` 均不在可写范围。线上正式账号 `ems` 才有 `capstone/v1/+/command` 的写权限。

在同版本 Mosquitto 2.0 的独立 loopback 测试中，用只读 ACL 对目标 command Topic 进行 MQTT 3.1.1 QoS 1 PUBLISH：Broker 记录 `Denied PUBLISH` 及内部 `PUBACK rc135`，客户端调试输出却显示 `received PUBACK (Mid: 1, RC:0)`。因此旧代码 `info.is_published()` 和“Broker acknowledged command”只能说明 QoS 1 往返，**不能证明 ACL 接受、转发或设备收到指令**。基于生产 ACL 与测试账号，可判定测试 EMS 对设备 command Topic 没有写权限；生产 Broker 的默认日志未逐条记录被拒的 PUBLISH，故不能逐条重建每次测试消息的处置。

审计分支已把误导性日志改为 `MQTT QoS1 PUBACK ... (ACL delivery not proven by MQTT 3.1.1)`。后续真要验证写权限，应使用有明确授权的 EMS 账号、隔离测试 Broker 或 MQTT 5 原因码，且用设备接收及同一 `command_id` 的 ACK 证明端到端结果。

## 日志措辞修复部署（15:42）

审计版代码将 `Broker acknowledged command` 改为 `MQTT QoS1 PUBACK ... (ACL delivery not proven by MQTT 3.1.1)`。更新镜像 `cloud-ems-ecs:ack-audit-20261106-puback` 的 16 项测试通过；常驻容器已替换，Broker 订阅被接受，命令开关继续关闭。旧容器 `cloud-ems-ecs-pre-puback-20261106` 保留作回退。
