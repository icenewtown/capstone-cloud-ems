function nodes = updateNodeStates(nodes, trades, config)

if isempty(trades)
    return;
end

for i = 1:height(trades)
    sellerID = trades.SellerID(i);
    buyerID = trades.BuyerID(i);
    transferEnergy_Wh = trades.TransferEnergy_Wh(i);

    sellerIndex = find([nodes.ID] == sellerID, 1);
    buyerIndex = find([nodes.ID] == buyerID, 1);

    nodes(sellerIndex).Energy_Wh = nodes(sellerIndex).Energy_Wh - transferEnergy_Wh;
    nodes(buyerIndex).Energy_Wh = nodes(buyerIndex).Energy_Wh + transferEnergy_Wh;
end

for i = 1:length(nodes)
    nodes(i).Energy_Wh = max(0, min(config.batteryCapacity_Wh, nodes(i).Energy_Wh));
    nodes(i).SOC = nodes(i).Energy_Wh / config.batteryCapacity_Wh * 100;
end

end