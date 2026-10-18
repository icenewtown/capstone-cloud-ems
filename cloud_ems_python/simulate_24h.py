import csv
import config
from ems import *
def main():
    nodes=initialize_nodes(config)
    for n,soc in zip(nodes,[85.0,20.0,55.0]):
        n.SOC=soc; n.Energy_Wh=config.BATTERY_CAPACITY_WH*soc/100
    rows=[]
    for step in range(int(config.SIMULATION_HOURS*3600/config.DT_S)):
        t=step*config.DT_S
        update_node_profiles(nodes,t,config)
        allowed,status=dc_bus_protection(nodes,config)
        classify_role(nodes,config); roles=[n.Role for n in nodes]
        calculate_surplus(nodes)
        sellers,buyers=check_eligibility(nodes)
        supply=calculate_total_supply(nodes,sellers,config)
        demand=calculate_total_demand(nodes,buyers,config)
        if allowed:
            trades,unused,deficit,support=matching_engine(nodes,sellers,buyers,config)
            price=pricing_engine(demand,supply,config)
            commands=control_generator(trades,price)
            update_node_states(nodes,trades,config)
        else:
            trades=[]; support=demand; price=0.0; commands=[]
        rows.append({"time_s":t,"time_h":t/3600,"role_node_1":roles[0],"role_node_2":roles[1],"role_node_3":roles[2],
          "soc_node_1":nodes[0].SOC,"soc_node_2":nodes[1].SOC,"soc_node_3":nodes[2].SOC,
          "price_token_per_Wh":price,"traded_energy_Wh":sum(x["TransferEnergy_Wh"] for x in trades),
          "dc_bus_support_unmet_demand_Wh":support,"vbus_V":nodes[0].Vbus,"trading_status":status,
          "seller_ids":";".join(map(str,sellers)),"buyer_ids":";".join(map(str,buyers)),"trade_count":len(trades)})
    with open("ems_24h_log.csv","w",newline="",encoding="utf-8") as f:
        w=csv.DictWriter(f,fieldnames=rows[0].keys()); w.writeheader(); w.writerows(rows)
    print("24-hour simulation complete. Log saved as ems_24h_log.csv")
    for n in nodes: print(f"Node {n.ID}: SOC={n.SOC:.4f}%, last decision-time role={n.Role}")
    print("Total traded energy (Wh):",sum(r["traded_energy_Wh"] for r in rows))
if __name__=="__main__": main()
