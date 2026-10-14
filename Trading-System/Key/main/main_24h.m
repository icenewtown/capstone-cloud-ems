clear;
clc;

config = configSimulation();
nodes = initializeNodes(config);

% 24-hour simulation
simulationSteps = config.totalSteps;

% Initial SOC settings
nodes(1).SOC = 85;
nodes(2).SOC = 20;
nodes(3).SOC = 55;

for i = 1:length(nodes)
    nodes(i).Energy_Wh = config.batteryCapacity_Wh * nodes(i).SOC / 100;
end

% Data logging
timeLog = zeros(simulationSteps, 1);
socLog = zeros(simulationSteps, length(nodes));
priceLog = zeros(simulationSteps, 1);
tradedEnergyLog = zeros(simulationSteps, 1);
dcBusSupportLog = zeros(simulationSteps, 1);
vbusLog = zeros(simulationSteps, 1);
generationLog = zeros(simulationSteps, length(nodes));
loadLog = zeros(simulationSteps, length(nodes));
tradingStatusLog = strings(simulationSteps, 1);

for t = 1:simulationSteps

    currentTime_s = (t - 1) * config.dt;
    timeLog(t) = currentTime_s;

    % ------------------------------------------------------------
    % 1. Data Acquisition Layer
    % ------------------------------------------------------------

    nodes = updateNodeProfiles(nodes, currentTime_s, config);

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
        generationLog(t, i) = nodes(i).Generation;
        loadLog(t, i) = nodes(i).Load;
    end

    priceLog(t) = price;
    tradedEnergyLog(t) = sum(trades.TransferEnergy_Wh);
    dcBusSupportLog(t) = dcBusSupport_Wh;
    vbusLog(t) = nodes(1).Vbus;

    % Print every 10 minutes
    if mod(currentTime_s, 600) == 0
        fprintf("Time = %.2f h | Price = %.6f token/Wh | Traded = %.6f Wh | DC Support = %.6f Wh | Vbus = %.2f V | Status = %s\n", ...
            currentTime_s / 3600, price, tradedEnergyLog(t), dcBusSupport_Wh, nodes(1).Vbus, dcBusStatus);
    end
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

timeHours = timeLog / 3600;

figure;

subplot(5, 1, 1);
plot(timeHours, socLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (h)');
ylabel('SOC (%)');
title('Node SOC');
legend('Node 1', 'Node 2', 'Node 3');

subplot(5, 1, 2);
plot(timeHours, generationLog, 'LineWidth', 1.2);
grid on;
xlabel('Time (h)');
ylabel('Power (W)');
title('Generation Profile');
legend('Node 1', 'Node 2', 'Node 3');

subplot(5, 1, 3);
plot(timeHours, loadLog, 'LineWidth', 1.2);
grid on;
xlabel('Time (h)');
ylabel('Power (W)');
title('Load Profile');
legend('Node 1', 'Node 2', 'Node 3');

subplot(5, 1, 4);
plot(timeHours, priceLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (h)');
ylabel('Price');
title('Trading Price');

subplot(5, 1, 5);
plot(timeHours, tradedEnergyLog, 'LineWidth', 1.5);
hold on;
plot(timeHours, dcBusSupportLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (h)');
ylabel('Energy (Wh)');
title('Traded Energy and DC Bus Support');
legend('Traded Energy', 'DC Bus Support');

figure;

plot(timeHours, vbusLog, 'LineWidth', 1.5);
grid on;
xlabel('Time (h)');
ylabel('Voltage (V)');
title('DC Bus Voltage');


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