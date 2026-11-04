// 代码编号：ESP-05-ACK | 用途：指令处理、模拟接受、ACK 队列与跨重启遥测序号
// 原始位置：capstone_mqtt_ack_package/capstone_mqtt_ack_test/ack_extension.h
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
#include <Preferences.h>
#include <esp_system.h>
#include "command_validation.h"

// MOCK ONLY. 300 W is a software-test cap, not a converter rating.
constexpr double MOCK_MAX_POWER_W = 300.0;
constexpr int SIM_PROFILE = 0; // 0: existing neutral; 1: simulated buyer for EMS test
constexpr bool MOCK_ONLY = true;
static_assert(MOCK_ONLY, "Hardware execution is deliberately not implemented");
const char *ACK_TOPIC = "capstone/v1/esp32-002/ack";
Preferences sequencePrefs;
cap2::Deduper commandIds;
char bootId[24];
bool sequenceReady=false;
uint64_t sequenceNext=0, sequenceLimit=0, firstBootSequence=0, lastPublishedSequence=0;
int64_t bootBarrierMs=0, mockExpiresMs=0;
bool mockActive=false;
uint32_t mockApplyCount=0, ackSequence=0;
struct Incoming {unsigned int length; char data[cap2::MAX_COMMAND_BYTES+1];};
Incoming incoming[4]; uint8_t incomingHead=0,incomingCount=0;
struct Ack {char data[768];};
Ack acks[8]; uint8_t ackHead=0,ackCount=0;

int64_t currentUtcMs() {
  if(!clockSynced)return 0;
  timeval tv;gettimeofday(&tv,nullptr);
  return int64_t(tv.tv_sec)*1000+tv.tv_usec/1000;
}
bool reserveSequences(uint64_t base) {
  constexpr uint64_t block=1024;
  if(base>cap2::MAX_JSON_INTEGER-block)return false;
  uint64_t end=base+block;
  if(sequencePrefs.putULong64("reserved",end)!=sizeof(uint64_t))return false;
  sequenceNext=base+1;sequenceLimit=end;return true;
}
bool initSequences() {
  uint64_t saved=sequencePrefs.getULong64("reserved",0);
  uint64_t utc=uint64_t(currentUtcMs());
  if(!reserveSequences(saved>utc?saved:utc))return false;
  firstBootSequence=sequenceNext;
  Serial.printf("SEQUENCE READY first=%llu reserved_through=%llu\n",(unsigned long long)firstBootSequence,(unsigned long long)sequenceLimit);
  return true;
}
bool nextSequence(uint64_t &value) {
  if(!sequenceReady)return false;
  if(sequenceNext>sequenceLimit && !reserveSequences(sequenceLimit)) {
    sequenceReady=false;Serial.println("SEQUENCE STORAGE FAILED; telemetry and mock commands blocked");return false;
  }
  value=sequenceNext;return true;
}
bool queueAck(const cap2::Command &c,const char *result,const char *reason,uint32_t count) {
  if(ackCount>=8)return false;
  char ts[24];if(!utcTimestamp(ts,sizeof(ts)))return false;
  JsonDocument d;d["schema_version"]=1;d["device_id"]=DEVICE_ID;
  if(c.id[0])d["command_id"]=c.id;else d["command_id"]=nullptr;
  d["timestamp_utc"]=ts;d["boot_id"]=bootId;d["ack_sequence"]=ackSequence+1;
  d["result"]=result;if(reason)d["reason"]=reason;else d["reason"]=nullptr;
  d["execution_mode"]="mock";d["simulated"]=true;d["controller_applied"]=false;
  d["mock_apply_count"]=count;
  if(!std::strcmp(result,"duplicate"))d["original_result"]="accepted";
  if(!std::strcmp(result,"accepted")){d["action"]=c.charge?"CHARGE":"DISCHARGE";d["target_power_w"]=c.power;}
  if(d.overflowed()||measureJson(d)>=sizeof(acks[0].data))return false;
  uint8_t slot=(ackHead+ackCount)%8;
  serializeJson(d,acks[slot].data,sizeof(acks[slot].data));++ackCount;++ackSequence;
  return true;
}
// UART 接入点 C：此函数当前只接受模拟目标；真实版本应另建控制板事务与反馈状态机。
void processCommand() {
  if(!incomingCount||ackCount>=8||!mqtt.connected()||!clockSynced)return;
  Incoming &in=incoming[incomingHead];cap2::Command command;
  cap2::Context ctx;ctx.now=currentUtcMs();ctx.bootBarrier=bootBarrierMs;
  ctx.maxPower=MOCK_MAX_POWER_W;ctx.firstSequence=firstBootSequence;ctx.lastSequence=lastPublishedSequence;ctx.bootId=bootId;
  const char *reason=cap2::validate(in.data,in.length,ctx,command);
  if(reason&&!std::strcmp(reason,"expired")) {
    const char *past=commandIds.check(command,millis());
    if(past&&(!std::strcmp(past,"duplicate")||!std::strcmp(past,"command_id_conflict")))reason=past;
  }
  if(!reason&&!sequenceReady)reason="sequence_storage_error";
  if(!reason)reason=commandIds.check(command,millis());
  const bool duplicate=reason&&!std::strcmp(reason,"duplicate");
  const char *result=duplicate?"duplicate":(reason?"rejected":"accepted");
  const char *ackReason=duplicate?"already_accepted":reason;
  if(!queueAck(command,result,ackReason,mockApplyCount+(reason?0:1))) {
    Serial.println("ACK ALLOCATION FAILED; no mock action; retry with new command after expiry");
  } else if(!reason) {
    // Single-threaded: nothing changes cache between check and record.
    // 以下只更新 MOCK 状态；没有 UART 发送，也没有 STM32 执行确认。
    commandIds.record(command,millis());++mockApplyCount;mockActive=true;mockExpiresMs=command.expires;
    Serial.printf("MOCK APPLY command_id=%s action=%s target_power_w=%.3f count=%lu NO HARDWARE OUTPUT\n",command.id,command.charge?"CHARGE":"DISCHARGE",command.power,(unsigned long)mockApplyCount);
  }
  Serial.printf("COMMAND RESULT id=%s result=%s reason=%s\n",command.id[0]?command.id:"null",result,ackReason?ackReason:"null");
  incomingHead=(incomingHead+1)%4;--incomingCount;
}
void flushAck() {
  if(!ackCount||!mqtt.connected())return;
  // PubSubClient publishes QoS 0: this is local write evidence, not broker ACK.
  bool ok=mqtt.publish(ACK_TOPIC,acks[ackHead].data,false);
  if(ok){Serial.printf("ACK write OK; confirm at observer %s\n",acks[ackHead].data);ackHead=(ackHead+1)%8;--ackCount;}
}
