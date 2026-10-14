function nodes = updateNodeProfiles(nodes, currentTime_s, config)

% updateNodeProfiles
% Generate 24-hour dynamic generation/load profiles.
%
% Solar generation:
% - zero at night
% - increases after 6:00
% - peaks around noon
% - decreases after 18:00
%
% Load:
% - base load
% - morning peak
% - evening peak

hour = mod(currentTime_s / 3600, 24);

% Solar profile: 0 at night, peak at noon
solarShape = max(0, sin(pi * (hour - 6) / 12));

% Load peaks
morningPeak = exp(-((hour - 8) / 2)^2);
eveningPeak = exp(-((hour - 19) / 3)^2);

loadShape = 1 + 0.35 * morningPeak + 0.55 * eveningPeak;

% Node-specific profiles
% Node 1: strong generation, moderate load
nodes(1).Generation = 220 * solarShape;
nodes(1).Load = 55 * loadShape;

% Node 2: weak generation, high load
nodes(2).Generation = 70 * solarShape;
nodes(2).Load = 95 * loadShape;

% Node 3: medium generation, medium load
nodes(3).Generation = 140 * solarShape;
nodes(3).Load = 75 * loadShape;

% Simple DC bus voltage behavior
totalGeneration = sum([nodes.Generation]);
totalLoad = sum([nodes.Load]);

if totalGeneration >= totalLoad
    vbus = config.VbusNominal;
else
    powerDeficit = totalLoad - totalGeneration;
    vbus = config.VbusNominal - 0.01 * powerDeficit;
end

for i = 1:length(nodes)
    nodes(i).Vbus = vbus;
end

end