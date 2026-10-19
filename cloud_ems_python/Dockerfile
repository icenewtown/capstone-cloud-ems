FROM python:3.12-slim

WORKDIR /app
COPY requirements.txt .
RUN python -m pip install --no-cache-dir -r requirements.txt
RUN mkdir -p /app/logs
COPY config.py ems.py mqtt_ems.py mqtt_probe.py mqtt_selftest.py mqtt_transport.py ca.crt ./
ENV MQTT_TLS_CA_FILE=/app/ca.crt
CMD ["python", "mqtt_ems.py"]
