import json
import os
import time
from datetime import datetime, timezone
import paho.mqtt.client as mqtt

base = 'capstone/v1'
password = os.environ['MQTT_PASSWORD']
ca = os.environ['MQTT_TLS_CA_FILE']
received = {}
clients = []
connected = set()

def stamp():
    return datetime.now(timezone.utc).isoformat().replace('+00:00','Z')

for device, soc, generation, load in (
    ('node-a',80,300,100),('node-b',20,100,200),('node-c',50,50,50)):
    client = mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2, client_id='sim-'+device)
    client.username_pw_set(device,password)
    client.tls_set(ca_certs=ca)
    client.tls_insecure_set(False)
    def on_connect(c, userdata, flags, reason, properties, device=device):
        if reason.is_failure: raise RuntimeError(f'{device} connection failed: {reason}')
        connected.add(device)
        c.subscribe(f'{base}/{device}/command',qos=1)
    def on_message(c, userdata, message, device=device):
        command=json.loads(message.payload)
        received.setdefault(device,[]).append(command)
        ack={'schema_version':1,'device_id':device,'command_id':command['command_id'],
             'boot_id':'boot-'+device,'result':'accepted','execution_mode':'simulated',
             'simulated':True,'controller_applied':False,'timestamp_utc':stamp()}
        c.publish(f'{base}/{device}/ack',json.dumps(ack),qos=1)
    client.on_connect=on_connect
    client.on_message=on_message
    client.connect('127.0.0.1',18884,30)
    client.loop_start()
    clients.append((device,soc,generation,load,client))

until=time.monotonic()+5
while len(connected)<3 and time.monotonic()<until: time.sleep(.05)
if len(connected)!=3: raise RuntimeError(f'Only connected: {connected}')
for device,_,_,_,client in clients:
    client.publish(f'{base}/{device}/status',json.dumps({'schema_version':1,'device_id':device,
        'boot_id':'boot-'+device,'state':'simulated','timestamp_utc':stamp()}),qos=1)
for sequence in range(1,13):
    for device,soc,generation,load,client in clients:
        telemetry={'schema_version':1,'device_id':device,'sequence':sequence,'timestamp_utc':stamp(),
            'soc_pct':soc,'vbus_v':48.0,'ibat_a':0.0,'pgen_w':generation,'pload_w':load,'faults':[]}
        client.publish(f'{base}/{device}/telemetry',json.dumps(telemetry),qos=1)
    time.sleep(.55)
time.sleep(2)
for *_,client in clients:
    client.loop_stop();client.disconnect()
print('SIMULATED_RECEIVED_COMMANDS', {name:len(items) for name,items in received.items()})
if not received.get('node-a') or not received.get('node-b'):
    raise RuntimeError('Expected both active nodes to receive command')
