function [sellerList, buyerList] = checkEligibility(nodes)

sellerList = [];
buyerList = [];

for i = 1:length(nodes)
    if nodes(i).Role == "Seller" && nodes(i).Surplus > 0
        sellerList = [sellerList, i];
    end

    if nodes(i).Role == "Buyer" || nodes(i).Surplus < 0
        buyerList = [buyerList, i];
    end
end

end