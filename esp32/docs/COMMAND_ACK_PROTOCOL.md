# Capstone2 command 和 ACK 正式协议建议稿 v1

适用设备：esp32-002。兼容现有 EMS 的 schema_version=1 和 action 字段。
本稿供软件成员与 ESP32 成员共同确认；当前附件只实现模拟控制器，禁止据此声称硬件已执行。

## Topic 与交付语义

| 消息 | Topic | 发布方 | QoS 和 Retain |
|---|---|---|---|
| command | capstone/v1/esp32-002/command | EMS 或授权测试账号 | QoS 1，Retain=false |
| ack | capstone/v1/esp32-002/ack | esp32-002 | 本版 QoS 0，Retain=false |
| status | capstone/v1/esp32-002/status | esp32-002 | 本版 QoS 0，Retain=true |
| telemetry | capstone/v1/esp32-002/telemetry | esp32-002 | 本版 QoS 0，Retain=false |

PubSubClient 2.8 的普通 publish 只支持 QoS 0。本版保留已验证客户端，不能把 ACK 的本地 write OK 当作云端接收证明。测试脚本实际订阅并匹配 ACK。若后续要求 ACK 使用 QoS 1，须另行更换客户端并验证，不能只修改 MQTTX 订阅 QoS。

当前回调没有 Retain 元数据，不能硬性识别并拒绝所有尚未过期的 retained command。发送端必须保持 Retain=false，并由 Broker 管理员清除遗留保留命令。接收端仍会检查时间、目标、boot 和重复 ID。不要把本版描述成已经实现 retained 标志检查。

## Command 必需字段

| 字段 | 类型 | 规则 |
|---|---|---|
| schema_version | 整数 | 必须为 1，布尔值不算整数 |
| device_id | 字符串 | 必须为 esp32-002，且消息位于本设备 command Topic |
| command_id | 字符串 | 1 至 64 个字符，允许字母数字及 - _ . :；每个新意图使用新 ID |
| issued_at_utc | 字符串 | UTC，YYYY-MM-DDTHH:MM:SS[.1至6位小数]Z；解析精度为毫秒 |
| expires_at_utc | 字符串 | 必须晚于 issued；有效期不超过 30 秒 |
| mode | 字符串 | 本阶段只允许 NORMAL |
| action | 字符串 | CHARGE 或 DISCHARGE；方向由 action 表达 |
| target_power_w | 数值 | 有限、非负，以 W 为单位；本模拟版本上限 300 W |

300 W 只是可复现的软件测试上限，不是已验证的转换器额定值。接入真实控制板前，必须另行确定方向、物理限值、超时和保护策略。0 W 表示该 action 的零功率目标；本版只更新模拟状态，不产生 GPIO 或 PWM 输出。

## 可选审计和会话字段

| 字段 | 规则 |
|---|---|
| source_sequences | 对象；各值是 0 至 2^53-1 的整数；如含 esp32-002，其值必须在本次启动已发布的序号范围内 |
| trading_price_token_per_Wh | 有限非负数；仅审计，不用于板端功率执行 |
| target_boot_id | 与当前 status.boot_id 相同的字符串；新发送工具应提供；旧 EMS 可暂时省略 |

这三个可选字段可省略或为 null；不接受其他未知顶层字段。对象键使用不带转义的 ASCII 名称；不允许重复 JSON 键。总 payload 限制为 1024 字节，JSON 嵌套最多 4 层。

source_sequences 用于回溯 EMS 输入。本版只验证字段类型和本设备启动范围，没有验证三节点全部数据的业务新鲜度；新鲜度和决策输入检查仍由 EMS 负责。

## 时效 去重与重启

1. 设备完成首次 NTP 同步后，记录本次启动的命令时间屏障。issued 早于该时刻的命令拒绝，不能在重启后重新应用旧目标。
2. issued 允许最多领先设备时钟 1 秒。收到时已到 expires 的新命令拒绝。EMS 当前默认生成约 2 秒 TTL；人工测试工具使用 15 秒 TTL，不改变 EMS 控制周期。
3. 已接受 ID 在 RAM 保留 60 秒，最多 128 项；不提前驱逐仍有效条目。缓存满时拒绝新目标。缓存按单调时钟维护。
4. 相同 ID、相同控制字段重发，返回 duplicate，original_result=accepted，mock_apply_count 不增加。已接受命令过期后的相同重试，在缓存仍存在时也只回报历史结果，不重新生效。
5. 相同 ID 改变 action、power、issued、expires 或本设备 source sequence，拒绝 command_id_conflict。只改变价格或其他节点序号不构成新的控制意图；此类审计字段以 EMS 原始发送记录为准。
6. 新 ID 的 issued 必须严格晚于最后接受的 issued，避免旧目标覆盖新目标。本实现精度为毫秒，因此每设备每毫秒至多一条新的控制意图。不要为重发更新 ID 或时间。
7. RAM 缓存不跨重启；重启防重放依靠首次同步时间屏障，以及可选 target_boot_id 和本设备 source 范围。NTP 时钟失准时可能拒绝合法命令，应先修复时钟，不绕过检查。
8. 模拟目标到期或连接丢失时清除 mock_active；不宣称已经实现物理控制板的回退动作。

