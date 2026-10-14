function config = configSimulation()

config.numNodes = 3;

config.simulationHours = 24;
config.dt = 1;                      % sampling time, second
config.totalSteps = config.simulationHours * 3600;

config.VbusNominal = 48;
config.VbusThreshold = 45;

config.sellerSOCThreshold = 70;
config.buyerSOCThreshold = 30;

config.basePrice = 0.1;             % token/Wh
config.kPrice = 0.01;
config.minPrice = 0.01;
config.maxPrice = 1.0;

config.batteryCapacity_Wh = 500;    % each node battery capacity

end