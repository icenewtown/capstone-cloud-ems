function [tradingAllowed, dcBusStatus] = dcBusProtection(nodes, config)

vbusValues = [nodes.Vbus];

if any(vbusValues < config.VbusThreshold)
    tradingAllowed = false;
    dcBusStatus = "Suspended";
else
    tradingAllowed = true;
    dcBusStatus = "Normal";
end

end