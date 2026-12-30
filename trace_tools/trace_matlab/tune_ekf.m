function scores = tune_ekf(candidates)
% Rebuild once per candidate. Compare on matched inputs, then restore stock.
if nargin < 1
    candidates = [1200 20 40000; 800 20 40000; 1600 20 40000; 1200 20 60000];
end
validateattributes(candidates,{'numeric'},{'2d','ncols',3,'integer','positive','nonempty'});
restore = onCleanup(@() build_mex()); %#ok<NASGU>
loss = zeros(size(candidates,1),2);
sets = {{'corner','braking','dropout'},{'slalom','hill','stress','wheelie'}};
for row = 1:size(candidates,1)
    build_mex(struct('CONFIG_MT07_EKF_Q_ANGLE_MICRO',candidates(row,1),...
        'CONFIG_MT07_EKF_Q_BIAS_MICRO',candidates(row,2),...
        'CONFIG_MT07_EKF_R_GPS_TEN_THOUSANDTHS',candidates(row,3)));
    for group = 1:2
        p = sensor_settings();
        p.seed = 41+group;
        for scenario = sets{group}
            r = run_simulation(scenario{1},p,false);
            if r.coverage < 0.98
                loss(row,group) = Inf;
            else
                loss(row,group) = loss(row,group) + sum(r.rmse) + 0.1*max(r.peak);
            end
        end
        loss(row,group) = loss(row,group)/numel(sets{group});
    end
end
scores = array2table([candidates loss],'VariableNames',...
    {'AngleMicro','BiasMicro','GpsTenThousandths','TrainLoss','HoldoutLoss'});
scores = sortrows(scores,'TrainLoss');
end
