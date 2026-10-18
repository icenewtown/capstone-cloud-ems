
import csv
from ems import *
import config


def main():
    nodes = initialize_nodes(config)

    # Initialize the three nodes with the original SOC values.
    for n, soc in zip(nodes, [85.0, 20.0, 25.0]):
        n.SOC = soc
        n.Energy_Wh = config.BATTERY_CAPACITY_WH * soc / 100

    rows = []

    for step in range(60):
        # Fixed generation and load profiles for the 60-second test.
        for n, g, l in zip(
            nodes,
            [150.0, 20.0, 30.0],
            [50.0, 100.0, 80.0],
        ):
            n.Generation = g
            n.Load = l
            n.Vbus = config.VBUS_NOMINAL_V

        allowed, status = dc_bus_protection(nodes, config)

        # Record roles at decision time, before trading.
        classify_role(nodes, config)
        roles = [n.Role for n in nodes]

        calculate_surplus(nodes)
        sellers, buyers = check_eligibility(nodes)

        supply = calculate_total_supply(nodes, sellers, config)
        demand = calculate_total_demand(nodes, buyers, config)

        if allowed:
            trades, unused, deficit, support = matching_engine(
                nodes, sellers, buyers, config
            )
            price = pricing_engine(demand, supply, config)
            commands = control_generator(trades, price)

            traded_energy = sum(
                trade["TransferEnergy_Wh"] for trade in trades
            )

            # Update SOC after recording the decision-time roles.
            update_node_states(nodes, trades, config)

        else:
            trades = []
            commands = []
            support = demand
            price = 0.0
            traded_energy = 0.0

        # Save one row per second.
        rows.append({
            "time_s": step + 1,
            "role_node_1": roles[0],
            "role_node_2": roles[1],
            "role_node_3": roles[2],
            "soc_node_1": nodes[0].SOC,
            "soc_node_2": nodes[1].SOC,
            "soc_node_3": nodes[2].SOC,
            "price_token_per_Wh": price,
            "traded_energy_Wh": traded_energy,
            "seller_ids": ";".join(map(str, sellers)),
            "buyer_ids": ";".join(map(str, buyers)),
            "trading_commands": str(commands),
            "trading_status": status,
            "dc_bus_support_unmet_demand_Wh": support,
        })

        # Preserve the original final-step console summary.
        if step == 59:
            print(
                f"Step 60 | status={status} | "
                f"price={price:.6f} token/Wh"
            )
            print(
                "Roles used this step:",
                roles,
                "sellers:", sellers,
                "buyers:", buyers,
            )
            print(
                f"Traded={traded_energy:.8f} Wh; "
                f"unmet demand/DC support metric={support:.8f} Wh"
            )
            for n in nodes:
                print(
                    f"Node {n.ID}: SOC={n.SOC:.6f}%, "
                    f"role={n.Role}"
                )
            print("Commands:", commands)

    # Save the 60-second simulation log.
    with open(
        "cloud_ems_python/ems_60s_log.csv",
        "w",
        newline="",
        encoding="utf-8",
    ) as f:
        writer = csv.DictWriter(f, fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)

    print("60-second simulation complete.")
    print("Log saved as cloud_ems_python/ems_60s_log.csv")
    print(f"Total traded energy: "
          f"{sum(row['traded_energy_Wh'] for row in rows):.8f} Wh")


if __name__ == "__main__":
    main()
