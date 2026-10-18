from dataclasses import dataclass
import math

@dataclass
class Node:
    ID: int
    SOC: float = 50.0
    Energy_Wh: float = 250.0
    Generation: float = 0.0
    Load: float = 0.0
    Vbus: float = 48.0
    Ibat: float = 0.0
    Role: str = "Neutral"
    Surplus: float = 0.0
    Eligible: bool = False

def initialize_nodes(c):
    return [Node(i+1, Energy_Wh=c.BATTERY_CAPACITY_WH*0.5, Vbus=c.VBUS_NOMINAL_V)
            for i in range(c.NUM_NODES)]

def update_node_profiles(nodes, time_s, c):
    hour=(time_s/3600.0)%24.0
    solar=max(0.0, math.sin(math.pi*(hour-6.0)/12.0))
    morning=math.exp(-((hour-8.0)/2.0)**2)
    evening=math.exp(-((hour-19.0)/3.0)**2)
    load_shape=1.0+0.35*morning+0.55*evening
    profiles=[(220.0,55.0),(70.0,95.0),(140.0,75.0)]
    for n,(g,l) in zip(nodes,profiles):
        n.Generation=g*solar
        n.Load=l*load_shape
    tg=sum(n.Generation for n in nodes); tl=sum(n.Load for n in nodes)
    vbus=c.VBUS_NOMINAL_V if tg>=tl else c.VBUS_NOMINAL_V-0.01*(tl-tg)
    for n in nodes: n.Vbus=vbus

def dc_bus_protection(nodes,c):
    return (False,"Suspended") if any(n.Vbus<c.VBUS_THRESHOLD_V for n in nodes) else (True,"Normal")

def classify_role(nodes,c):
    for n in nodes:
        n.Role="Seller" if n.SOC>c.SELLER_SOC_THRESHOLD else ("Buyer" if n.SOC<c.BUYER_SOC_THRESHOLD else "Neutral")

def calculate_surplus(nodes):
    for n in nodes: n.Surplus=n.Generation-n.Load

def check_eligibility(nodes):
    sellers=[n.ID for n in nodes if n.Role=="Seller" and n.Surplus>0]
    buyers=[n.ID for n in nodes if n.Role=="Buyer" and n.Surplus<0]
    return sellers,buyers

def calculate_total_supply(nodes,seller_ids,c):
    byid={n.ID:n for n in nodes}
    return sum(max(byid[i].Surplus,0)*c.DT_S/3600 for i in seller_ids)

def calculate_total_demand(nodes,buyer_ids,c):
    byid={n.ID:n for n in nodes}
    return sum(abs(byid[i].Surplus)*c.DT_S/3600 for i in buyer_ids if byid[i].Surplus<0)

def matching_engine(nodes,seller_ids,buyer_ids,c):
    byid={n.ID:n for n in nodes}
    sellers=sorted(seller_ids,key=lambda i:byid[i].SOC,reverse=True)
    buyers=sorted(buyer_ids,key=lambda i:byid[i].SOC)
    remaining={i:abs(min(byid[i].Surplus,0))*c.DT_S/3600 for i in buyers}
    available={i:max(byid[i].Surplus,0)*c.DT_S/3600 for i in sellers}
    trades=[]; unused=0.0
    for sid in sellers:
        energy=available[sid]
        for bid in buyers:
            if energy<=0: break
            if remaining[bid]<=0: continue
            transfer=min(energy,remaining[bid])
            if transfer<=0: continue
            trades.append({"SellerID":sid,"BuyerID":bid,"TransferEnergy_Wh":transfer})
            energy-=transfer; remaining[bid]-=transfer
        unused+=max(energy,0.0)
    deficit=sum(max(x,0.0) for x in remaining.values())
    return trades,unused,deficit,deficit

def pricing_engine(demand,supply,c):
    p=c.BASE_PRICE_TOKEN_PER_WH+c.K_PRICE*(demand-supply)
    return max(c.MIN_PRICE_TOKEN_PER_WH,min(c.MAX_PRICE_TOKEN_PER_WH,p))

def control_generator(trades,price):
    return [{"SellerID":t["SellerID"],"BuyerID":t["BuyerID"],
             "SellerCommand":"Discharge","BuyerCommand":"Charge",
             "TransferEnergy_Wh":t["TransferEnergy_Wh"],
             "TransferDirection":f'Node {t["SellerID"]} -> Node {t["BuyerID"]}',
             "TradingPrice":price} for t in trades]

def update_node_states(nodes,trades,c):
    if not trades: return
    byid={n.ID:n for n in nodes}
    for t in trades:
        byid[t["SellerID"]].Energy_Wh-=t["TransferEnergy_Wh"]
        byid[t["BuyerID"]].Energy_Wh+=t["TransferEnergy_Wh"]
    for n in nodes:
        n.Energy_Wh=max(0.0,min(c.BATTERY_CAPACITY_WH,n.Energy_Wh))
        n.SOC=n.Energy_Wh/c.BATTERY_CAPACITY_WH*100.0
