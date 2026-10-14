clear;
clc;

scenarioFolder = fileparts(mfilename('fullpath'));
projectFolder = fileparts(scenarioFolder);
addpath(projectFolder);

disp("Scenario A: Multiple Buyers + Single Seller");
disp("Verify: Buyer with lowest SOC receives highest priority.");
disp(" ");

config = configSimulation();
nodes = initializeNodes(config);

% Node 1: Seller
nodes(1).SOC = 85;
nodes(1).Energy_Wh = config.batteryCapacity_Wh * nodes(1).SOC / 100;
nodes(1).Generation = 180;
nodes(1).Load = 60;

% Node 2: Buyer, lowest SOC, highest priority
nodes(2).SOC = 18;
nodes(2).Energy_Wh = config.batteryCapacity_Wh * nodes(2).SOC / 100;
nodes(2).Generation = 20;
nodes(2).Load = 100;

% Node 3: Buyer, higher SOC, lower priority
nodes(3).SOC = 25;
nodes(3).Energy_Wh = config.batteryCapacity_Wh * nodes(3).SOC / 100;
nodes(3).Generation = 30;
nodes(3).Load = 90;

for i = 1:length(nodes)
    nodes(i).Vbus = config.VbusNominal;
end

[tradingAllowed, dcBusStatus] = dcBusProtection(nodes, config);

nodes = classifyRole(nodes, config);
nodes = calculateSurplus(nodes);
[sellerList, buyerList] = checkEligibility(nodes);

totalSupply_Wh = 0;
for i = 1:length(sellerList)
    idx = sellerList(i);
    totalSupply_Wh = totalSupply_Wh + max(nodes(idx).Surplus, 0) * config.dt / 3600;
end

totalDemand_Wh = 0;
for i = 1:length(buyerList)
    idx = buyerList(i);
    if nodes(idx).Surplus < 0
        totalDemand_Wh = totalDemand_Wh + abs(nodes(idx).Surplus) * config.dt / 3600;
    end
end

if tradingAllowed
    [trades, unusedEnergy_Wh, remainingDeficit_Wh, dcBusSupport_Wh] = ...
        matchingEngine(nodes, sellerList, buyerList, config);

    price = pricingEngine(totalDemand_Wh, totalSupply_Wh, config);
    controlCommands = controlGenerator(trades, price);
else
    trades = table([], [], [], 'VariableNames', {'SellerID', 'BuyerID', 'TransferEnergy_Wh'});
    unusedEnergy_Wh = totalSupply_Wh;
    remainingDeficit_Wh = totalDemand_Wh;
    dcBusSupport_Wh = totalDemand_Wh;
    price = 0;
    controlCommands = controlGenerator(trades, price);
end

disp("Node Status:");
for i = 1:length(nodes)
    fprintf("Node %d | SOC = %.1f%% | Role = %s | Surplus = %.2f W\n", ...
        nodes(i).ID, nodes(i).SOC, nodes(i).Role, nodes(i).Surplus);
end

disp(" ");
disp("Matching Results:");
disp(trades);

disp("Control Commands:");
disp(controlCommands);

fprintf("Total Supply = %.6f Wh\n", totalSupply_Wh);
fprintf("Total Demand = %.6f Wh\n", totalDemand_Wh);
fprintf("Unused Energy = %.6f Wh\n", unusedEnergy_Wh);
fprintf("Remaining Deficit = %.6f Wh\n", remainingDeficit_Wh);
fprintf("DC Bus Support = %.6f Wh\n", dcBusSupport_Wh);
fprintf("Trading Price = %.6f token/Wh\n", price);
fprintf("DC Bus Status = %s\n", dcBusStatus);