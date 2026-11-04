// 代码编号：ESP-05-VALIDATE | 用途：严格 JSON、设备/方向/功率/时效/启动校验与 RAM 去重
// 原始位置：capstone_mqtt_ack_package/capstone_mqtt_ack_test/command_validation.h
// 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
#pragma once
#include <ArduinoJson.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace cap2 {
constexpr size_t MAX_COMMAND_BYTES = 1024;
constexpr int64_t MAX_TTL_MS = 30000;
constexpr int64_t FUTURE_SKEW_MS = 1000;
constexpr uint64_t MAX_JSON_INTEGER = 9007199254740991ULL;

// Enforce strict JSON, including full consumption and unique unescaped ASCII keys.
// ArduinoJson then owns typed decoding. Four levels and 16 members bound work.
class StrictJson {
  const char *p_, *end_;
  void ws() { while (p_ != end_ && (*p_==' '||*p_=='\n'||*p_=='\r'||*p_=='\t')) ++p_; }
  bool eat(char c) { ws(); if (p_==end_ || *p_!=c) return false; ++p_; return true; }
  bool str(bool key=false, const char **start=nullptr, size_t *length=nullptr) {
    if (!eat('"')) return false;
    const char *s=p_;
    while (p_!=end_) {
      unsigned char c=*p_++;
      if (c=='"') { if(start)*start=s; if(length)*length=size_t(p_-s-1); return true; }
      if(c<32 || c>126) return false;
      if(c=='\\') {
        if(key || p_==end_) return false;
        char e=*p_++;
        if(e=='u') { for(int n=0;n<4;++n) { if(p_==end_)return false; char h=*p_++; if(!((h>='0'&&h<='9')||(h>='a'&&h<='f')||(h>='A'&&h<='F')))return false; } }
        else if(e==0 || !std::strchr("\"\\/bfnrt",e)) return false;
      }
    }
    return false;
  }
  bool number() {
    const char *s=p_;
    if(p_!=end_ && *p_=='-')++p_;
    if(p_==end_)return false;
    if(*p_=='0')++p_;
    else { if(*p_<'1'||*p_>'9')return false; while(p_!=end_ && *p_>='0'&&*p_<='9')++p_; }
    if(p_!=end_ && *p_=='.') { ++p_; const char *d=p_; while(p_!=end_&&*p_>='0'&&*p_<='9')++p_; if(d==p_)return false; }
    if(p_!=end_ && (*p_=='e'||*p_=='E')) { ++p_; if(p_!=end_&&(*p_=='+'||*p_=='-'))++p_; const char *d=p_; while(p_!=end_&&*p_>='0'&&*p_<='9')++p_; if(d==p_)return false; }
    return p_!=s;
  }
  bool value(int depth) {
    ws(); if(p_==end_ || depth>4)return false;
    if(*p_=='"')return str();
    if(*p_=='{')return object(depth+1);
    if(*p_=='[') {
      ++p_; ws(); if(p_!=end_&&*p_==']'){++p_;return true;}
      for(int n=0;n<16;++n) {if(!value(depth+1))return false; if(eat(']'))return true; if(!eat(','))return false;}
      return false;
    }
    for(const char *lit : {"true","false","null"}) {size_t n=std::strlen(lit); if(size_t(end_-p_)>=n && !std::memcmp(p_,lit,n)){p_+=n;return true;}}
    return number();
  }
  bool object(int depth) {
    if(depth>4 || !eat('{'))return false;
    ws(); if(p_!=end_&&*p_=='}'){++p_;return true;}
    const char *keys[16]; size_t lens[16];
    for(size_t n=0;n<16;++n) {
      if(!str(true,&keys[n],&lens[n]) || lens[n]==0 || lens[n]>64)return false;
      for(size_t i=0;i<n;++i)if(lens[i]==lens[n]&&!std::memcmp(keys[i],keys[n],lens[n]))return false;
      if(!eat(':')||!value(depth))return false;
      if(eat('}'))return true;
      if(!eat(','))return false;
    }
    return false;
  }
public:
  StrictJson(const char *p,size_t n):p_(p),end_(p+n){}
  bool valid() {bool ok=object(1); ws(); return ok && p_==end_;}
};

