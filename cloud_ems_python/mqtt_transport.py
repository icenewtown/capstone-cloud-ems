"""Shared MQTT client setup with optional TCP route override.

MQTT_HOST remains the TLS certificate identity. MQTT_CONNECT_HOST, when set,
changes only the TCP dial address. This is useful for an EMS container using
host networking to reach a same-host broker at 127.0.0.1 while retaining TLS
verification against the broker's certificate identity.
"""

import os
import socket

import paho.mqtt.client as mqtt


class RouteAwareClient(mqtt.Client):
    def __init__(self, *args, connect_host: str = "", **kwargs):
        self._ems_connect_host = connect_host.strip()
        super().__init__(*args, **kwargs)

    def _create_socket_connection(self):
        if not self._ems_connect_host or self._ems_connect_host == self._host:
            return super()._create_socket_connection()
        if self._get_proxy():
            raise RuntimeError(
                "MQTT_CONNECT_HOST route override cannot be combined with a SOCKS proxy"
            )
        return socket.create_connection(
            (self._ems_connect_host, self._port),
            timeout=self._connect_timeout,
            source_address=(self._bind_address, self._bind_port),
        )


def create_client(client_id: str) -> RouteAwareClient:
    host = os.environ.get("MQTT_HOST", "").strip()
    username = os.environ.get("MQTT_USERNAME", "").strip()
    password = os.environ.get("MQTT_PASSWORD", "")
    ca_file = os.environ.get("MQTT_TLS_CA_FILE", "").strip()
    missing = [
        name for name, value in (
            ("MQTT_HOST", host),
            ("MQTT_USERNAME", username),
            ("MQTT_PASSWORD", password),
            ("MQTT_TLS_CA_FILE", ca_file),
        ) if not value
    ]
    if missing:
        raise RuntimeError("Required MQTT settings are missing: " + ", ".join(missing))

    client = RouteAwareClient(
        callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
        client_id=client_id,
        protocol=mqtt.MQTTv311,
        connect_host=os.environ.get("MQTT_CONNECT_HOST", ""),
    )
    client.username_pw_set(username, password)
    client.tls_set(ca_certs=ca_file)
    client.tls_insecure_set(False)
    client.reconnect_delay_set(min_delay=1, max_delay=30)
    return client
