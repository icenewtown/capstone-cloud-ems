# Cloud EMS Python starter

This is a first modular Python translation of the MATLAB EMS discussed in the project chat.

## Run in VS Code
1. Extract the ZIP and open the `cloud_ems_python` folder in VS Code.
2. Open Terminal > New Terminal.
3. Check Python: `python --version`
4. Quick test: `python simulate_60s.py`
5. Full synthetic 24-hour run: `python simulate_24h.py`
6. The 24-hour run writes `ems_24h_log.csv`.

The simulation scripts use only Python's standard library. The MQTT service
requires `paho-mqtt`; create its Conda environment from this folder with
`conda env create -f environment.yml` and run tests with
`conda run -n capstone-cloud-ems python -m unittest discover -s tests -v`.

MQTT command publication is disabled by default. Enabling it also requires a
fresh, explicitly real status from every mapped device, real telemetry from
the same boot, an armed and fault-free STM32, and a live broker connection.
The current ESP32 mock and read-only diagnostic modes cannot satisfy this gate.

## Model assumptions to preserve
- Fixed three-node model, 1-second time step.
- Seller if SOC > 70%; Buyer if SOC < 30%; otherwise Neutral.
- Eligibility requires both role and surplus sign.
- Greedy matching sorts sellers by descending SOC and buyers by ascending SOC.
- Price = base price + k*(demand - supply), clamped to min/max.
- As in the current MATLAB model, SOC/Energy change only through P2P trades.
- `dc_bus_support_unmet_demand_Wh` means unmet demand metric, not confirmed physical energy delivery.
- Validate against previous MATLAB outputs before claiming exact parity. MQTT is not included yet.
