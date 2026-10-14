function price = pricingEngine(totalDemand_Wh, totalSupply_Wh, config)

% pricingEngine
% Calculate dynamic P2P trading price.
%
% Formula:
% Price = BasePrice + k * (Demand - Supply)
%
% If demand > supply, price increases.
% If supply > demand, price decreases.

price = config.basePrice + config.kPrice * (totalDemand_Wh - totalSupply_Wh);

% Limit price within allowed range
price = max(config.minPrice, price);
price = min(config.maxPrice, price);

end