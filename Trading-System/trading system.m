clc; clear;

% Step1:input data, simulate IoT data
num_nodes = 5;
SOC = [0.85, 0.25, 0.60, 0.20, 0.75];       
generation = [50, 10, 30, 5, 40];           
load = [20, 40, 25, 30, 15];                
% Step 2:identify the role buyer / seller?????
roles = strings(1, num_nodes);
for i = 1:num_nodes
    if SOC(i) > 0.7
        roles(i) = "seller";
    elseif SOC(i) < 0.3
        roles(i) = "buyer";
    else
        roles(i) = "neutral";
    end
end
% Step 3:calculate
surplus = generation - load;
sellers = [];
buyers = [];
for i = 1:num_nodes
    if roles(i) == "seller" && surplus(i) > 0
        sellers = [sellers; i, surplus(i)];
    elseif roles(i) == "buyer" && surplus(i) < 0
        buyers = [buyers; i, -surplus(i)];
    end
end
% Step 4:greedy matching
transactions = [];
for b = 1:size(buyers,1)
    b_idx = buyers(b,1);
    b_demand = buyers(b,2);    
    for s = 1:size(sellers,1)
        s_idx = sellers(s,1);
        s_supply = sellers(s,2);       
        if s_supply <= 0
            continue;
        end        
        trade_amount = min(b_demand, s_supply);      
        transactions = [transactions;
            b_idx, s_idx, trade_amount];      
        b_demand = b_demand - trade_amount;
        sellers(s,2) = sellers(s,2) - trade_amount;       
        if b_demand <= 0
            break;
        end
    end
end
% Step 5:set the pricing automatically 
total_supply = sum(surplus(surplus > 0));
total_demand = sum(abs(surplus(surplus < 0)));
base_price = 1.0;
k = 0.01;
price = base_price + k * (total_demand - total_supply);
% Step 6:send the control command
control_commands = strings(1, num_nodes);
for i = 1:num_nodes
    if roles(i) == "seller"
        control_commands(i) = "Discharge";
    elseif roles(i) == "buyer"
        control_commands(i) = "Charge";
    else
        control_commands(i) = "Idle";
    end
end
% Step 7:output the results
disp("Roles:");
disp(roles);
disp("Transactions [Buyer Seller Power]:");
disp(transactions);
disp("Trading Price:");
disp(price);
disp("Control Commands:");
disp(control_commands);