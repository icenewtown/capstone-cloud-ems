# EMS 服务器权限与 MQTT 联调交接

更新时间：2026-11-06（马来西亚时间）。不在此文件记录密码或私钥。

## 账号分别能做什么

| 身份 | 已授予的范围 | 正确用途 |
| --- | --- | --- |
| Linux `ning292` | 可 SSH 登录；可用 `sudo -iu emsdev` 完整管理 `emsdev` 的项目和 Rootless Docker；无通用 root sudo。另可使用受限 `capstone-brokerctl` 管理 Broker。 | 开发、部署、查看 EMS。 |
| Linux `emsdev` | 拥有正在运行的 `cloud-ems-ecs` Rootless Docker 容器、代码和私密 EMS 环境文件。 | 正式 EMS 部署身份。 |
| MQTT `ems` | 读设备遥测、状态、ACK；写 `capstone/v1/+/command`。 | 仅供正式 EMS 服务连接 Broker。凭据保留在服务器私密配置中。 |
| MQTT `emsdev-ning292` | 读设备遥测、状态、ACK；仅在 `capstone/v1/dev-ning292/#` 和 `capstone/dev/ning292/#` 读写。 | 观察设备与隔离开发测试。**不能写设备 command Topic。** |
| MQTT `esp32-001`、`esp32-002`、`esp32-003` | 写自己的 telemetry、status、ack；读自己的 command。 | 各自设备或对应的模拟节点。 |
| MQTT `esp32-002-pc-test` | 读 node1/node2 的 telemetry、status、ack；读写 node1/node2 的 command；无 node3 权限。 | 临时电脑客户端测试，不作为正式 EMS 身份。 |

## 查看真正运行的 EMS

以 `ning292` 登录后：

```bash
sudo -iu emsdev
docker ps --filter name=cloud-ems-ecs
docker logs --tail 100 cloud-ems-ecs
```

`ning292` 自己执行 `docker ps` 连接的是 `/run/user/1001/docker.sock`，不会列出 `emsdev` 的容器。Broker 则属于另一套 Docker；查看 Broker 使用：

```bash
sudo -n /usr/local/sbin/capstone-brokerctl status
sudo -n /usr/local/sbin/capstone-brokerctl logs
```

当前正式 EMS 镜像为 `cloud-ems-ecs:ack-audit-20261106-puback`，第三节点映射为 `esp32-003`。`MQTT_COMMANDS_ENABLED=false`、`MQTT_MAX_COMMAND_POWER_W=0`。先保持 dry run，直到三节点上行、指令限制和设备保护均完成验收。

## 后续联调的判定顺序

1. 三个设备 ID 均持续发布 telemetry；`sequence` 必须大于该 EMS 进程上次接受的值（重连后也不能回退），UTC 时间戳与服务器相差不超过当前 5 秒时效窗口。各设备发布含 `boot_id` 的 status 并订阅自己的 command。
2. EMS 日志出现 `DECISION_AUDIT` 和 `DRY RUN command`，核对每条源序号、角色、功率、模式及安全抑制。缺任一设备时只会看到 `Waiting for telemetry`。
3. 需要做 command/ACK 测试时，由 `emsdev` 管理正式 EMS 服务并使用服务器现有的 MQTT `ems` 服务凭据。不得把 `emsdev-ning292` 用作设备 command 发布身份，也不要把密码复制到仓库或群聊。临时电脑测试账号的权限仅覆盖 node1/node2。
4. 只有在设备接收、功率限制、模式定义、硬件保护和回退条件都确认后才考虑开启真实 command。对同一 `command_id`，分别检查 MQTT 发布结果、设备接收记录、`boot_id` 匹配的 ACK、控制器实际执行与反馈；`simulated=true` 或 `controller_applied=false` 不能当作硬件执行证据。

**注意：** MQTT 3.1.1 QoS 1 客户端显示 PUBACK，即使 Broker 因 ACL 拒绝 PUBLISH 也可能如此。必须核对 ACL 与设备侧证据。2026-11-05 的独立测试实例使用 `emsdev-ning292` 发布到真实设备 `/command`，其日志里的旧措辞“Broker acknowledged command”不能证明设备收到。详见 [联调审计与时间轴](ems_ack_integration_audit_20261106.md)。

## Git 是后续修改的必需步骤

`/home/ning292/cloud_ems_mqtt_codex_20261019/` 目前没有 `.git`；它的 11 月 5 日 ACK 修改没有进入项目版本历史。`/home/ning292/apps/cloud-ems/` 有 Git，但副本停在旧提交。以后开发应以项目现有仓库或其 Git worktree 为基础，先确认 `git rev-parse --show-toplevel` 成功，再建功能分支、修改、审计、提交和发 PR。不要在已有项目的临时拷贝中另建一个互不相干的 Git 历史。

```bash
cd ~/apps/cloud-ems
git fetch origin
git switch -c feature/ems-next-step origin/main
git status --short --branch
# 修改和验证后：
git diff --check
git diff
git add <明确的文件路径>
git commit -m "Describe the EMS change"
```

每个阶段都记录提交 SHA、部署镜像 ID、服务器容器的环境开关与回退点。若服务器使用只读 GitHub 部署密钥，`git push` 会被拒绝；需在有写权限的个人 GitHub 环境推送同一提交或通过已授权的 GitHub 工具开 PR，不能以未提交的服务器文件代替版本管理。
