function nodes = calculateSurplus(nodes)

for i = 1:length(nodes)
    nodes(i).Surplus = nodes(i).Generation - nodes(i).Load;  % W
end

end