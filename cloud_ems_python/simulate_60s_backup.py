import config
from ems import *
def main():
    nodes=initialize_nodes(config)
    for n,soc in zip(nodes,[85.0,20.0,25.0]):
        n.SOC=soc; n.Energy_Wh=config.BATTERY_CAPACITY_WH*soc/100
    for step in range(60):
        for n,g,l in zip(nodes,[150.0,20.0,30.0],[50.0,100.0,80.0]):
            n.Generation=g; n.Load=l; n.Vbus=config.VBUS_NOMINAL_V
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
        if step==59:
            print(f"Step 60 | status={status} | price={price:.6f} token/Wh")
            print("Roles used this step:",roles,"sellers:",sellers,"buyers:",buyers)
            print(f"Traded={sum(t['TransferEnergy_Wh'] for t in trades):.8f} Wh; unmet demand/DC support metric={support:.8f} Wh")
            for n in nodes: print(f"Node {n.ID}: SOC={n.SOC:.6f}%, role={n.Role}")
            print("Commands:",commands)
if __name__=="__main__": main()