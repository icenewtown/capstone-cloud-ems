// 代码编号：TEST-01 | 用途：主机端指令校验/去重断言与 10000 个随机输入
// 原始位置：capstone_mqtt_ack_package/tests/test_validation.cpp
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
#include "../firmware/capstone_mqtt_ack_test/command_validation.h"
#include <cassert>
#include <iostream>
#include <random>
#include <string>

using namespace cap2;
int main(){
  int count=0;int64_t now;assert(utcMs("2026-11-03T13:30:00.500Z",now));
  Context ctx;ctx.now=now;ctx.bootBarrier=now-1000;ctx.firstSequence=100;ctx.lastSequence=110;ctx.bootId="test-boot";
  auto base=[](){JsonDocument d;d["schema_version"]=1;d["device_id"]="esp32-002";d["command_id"]="test-001";d["issued_at_utc"]="2026-11-03T13:30:00.300Z";d["expires_at_utc"]="2026-11-03T13:30:10.300Z";d["mode"]="NORMAL";d["action"]="CHARGE";d["target_power_w"]=100.0;d["source_sequences"]["esp32-002"]=110;return d;};
  auto check=[&](JsonDocument &d,const char *want){std::string s;serializeJson(d,s);Command c;const char*r=validate(s.data(),s.size(),ctx,c);assert((r==nullptr&&want==nullptr)||(r&&want&&!std::strcmp(r,want)));++count;};
  auto d=base();check(d,nullptr);
  d=base();d["target_power_w"]=true;check(d,"invalid_power");
  d=base();d["target_power_w"]="100";check(d,"invalid_power");
  d=base();d["target_power_w"]=-1;check(d,"power_out_of_range");
  d=base();d["target_power_w"]=301;check(d,"power_out_of_range");
  d=base();d["target_power_w"]=0;check(d,nullptr);
  d=base();d["target_power_w"]=INFINITY;check(d,"invalid_power");
  d=base();d["device_id"]="esp32-001";check(d,"wrong_device");
  d=base();d.remove("action");check(d,"invalid_action");
  d=base();d["action"]="STOP";check(d,"invalid_action");
  d=base();d["mode"]="CHARGE";check(d,"invalid_mode");
  d=base();d["schema_version"]=true;check(d,"unsupported_schema");
  d=base();d["schema_version"]=2;check(d,"unsupported_schema");
  d=base();d["command_id"]="bad id";check(d,"invalid_command_id");
  d=base();d["issued_at_utc"]="2026-11-03T13:29:59.000Z";check(d,"before_boot_sync");
  d=base();d["issued_at_utc"]="2026-11-03T13:30:02.000Z";check(d,"issued_in_future");
  d=base();d["expires_at_utc"]="2026-11-03T13:30:00.400Z";check(d,"expired");
  d=base();d["expires_at_utc"]="2026-11-03T13:30:40.000Z";check(d,"invalid_ttl");
  d=base();d["issued_at_utc"]="2026-02-29T13:30:00Z";check(d,"invalid_timestamp");
  d=base();d["issued_at_utc"]="2026-11-03T13:30:00.1234567Z";check(d,"invalid_timestamp");
  d=base();d["source_sequences"]["esp32-002"]=99;check(d,"source_not_this_boot");
  d=base();d["source_sequences"]["esp32-002"]=111;check(d,"source_not_this_boot");
  d=base();d["source_sequences"]["esp32-002"]=true;check(d,"invalid_source_sequences");
  d=base();d["target_boot_id"]="wrong";check(d,"wrong_boot");
  d=base();d["target_boot_id"]="test-boot";check(d,nullptr);
  d=base();d["trading_price_token_per_Wh"]=-.1;check(d,"invalid_price");
  d=base();d["unrecognised"]=1;check(d,"unknown_field");
  d=base();d.remove("source_sequences");check(d,nullptr);
  for(const char *s:{"{} trailing","{\"x\":1,\"x\":2}","{x:1}","{\"x\":01}","{\"x\":{\"y\":1,\"y\":2}}","{\"x\":1,}","{\"x\":NaN}","[]","{\"x\":1}{\"y\":2}"}){
    Command c;auto r=validate(s,std::strlen(s),ctx,c);assert(r&&!std::strcmp(r,"invalid_json"));++count;
  }
  d=base();std::string s;serializeJson(d,s);Command c;assert(!validate(s.data(),s.size(),ctx,c));
  Deduper ids;assert(!ids.check(c,1));assert(!ids.record(c,1));assert(!std::strcmp(ids.record(c,2),"duplicate"));++count;
  Command changed=c;changed.power=20;assert(!std::strcmp(ids.record(changed,3),"command_id_conflict"));++count;
  changed=c;std::strcpy(changed.id,"old-id");changed.issued--;assert(!std::strcmp(ids.record(changed,4),"out_of_order"));++count;
  changed=c;std::strcpy(changed.id,"new-id");changed.issued++;assert(!ids.record(changed,5));++count;
  Context later=ctx;later.now=c.expires+1;Command old;
  assert(!std::strcmp(validate(s.data(),s.size(),later,old),"expired"));
  assert(old.hasSource&&old.source==110&&!std::strcmp(ids.check(old,10),"duplicate"));++count;
  Deduper wrap;assert(!wrap.record(c,0xfffffff0));assert(!std::strcmp(wrap.check(c,10),"duplicate"));++count;
  assert(!std::strcmp(ids.record(c,70000),"out_of_order"));++count;
  Deduper full;Command many=c;for(int i=0;i<128;++i){std::snprintf(many.id,sizeof(many.id),"id-%d",i);many.issued=c.issued+i;assert(!full.record(many,i));}
  std::strcpy(many.id,"overflow");many.issued++;assert(!std::strcmp(full.record(many,129),"dedup_cache_full"));++count;
  int64_t a,b;assert(utcMs("2024-02-29T00:00:00Z",a));assert(utcMs("2024-03-01T00:00:00Z",b)&&b-a==86400000);assert(!utcMs("2026-13-01T00:00:00Z",a));assert(!utcMs("2026-11-03T13:30:00Zjunk",a));++count;
  std::mt19937 rng(42);for(int i=0;i<10000;++i){std::string garbage(rng()%1100,' ');for(char &ch:garbage)ch=char(rng()%128);Command out;validate(garbage.data(),garbage.size(),ctx,out);}
  std::cout<<"PASS "<<count<<" validation groups and 10000 bounded random payloads\n";
}
