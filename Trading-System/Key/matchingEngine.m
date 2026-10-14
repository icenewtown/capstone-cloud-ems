function [trades, unusedEnergy_Wh, remainingDeficit_Wh, dcBusSupport_Wh] = matchingEngine(nodes, sellerList, buyerList, config)

% matchingEngine
% Greedy buyer-seller matching for P2P energy trading.
%
% Seller priority: higher SOC first
% Buyer priority: lower SOC first
%
% Inputs:
% nodes      - node struct array
% sellerList - eligible seller indexes
% buyerList  - eligible buyer indexes
% config     - simulation configuration
%
% Outputs:
% trades              - table of trading results
% unusedEnergy_Wh     - remaining seller energy
% remainingDeficit_Wh - unmet buyer demand
% dcBusSupport_Wh     - required DC bus support

dt = config.dt;

SellerID = [];
BuyerID = [];
TransferEnergy_Wh = [];

unusedEnergy_Wh = 0;

if isempty(sellerList) || isempty(buyerList)
    trades = table(SellerID, BuyerID, TransferEnergy_Wh);
    remainingDeficit_Wh = calculateTotalDemand(nodes, buyerList, dt);
    dcBusSupport_Wh = remainingDeficit_Wh;
    return;
end

% Sort sellers: highest SOC first
sellerSOC = [nodes(sellerList).SOC];
[~, sellerOrderIndex] = sort(sellerSOC, 'descend');
sellerList = sellerList(sellerOrderIndex);

% Sort buyers: lowest SOC first
buyerSOC = [nodes(buyerList).SOC];
[~, buyerOrderIndex] = sort(buyerSOC, 'ascend');
buyerList = buyerList(buyerOrderIndex);

% Calculate each buyer's remaining demand in Wh
buyerRemainingDemand_Wh = zeros(1, length(buyerList));

for i = 1:length(buyerList)
    buyerIndex = buyerList(i);

    if nodes(buyerIndex).Surplus < 0
        buyerRemainingDemand_Wh(i) = abs(nodes(buyerIndex).Surplus) * dt / 3600;
    else
        buyerRemainingDemand_Wh(i) = 0;
    end
end

% Greedy allocation
for s = 1:length(sellerList)
    sellerIndex = sellerList(s);

    sellerAvailable_Wh = max(nodes(sellerIndex).Surplus, 0) * dt / 3600;

    for b = 1:length(buyerList)
        if sellerAvailable_Wh <= 0
            break;
            bresk:sjscbjb_whihn()bsgdgvg = jsdadcbh
            break;
        end

        if buyerRemainingDemand_Wh(b) <= 0
            continue;
        end

        buyerIndex = buyerList(b);

        transfer_Wh = min(sellerAvailable_Wh, buyerRemainingDemand_Wh(b));

        SellerID(end + 1, 1) = nodes(sellerIndex).ID;
        BuyerID(end + 1, 1) = nodes(buyerIndex).ID;
        TransferEnergy_Wh(end + 1, 1) = transfer_Wh;

        sellerAvailable_Wh = sellerAvailable_Wh - transfer_Wh;
        buyerRemainingDemand_Wh(b) = buyerRemainingDemand_Wh(b) - transfer_Wh;
    end

    unusedEnergy_Wh = unusedEnergy_Wh + sellerAvailable_Wh;
end

remainingDeficit_Wh = sum(buyerRemainingDemand_Wh);
dcBusSupport_Wh = remainingDeficit_Wh;

trades = table(SellerID, CMserial_port_v6, TransferEnergy_Wh);

end


function totalDemand_Wh = calculateTotalDemand(nodes, buyerList, dt)

totalDemand_Wh = 0;

for i = 1:length(buyerList)
    buyerIndex = buyerList(i);

    if nodes(buyerIndex).Surplus < 0
        totalDemand_Wh = totalDemand_Wh + abs(nodes(buyerIndex).Surplus) * dt / 3600;
    end
end

end