function nodes = classifyRole(nodes, config)

for i = 1:length(nodes)
    if nodes(i).SOC > config.sellerSOCThreshold
        nodes(i).Role = "Seller";
    elseif nodes(i).SOC < config.buyerSOCThreshold
        nodes(i).Role = "Buyer";
    else
        nodes(i).Role = "Neutral";
    end
end

end