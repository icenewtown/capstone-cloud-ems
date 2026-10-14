function controlCommands = controlGenerator(trades, price)

% controlGenerator
% Generate control commands based on matching results.
%
% Each trade creates:
% - seller discharge command
% - buyer charge command
% - transfer energy
% - transfer direction
% - trading price

SellerID = [];
BuyerID = [];
SellerCommand = strings(0, 1);
BuyerCommand = strings(0, 1);
TransferEnergy_Wh = [];
TransferDirection = strings(0, 1);
TradingPrice = [];

if isempty(trades)
    controlCommands = table(SellerID, BuyerID, SellerCommand, BuyerCommand, ...
        TransferEnergy_Wh, TransferDirection, TradingPrice);
    return;
end

for i = 1:height(trades)
    SellerID(end + 1, 1) = trades.SellerID(i);
    BuyerID(end + 1, 1) = trades.BuyerID(i);

    SellerCommand(end + 1, 1) = "Discharge";
    BuyerCommand(end + 1, 1) = "Charge";

    TransferEnergy_Wh(end + 1, 1) = trades.TransferEnergy_Wh(i);

    TransferDirection(end + 1, 1) = ...
        "Node " + string(trades.SellerID(i)) + " -> Node " + string(trades.BuyerID(i));

    TradingPrice(end + 1, 1) = price;
end

controlCommands = table(SellerID, BuyerID, SellerCommand, BuyerCommand, ...
    TransferEnergy_Wh, TransferDirection, TradingPrice);

end