inline int digits(const char *s,size_t pos,size_t n) {
  int x=0; for(size_t i=0;i<n;++i){char c=s[pos+i];if(c<'0'||c>'9')return -1;x=x*10+c-'0';}return x;
}
inline bool utcMs(const char *s,int64_t &out) {
  if(!s)return false;size_t n=std::strlen(s);
  if(n<20||n>27||s[4]!='-'||s[7]!='-'||s[10]!='T'||s[13]!=':'||s[16]!=':'||s[n-1]!='Z')return false;
  int y=digits(s,0,4),m=digits(s,5,2),d=digits(s,8,2),h=digits(s,11,2),mi=digits(s,14,2),se=digits(s,17,2);
  if(y<2024||y>2099||m<1||m>12||d<1||h<0||h>23||mi<0||mi>59||se<0||se>59)return false;
  const int md[]={31,28,31,30,31,30,31,31,30,31,30,31};bool leap=y%4==0&&(y%100!=0||y%400==0);
  if(d>md[m-1]+(m==2&&leap))return false;
  int frac=0;
  if(n>20){if(s[19]!='.'||n<22)return false;size_t count=n-21; if(count>6)return false; for(size_t i=0;i<count;++i){char c=s[20+i];if(c<'0'||c>'9')return false;if(i<3)frac=frac*10+c-'0';}for(size_t i=count;i<3;++i)frac*=10;}
  int64_t days=0;for(int yr=1970;yr<y;++yr)days+=365+(yr%4==0&&(yr%100!=0||yr%400==0));
  for(int mo=1;mo<m;++mo)days+=md[mo-1]+(mo==2&&leap);
  days+=d-1;out=(((days*24+h)*60+mi)*60+se)*1000+frac;return true;
}
inline const char *stringValue(JsonVariantConst v) {
  if(!v.is<const char*>())return nullptr;
  JsonString s=v.as<JsonString>();return s.size()==std::strlen(s.c_str())?s.c_str():nullptr;
}
inline bool identifier(const char *s) {
  if(!s||!*s||std::strlen(s)>64)return false;
  for(;*s;++s)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||std::strchr("-_.:",*s)))return false;
  return true;
}
struct Command {
  char id[65]{}; bool charge=false; double power=0; int64_t issued=0,expires=0;
  bool hasSource=false; uint64_t source=0;
};
struct Context {
  int64_t now=0,bootBarrier=0; double maxPower=300.0;
  uint64_t firstSequence=0,lastSequence=0;
  const char *bootId=nullptr;
};
inline const char *validate(const char *raw,size_t n,const Context &ctx,Command &c) {
  c=Command{};
  if(n==0||n>MAX_COMMAND_BYTES)return "payload_size";
  if(!StrictJson(raw,n).valid())return "invalid_json";
  JsonDocument doc;
  auto error=deserializeJson(doc,raw,n,DeserializationOption::NestingLimit(4));
  if(error||!doc.is<JsonObject>())return "invalid_json";
  const char *id=stringValue(doc["command_id"]);
  if(!identifier(id))return "invalid_command_id";
  std::strcpy(c.id,id);
  const char *allowed[]={"schema_version","device_id","command_id","issued_at_utc","expires_at_utc","mode","action","target_power_w","source_sequences","trading_price_token_per_Wh","target_boot_id"};
  for(JsonPairConst pair:doc.as<JsonObjectConst>()) {
    bool known=false;for(const char *s:allowed)if(!std::strcmp(s,pair.key().c_str()))known=true;
    if(!known)return "unknown_field";
  }
  auto schema=doc["schema_version"];
  if(schema.is<bool>()||!schema.is<unsigned int>()||schema.as<unsigned int>()!=1)return "unsupported_schema";
  const char *dev=stringValue(doc["device_id"]);
  if(!dev||std::strcmp(dev,"esp32-002"))return "wrong_device";
  const char *mode=stringValue(doc["mode"]);
  if(!mode||std::strcmp(mode,"NORMAL"))return "invalid_mode";
  const char *action=stringValue(doc["action"]);
  if(!action|| (std::strcmp(action,"CHARGE")&&std::strcmp(action,"DISCHARGE")))return "invalid_action";
  c.charge=!std::strcmp(action,"CHARGE");
  auto power=doc["target_power_w"];
  if(power.is<bool>()||!power.is<double>())return "invalid_power";
  c.power=power.as<double>();
  if(!std::isfinite(c.power)||c.power<0||c.power>ctx.maxPower)return "power_out_of_range";
  if(!utcMs(stringValue(doc["issued_at_utc"]),c.issued)||!utcMs(stringValue(doc["expires_at_utc"]),c.expires))return "invalid_timestamp";
  if(!doc["target_boot_id"].isNull()) {
    const char *b=stringValue(doc["target_boot_id"]);
    if(!b||!ctx.bootId||std::strcmp(b,ctx.bootId))return "wrong_boot";
  }
  if(!doc["source_sequences"].isNull()) {
    if(!doc["source_sequences"].is<JsonObjectConst>())return "invalid_source_sequences";
    for(JsonPairConst pair:doc["source_sequences"].as<JsonObjectConst>()) {
      if(!identifier(pair.key().c_str())||pair.value().is<bool>()||!pair.value().is<uint64_t>()||pair.value().as<uint64_t>()>MAX_JSON_INTEGER)return "invalid_source_sequences";
    }
    auto source=doc["source_sequences"]["esp32-002"];
    if(!source.isNull()) {
      c.hasSource=true;c.source=source.as<uint64_t>();
      if(!ctx.firstSequence||c.source<ctx.firstSequence||c.source>ctx.lastSequence)return "source_not_this_boot";
    }
  }
  if(!doc["trading_price_token_per_Wh"].isNull()) {
    auto v=doc["trading_price_token_per_Wh"];
    if(v.is<bool>()||!v.is<double>()||!std::isfinite(v.as<double>())||v.as<double>()<0)return "invalid_price";
  }
  if(ctx.now<=0||ctx.bootBarrier<=0)return "clock_unavailable";
  if(c.expires<=c.issued||c.expires-c.issued>MAX_TTL_MS)return "invalid_ttl";
  if(c.issued>ctx.now+FUTURE_SKEW_MS)return "issued_in_future";
  if(ctx.now>=c.expires)return "expired";
  if(c.issued<ctx.bootBarrier)return "before_boot_sync";
  return nullptr;
}
inline bool sameControl(const Command&a,const Command&b) {
  return a.charge==b.charge&&a.power==b.power&&a.issued==b.issued&&a.expires==b.expires&&a.hasSource==b.hasSource&&(!a.hasSource||a.source==b.source);
}
class Deduper {
  struct Entry {bool used=false;uint32_t at=0;Command command;};
  Entry entries_[128]; int64_t newest_=0;
public:
  const char *evaluate(const Command&c,uint32_t tick,bool commit) {
    Entry *free=nullptr;
    for(auto &e:entries_) {
      if(e.used&&uint32_t(tick-e.at)>60000)e.used=false;
      if(!e.used){if(!free)free=&e;continue;}
      if(!std::strcmp(e.command.id,c.id))return sameControl(e.command,c)?"duplicate":"command_id_conflict";
    }
    if(c.issued<=newest_)return "out_of_order";
    if(!free)return "dedup_cache_full";
    if(commit){free->command=c;free->at=tick;free->used=true;newest_=c.issued;}return nullptr;
  }
  const char *check(const Command&c,uint32_t t){return evaluate(c,t,false);}
  const char *record(const Command&c,uint32_t t){return evaluate(c,t,true);}
};
}
