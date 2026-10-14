function nodes = initializeNodes(config)

for i = 1:config.numNodes
    nodes(i).ID = i;
    nodes(i).SOC = 50;
    nodes(i).Energy_Wh = config.batteryCapacity_Wh * nodes(i).SOC / 100;

    nodes(i).Generation = 0;
    nodes(i).Load = 0;

    nodes(i).Vbus = config.VbusNominal;
    nodes(i).Ibat = 0;

    nodes(i).Role = "Neutral";
    nodes(i).Surplus = 0;
    nodes(i).Eligible = false;
end

end