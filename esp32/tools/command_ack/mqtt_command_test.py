#!/usr/bin/env python3
# 代码编号：PC-02 | 用途：向 mock 固件发送指令并订阅核对 ACK；不运行在 ESP32 上
# 原始位置：capstone_mqtt_ack_package/mqtt_command_test.py
# 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
"""Run directed command/ACK tests against capstone-ack-mock-v1 only.
Python >=3.10, paho-mqtt==2.1.0. Password is prompted, never logged.
"""
import argparse
from datetime import datetime, timedelta, timezone
import getpass
import json
from pathlib import Path
import queue
import ssl
import threading
import time
import uuid
import paho.mqtt.client as mqtt

DEVICE='esp32-002'
ROOT=f'capstone/v1/{DEVICE}'

def utc():return datetime.now(timezone.utc)
def iso(t):return t.isoformat(timespec='milliseconds').replace('+00:00','Z')
def command(boot,power=100.0):
    now=utc()
    return {'schema_version':1,'device_id':DEVICE,'command_id':str(uuid.uuid4()),
            'issued_at_utc':iso(now),'expires_at_utc':iso(now+timedelta(seconds=15)),
            'mode':'NORMAL','action':'CHARGE','target_power_w':power,'target_boot_id':boot}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--ca',type=Path,default=Path('ca.crt'))
    p.add_argument('--username',default='esp32-002-pc-test')
    p.add_argument('--case',choices=['valid','duplicate','id-conflict','expired','wrong-device','bad-json','out-of-range','all'],default='all')
    p.add_argument('--test-only',action='store_true')
    args=p.parse_args()
    if not args.test_only:p.error('Add --test-only for an isolated mock test with EMS commands disabled')
    if not args.ca.is_file():p.error(f'CA not found: {args.ca.resolve()}')
    password=getpass.getpass(f'MQTT password for {args.username}: ')
    if not password:p.error('Password cannot be empty')
    log_dir=Path('logs');log_dir.mkdir(exist_ok=True)
    log_path=log_dir/f'command-ack-{utc():%Y%m%dT%H%M%SZ}-{uuid.uuid4().hex[:6]}.jsonl'
    log=log_path.open('x',encoding='utf-8')
    lock=threading.Lock();state_lock=threading.Lock()
    def record(event,**fields):
        row={'time_utc':iso(utc()),'event':event,**fields}
        with lock:log.write(json.dumps(row,ensure_ascii=False)+'\n');log.flush()
    client=mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,client_id='cap2-cmd-test-'+uuid.uuid4().hex[:12],protocol=mqtt.MQTTv311)
    client.username_pw_set(args.username,password);del password
    client.tls_set_context(ssl.create_default_context(cafile=str(args.ca.resolve())))
    client.connect_timeout=10
    ready=threading.Event();failed=threading.Event();pending=set();status={};telemetry={};ack_queue=queue.Queue()
    def on_connect(c,u,f,reason,props):
        if reason.is_failure:record('login_rejected',reason=str(reason));failed.set();ready.set();return
        for suffix in ['status','telemetry','ack']:
            rc,mid=c.subscribe(ROOT+'/'+suffix,qos=1)
            if rc!=mqtt.MQTT_ERR_SUCCESS:failed.set();ready.set();return
            pending.add(mid)
    def on_subscribe(c,u,mid,codes,props):
        if any(code.is_failure for code in codes):record('subscription_rejected',mid=mid);failed.set()
        pending.discard(mid)
        if not pending or failed.is_set():ready.set()
    def on_message(c,u,msg):
        try:data=json.loads(msg.payload)
        except (ValueError,UnicodeDecodeError):return
        if not isinstance(data,dict) or data.get('device_id')!=DEVICE:return
        if msg.topic.endswith('/status'):
            with state_lock:status.clear();status.update(data)
        elif msg.topic.endswith('/telemetry') and not msg.retain:
            with state_lock:
                telemetry.clear();telemetry.update(data);telemetry['_received_monotonic']=time.monotonic()
        elif msg.topic.endswith('/ack'):
            record('ack_received',topic=msg.topic,payload=data,retain=msg.retain)
            if not msg.retain:ack_queue.put((time.monotonic(),data))
    client.on_connect=on_connect;client.on_subscribe=on_subscribe;client.on_message=on_message
    started=False
    try:
        client.connect('120.55.184.134',8883,30);client.loop_start();started=True
        if not ready.wait(20) or failed.is_set():raise RuntimeError('Login/subscription failed; inspect broker permissions')
        deadline=time.monotonic()+25
        while time.monotonic()<deadline:
            with state_lock:snapshot=dict(status);sample=dict(telemetry)
            if (snapshot.get('firmware')=='capstone-ack-mock-v1' and snapshot.get('execution_mode')=='mock'
                and snapshot.get('controller_applied') is False and sample.get('boot_id')==snapshot.get('boot_id')
                and time.monotonic()-sample.get('_received_monotonic',0)<3):break
            time.sleep(.1)
        else:raise RuntimeError('No fresh matching MOCK firmware status/telemetry. Upload the mock sketch and check read permissions')
        boot=snapshot['boot_id'];cap=snapshot['mock_max_power_w']
        print(f'MOCK firmware ready boot_id={boot}; log={log_path.resolve()}',flush=True)
        def send(payload,want,reason=None,previous_count=None):
            data=json.dumps(payload,separators=(',',':')) if isinstance(payload,dict) else payload
            cid=payload.get('command_id') if isinstance(payload,dict) else None
            sent=time.monotonic();record('command_sent',topic=ROOT+'/command',payload=data,qos=1,retain=False)
            info=client.publish(ROOT+'/command',data,qos=1,retain=False);info.wait_for_publish(timeout=5)
            if not info.is_published():raise RuntimeError('No broker PUBACK for test command')
            deadline=time.monotonic()+10
            while time.monotonic()<deadline:
                try:at,ack=ack_queue.get(timeout=.2)
                except queue.Empty:continue
                if at<sent or ack.get('command_id')!=cid or ack.get('boot_id')!=boot:continue
                assert ack.get('execution_mode')=='mock' and ack.get('controller_applied') is False,ack
                assert ack.get('result')==want,ack
                if reason is not None:assert ack.get('reason')==reason,ack
                if previous_count is not None:assert ack.get('mock_apply_count')==previous_count,ack
                record('test_pass',command_id=cid,expected=want,reason=reason)
                print(f'PASS id={cid} result={want} reason={ack.get("reason")} mock_count={ack.get("mock_apply_count")}',flush=True)
                time.sleep(.2)
                return ack
            raise RuntimeError(f'No correlated ACK for {cid}. Check ESP32, topic ACL and serial logs; do not assume execution')
        cases=['valid','duplicate','id-conflict','expired','wrong-device','bad-json','out-of-range'] if args.case=='all' else [args.case]
        for case in cases:
            payload=command(boot)
            if case=='valid':send(payload,'accepted')
            elif case=='duplicate':
                a=send(payload,'accepted');send(payload,'duplicate','already_accepted',a['mock_apply_count'])
            elif case=='id-conflict':
                a=send(payload,'accepted');payload['target_power_w']=101.0;send(payload,'rejected','command_id_conflict',a['mock_apply_count'])
            elif case=='expired':
                payload['issued_at_utc']=iso(utc()-timedelta(seconds=20));payload['expires_at_utc']=iso(utc()-timedelta(seconds=5));send(payload,'rejected','expired')
            elif case=='wrong-device':payload['device_id']='esp32-001';send(payload,'rejected','wrong_device')
            elif case=='bad-json':send('{"schema_version":','rejected','invalid_json')
            elif case=='out-of-range':payload['target_power_w']=float(cap)+1;send(payload,'rejected','power_out_of_range')
        record('suite_pass',cases=cases);print('ALL REQUESTED CASES PASSED. MOCK ONLY; no physical actuation verified.',flush=True)
    finally:
        client.disconnect()
        if started:client.loop_stop()
        log.close()

if __name__=='__main__':
    try:main()
    except (OSError,RuntimeError,AssertionError,ValueError) as exc:raise SystemExit(f'TEST FAILED: {exc}')
