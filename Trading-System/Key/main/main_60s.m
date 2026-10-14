clear;
clc;

config = configSimulation();
nodes = initializeNodes(config);

% Start with 60 seconds for testing.
% After this works, change simulationSteps to config.totalSteps.
simulationSteps = 60;

% Initial SOC settings
nodes(1).SOC = 85;
nodes(2).SOC = 20;
nodes(3).SOC = 25;

for i = 1:length(nodes)
    nodes(i).Energy_Wh = config.batteryCapacity_Wh * nodes(i).SOC / 100;
end

% Data logging
timeLog = zeros(simulationSteps, 1);
socLog = zeros(simulationSteps, length(nodes));
priceLog = zeros(simulationSteps, 1);
tradedEnergyLog = zeros(simulationSteps, 1);
dcBusSupportLog = zeros(simulationSteps, 1);
tradingStatusLog = strings(simulationSteps, 1);

for t = 1:simulationSteps

    % Current simulation time
    currentTime_s = (t - 1) * config.dt;
    timeLog(t) = currentTime_s;

    % ------------------------------------------------------------
    % 1. Data Acquisition Layer
    % Update node generation/load/Vbus data
    % ------------------------------------------------------------

    % Simple test profile:
    % Node 1 has surplus energy
    nodes(1).Generation = 150;
    nodes(1).Load = 50;

    % Node 2 has energy deficit
    nodes(2).Generation = 20;
    nodes(2).Load = 100;

    % Node 3 has energy deficit
    nodes(3).Generation = 30;
    nodes(3).Load = 80;

    % Keep DC bus normal in this first test
    for i = 1:length(nodes)
        nodes(i).Vbus = config.VbusNominal;
    end

    % ------------------------------------------------------------
    % 2. DC Bus Protection
    % ------------------------------------------------------------

    [tradingAllowed, dcBusStatus] = dcBusProtection(nodes, config);
    tradingStatusLog(t) = dcBusStatus;

    % ------------------------------------------------------------
    % 3. Decision-Making Layer
    % ------------------------------------------------------------

    nodes = classifyRole(nodes, config);
    nodes = calculateSurplus(nodes);
    [sellerList, buyerList] = checkEligibility(nodes);

    totalSupply_Wh = calculateTotalSupply(nodes, sellerList, config);
    totalDemand_Wh = calculateTotalDemand(nodes, buyerList, config);

    if tradingAllowed
        [trades, unusedEnergy_Wh, remainingDeficit_Wh, dcBusSupport_Wh] = ...
            matchingEngine(nodes, sellerList, buyerList, config);

        price = pricingEngine(totalDemand_Wh, totalSupply_Wh, config);

        controlCommands = controlGenerator(trades, price);

        nodes = updateNodeStates(nodes, trades, config);
    else
        trades = table([], [], [], ...
            'VariableNames', {'SellerID', 'BuyerID', 'TransferEnergy_Wh'});

        unusedEnergy_Wh = totalSupply_Wh;
        remainingDeficit_Wh = totalDemand_Wh;
        dcBusSupport_Wh = totalDemand_Wh;
        price = 0;

        controlCommands = controlGenerator(trades, price);
    end

    % ------------------------------------------------------------
    % 4. Log Results
    % ------------------------------------------------------------

    for i = 1:length(nodes)
        socLog(t, i) = nodes(i).SOC;
    end

    priceLog(t) = price;
    tradedEnergyLog(t) = sum(trades.TransferEnergy_Wh);
    dcBusSupportLog(t) = dcBusSupport_Wh;

    % Display current step
    fprintf("Time = %d s | Price = %.6f token/Wh | Traded = %.6f Wh | DC Support = %.6f Wh | Status = %s\n", ...
        currentTime_s, price, tradedEnergyLog(t), dcBusSupport_Wh, dcBusStatus);
end

% ------------------------------------------------------------
% 5. Summary Output
% ------------------------------------------------------------

disp(" ");
disp("Final Node States:");
for i = 1:length(nodes)
    fprintf("Node %d: SOC = %.4f%%, Role = %s\n", ...
        nodes(i).ID, nodes(i).SOC, nodes(i).Role);
end

disp(" ");
disp("Last Step Trades:");
disp(trades);

disp(" ");
disp("Last Step Control Commands:");
disp(controlCommands);

% ------------------------------------------------------------
% 6. Plot Results
% ------------------------------------------------------------

figure;

subplot(4, 1, 1);
plot(timeLog, socLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (s)');
ylabel('SOC (%)');
title('Node SOC');
legend('Node 1', 'Node 2', 'Node 3');

subplot(4, 1, 2);
plot(timeLog, priceLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (s)');
ylabel('Price');
title('Trading Price');

subplot(4, 1, 3);
plot(timeLog, tradedEnergyLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (s)');
ylabel('Energy (Wh)');
title('Traded Energy per Step');

subplot(4, 1, 4);
plot(timeLog, dcBusSupportLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (s)');
ylabel('Energy (Wh)');
title('DC Bus Support');


function totalSupply_Wh = calculateTotalSupply(nodes, sellerList, config)

totalSupply_Wh = 0;

for i = 1:length(sellerList)
    sellerIndex = sellerList(i);
    totalSupply_Wh = totalSupply_Wh + max(nodes(sellerIndex).Surplus, 0) * config.dt / 3600;
end

end


function totalDemand_Wh = calculateTotalDemand(nodes, buyerList, config)

totalDemand_Wh = 0;

for i = 1:length(buyerList)
    buyerIndex = buyerList(i);

    if nodes(buyerIndex).Surplus < 0
        totalDemand_Wh = totalDemand_Wh + abs(nodes(buyerIndex).Surplus) * config.dt / 3600;
    end
end

end