## ACK 字段

| 字段 | 类型和含义 |
|---|---|
| schema_version | 整数 1 |
| device_id | 实际回复设备 esp32-002 |
| command_id | 原命令 ID；损坏 JSON 或没有有效 ID 时为 null |
| timestamp_utc | ACK 生成时的 UTC 时间 |
| boot_id | 本次启动标识；和 ack_sequence 联合区分设备重启 |
| ack_sequence | 本次启动递增的 ACK 序号 |
| result | accepted、rejected 或 duplicate |
| reason | accepted 为 null；其他结果为可检索的原因码 |
| execution_mode | 本版本固定 mock |
| simulated | 本版本固定 true |
| controller_applied | 本版本固定 false，绝不表示真实硬件已执行 |
| mock_apply_count | 当前启动期间模拟控制器接受新目标的次数 |
| original_result | duplicate 时为 accepted |
| action 和 target_power_w | accepted 时回显已接受的控制目标，不是测量值 |

accepted 表示字段和策略校验通过，已交给模拟控制器；它既不等于 STM32 接收，也不等于功率达到目标。真实执行状态和测量反馈需要后续控制板接口实现。

常用 reason：invalid_json、invalid_command_id、unsupported_schema、wrong_device、invalid_mode、invalid_action、invalid_power、power_out_of_range、invalid_timestamp、invalid_ttl、issued_in_future、expired、before_boot_sync、wrong_boot、invalid_source_sequences、source_not_this_boot、invalid_price、unknown_field、command_id_conflict、out_of_order、dedup_cache_full、sequence_storage_error。duplicate 的 reason 为 already_accepted。

损坏消息的 null ID ACK 只能作诊断，不能完成某条 command 的可靠业务关联。脚本的 bad-json 用例要求当前只有一个测试发布者且 EMS 自动命令关闭。

本版输入队列 4 项、待写 ACK 队列 8 项；拥塞时不应用新目标，可能没有 ACK。MQTT 总缓冲为 2048 字节，超过它的报文可能在进入回调前被客户端丢弃。服务端需把无 ACK 作为未知结果处理，不能推断动作已执行或未执行。

## ACK 丢失与服务端状态机

Broker 对 command 的 PUBACK 只表示协议交付，不表示设备 accepted。
EMS 按 device_id 和 command_id 保存 pending、accepted、rejected、unknown_timeout；duplicate 携带 original_result=accepted 时可补齐历史接受结果，不触发再次执行。
无 ACK 时先记为未知；可在有效期内重发完全相同的 command，不自动延长过期时间。缓存内的过期重复可报告历史结果；缓存已消失、设备已重启或回复不能关联时，保持结果未知，不能把 timeout 或 expired 重试自动解释成最初没有被接受。
当前仓库 mqtt_ems.py 主要打印 ACK 字段，尚未完成上述状态机；由软件成员补齐。

## 示例

以下只是格式示意，时间会过期。实际发送请运行 mqtt_command_test.py。

```json
{"schema_version":1,"device_id":"esp32-002","command_id":"cmd-demo-001","issued_at_utc":"2026-11-03T13:30:00.000Z","expires_at_utc":"2026-11-03T13:30:15.000Z","mode":"NORMAL","action":"CHARGE","target_power_w":100.0}
```

```json
{"schema_version":1,"device_id":"esp32-002","command_id":"cmd-demo-001","timestamp_utc":"2026-11-03T13:30:00Z","boot_id":"example-boot","ack_sequence":1,"result":"accepted","reason":null,"execution_mode":"mock","simulated":true,"controller_applied":false,"mock_apply_count":1,"action":"CHARGE","target_power_w":100.0}
```

## 已核对的兼容依据

- 当前仓库 cloud_ems_python/mqtt_ems.py，文件 SHA 67c561446bdfb5b4d40a0e7b9b36d740d55b470f。
- 仓库 docs/mqtt-contract.md 的示例尚未包含 action，需要软件成员更新。
- ArduinoJson 7.4.2： https://arduinojson.org/v7/revisions/ 和 https://arduinojson.org/v7/api/jsonvariant/is/
- Preferences： https://docs.espressif.com/projects/arduino-esp32/en/latest/api/preferences.html
- PubSubClient： https://github.com/knolleary/pubsubclient/tree/v2.8
## 2026-11-25 板端拒绝测试补充

本文原有 `accepted` 与 mock ACK 定义只适用于 `CAPSTONE_BOARD_LINK_DIAGNOSTIC=0` 的模拟模式。本地分支在 `CAPSTONE_BOARD_LINK_DIAGNOSTIC=1` 且显式启用 `CAPSTONE_BOARD_LINK_CONTROL_TEST=1` 时，接收 MQTT command，经 STM32 J4 UEXT 串口只验证**拒绝路径**。板端 ACK 的 MQTT 字段为 `result=rejected`、`source=stm32`、`execution_mode=diagnostic`、`simulated=false`、`controller_applied=false`，附 `stm32_fault_mask` 和 `stm32_power_armed`；ESP32 本地校验拒绝为 `source=esp32`，板端超时为 `result=unknown`、`source=transport`。此模式不发布真实 telemetry，不能视为真实充电。
