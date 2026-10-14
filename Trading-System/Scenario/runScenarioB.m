clear;
clc;

scenarioFolder = fileparts(mfilename('fullpath'));
projectFolder = fileparts(scenarioFolder);
addpath(projectFolder);

disp("Scenario B: Multiple Sellers + Single Buyer");
disp("Verify: Seller with highest SOC supplies energy first.");
disp(" ");

config = configSimulation();
nodes = initializeNodes(config);

% Node 1: Seller, highest SOC, highest priority
nodes(1).SOC = 95;
nodes(1).Energy_Wh = config.batteryCapacity_Wh * nodes(1).SOC / 100;
nodes(1).Generation = 160;
nodes(1).Load = 40;

% Node 2: Seller, lower SOC, second priority
nodes(2).SOC = 80;
nodes(2).Energy_Wh = config.batteryCapacity_Wh * nodes(2).SOC / 100;
nodes(2).Generation = 120;
nodes(2).Load = 40;

% Node 3: Buyer
nodes(3).SOC = 20;
nodes(3).Energy_Wh = config.batteryCapacity_Wh * nodes(3).SOC / 100;
nodes(3).Generation = 20;
nodes(3).Load = 180;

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