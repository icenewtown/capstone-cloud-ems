clear;
clc;

config = configSimulation();

nodes = initializeNodes(config);

% Manually define a simple test case
% Node 1: seller
nodes(1).SOC = 85;
nodes(1).Energy_Wh = config.batteryCapacity_Wh * nodes(1).SOC / 100;
nodes(1).Generation = 150;
nodes(1).Load = 50;

% Node 2: buyer, lower SOC, higher priority
nodes(2).SOC = 20;
nodes(2).Energy_Wh = config.batteryCapacity_Wh * nodes(2).SOC / 100;
nodes(2).Generation = 20;
nodes(2).Load = 100;

% Node 3: buyer, higher SOC, lower priority
nodes(3).SOC = 25;
nodes(3).Energy_Wh = config.batteryCapacity_Wh * nodes(3).SOC / 100;
nodes(3).Generation = 30;
nodes(3).Load = 80;

nodes = classifyRole(nodes, config);
nodes = calculateSurplus(nodes);
[sellerList, buyerList] = checkEligibility(nodes);

[trades, unusedEnergy_Wh, remainingDeficit_Wh, dcBusSupport_Wh] = matchingEngine(nodes, sellerList, buyerList, config);

totalSupply_Wh = 0;
for i = 1:length(sellerList)
    sellerIndex = sellerList(i);
    totalSupply_Wh = totalSupply_Wh + max(nodes(sellerIndex).Surplus, 0) * config.dt / 3600;
end

totalDemand_Wh = 0;
for i = 1:length(buyerList)
    buyerIndex = buyerList(i);
    if nodes(buyerIndex).Surplus < 0
        totalDemand_Wh = totalDemand_Wh + abs(nodes(buyerIndex).Surplus) * config.dt / 3600;
    end
end

price = pricingEngine(totalDemand_Wh, totalSupply_Wh, config);
controlCommands = controlGenerator(trades, price);
nodesBeforeUpdate = nodes;
nodes = updateNodeStates(nodes, trades, config);
disp("Node Roles:");
for i = 1:length(nodes)
    fprintf("Node %d: SOC = %.1f%%, Role = %s, Surplus = %.2f W\n", ...
        nodes(i).ID, nodes(i).SOC, nodes(i).Role, nodes(i).Surplus);
end

disp(" ");
disp("Eligible Sellers:");
disp(sellerList);

disp("Eligible Buyers:");
disp(buyerList);

disp(" ");
disp("Matching Results:");
disp(trades);

fprintf("Unused Energy = %.6f Wh\n", unusedEnergy_Wh);
fprintf("Remaining Deficit = %.6f Wh\n", remainingDeficit_Wh);
fprintf("DC Bus Support = %.6f Wh\n", dcBusSupport_Wh);
fprintf("Trading Price = %.6f token/Wh\n", price );
disp(" ");
disp("Control Commands:");
disp(controlCommands);
disp(" ");
disp("SOC Before and After Trading:");
for i = 1:length(nodes)
    fprintf("Node %d: SOC before = %.4f%%, SOC after = %.4f%%\n", ...
        nodes(i).ID, nodesBeforeUpdate(i).SOC, nodes(i).SOC);
end