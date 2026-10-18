# Cloud EMS Python starter

This is a first modular Python translation of the MATLAB EMS discussed in the project chat.

## Run in VS Code
1. Extract the ZIP and open the `cloud_ems_python` folder in VS Code.
2. Open Terminal > New Terminal.
3. Check Python: `python --version`
4. Quick test: `python simulate_60s.py`
5. Full synthetic 24-hour run: `python simulate_24h.py`
6. The 24-hour run writes `ems_24h_log.csv`.

Only Python's standard library is required.

## Model assumptions to preserve
- Fixed three-node model, 1-second time step.
- Seller if SOC > 70%; Buyer if SOC < 30%; otherwise Neutral.
- Eligibility requires both role and surplus sign.
- Greedy matching sorts sellers by descending SOC and buyers by ascending SOC.
- Price = base price + k*(demand - supply), clamped to min/max.
- As in the current MATLAB model, SOC/Energy change only through P2P trades.
- `dc_bus_support_unmet_demand_Wh` means unmet demand metric, not confirmed physical energy delivery.
- Validate against previous MATLAB outputs before claiming exact parity. MQTT is not included yet.
