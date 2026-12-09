"""Broker boundary. The browser never sees MQTT credentials."""

import logging
import ssl

import paho.mqtt.client as mqtt

from .config import Settings
from .core import DashboardCore


LOG = logging.getLogger(__name__)


class BrokerLink:
    def __init__(self, settings: Settings, core: DashboardCore):
        self.settings = settings
        self.core = core
        self.client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                                  client_id="capstone-dashboard", protocol=mqtt.MQTTv311)
        self.client.on_connect = self._connected
        self.client.on_message = self._message
        self.client.on_disconnect = self._disconnected
        self._started = False

    def start(self) -> None:
        s = self.settings
        if not s.mqtt_configured:
            LOG.warning("MQTT is unconfigured; dashboard will show no live data")
            return
        self.client.username_pw_set(s.mqtt_username, s.mqtt_password)
        self.client.tls_set(ca_certs=s.mqtt_ca_file, cert_reqs=ssl.CERT_REQUIRED)
        self.client.tls_insecure_set(False)
        self.client.connect_async(s.mqtt_host, s.mqtt_port, keepalive=30)
        self.client.loop_start()
        self._started = True

    def stop(self) -> None:
        if self._started:
            self.client.disconnect()
            self.client.loop_stop()
            self._started = False

    def _connected(self, client, userdata, flags, reason_code, properties) -> None:
        if reason_code.is_failure:
            LOG.error("Broker refused dashboard connection: %s", reason_code)
            return
        for device_id in self.settings.device_ids:
            for suffix in ("status", "telemetry", "ack"):
                client.subscribe(f"capstone/v1/{device_id}/{suffix}", qos=1)
        LOG.info("Dashboard subscribed to %d device topics", len(self.settings.device_ids) * 3)

    def _disconnected(self, client, userdata, disconnect_flags, reason_code, properties) -> None:
        LOG.warning("Dashboard broker disconnected: %s", reason_code)

    def _message(self, client, userdata, message) -> None:
        try:
            self.core.ingest(message.topic, message.payload, bool(message.retain))
        except Exception:
            LOG.exception("Dashboard rejected broker message")

    def publish(self, device_id: str, body: dict) -> str:
        if self.settings.mqtt_read_only:
            return "not_sent"
        if not self._started or not self.client.is_connected():
            return "not_sent"
        import json
        topic = f"capstone/v1/{device_id}/command"
        info = self.client.publish(topic, json.dumps(body, separators=(",", ":")), qos=1, retain=False)
        if info.rc != mqtt.MQTT_ERR_SUCCESS:
            return "not_sent"
        try:
            info.wait_for_publish(timeout=3)
        except (RuntimeError, ValueError):
            return "unknown"
        return "published" if info.is_published() else "unknown"
