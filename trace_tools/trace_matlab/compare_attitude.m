function scores = compare_attitude(seeds)
% Paired runs of the two firmware builds. All inputs share the same timeline.
if nargin < 1, seeds = 42; end
if exist('trace_fused_mex','file') ~= 3, build_mex(); end
names = {'corner','braking','wheelie','hill','stress','slalom','dropout','CAN only','GNSS only','no velocity'};
scores = table();
for i = 1:numel(names)
    name = names{i};
    scenario = name;
    if i > 7, scenario = 'corner'; end
    stats = zeros(numel(seeds),10);
    for j = 1:numel(seeds)
        p = sensor_settings();
        p.seed = seeds(j);
        [~,b,imu,gps] = run_simulation(scenario,p,false);
        wheels = wheel_model(scenario,p,b,imu(:,1));
        if i==8 || i==10, gps = zeros(0,5); end
        if i>=9, wheels(:) = NaN; end
        a = trace_ekf_mex(imu,gps);
        f = trace_fused_mex(imu,gps,wheels);
        good = a(:,5)>0 & f(:,5)>0;
        assert(any(good) && all(isfinite(f(good,1:2)),'all'));
        if i==8, assert(any(f(:,5)==3)); end
        if i==10, assert(~any(f(:,5)==3)); end
        truth = [b.roll b.pitch];
        err = rad2deg([a(good,1:2)-truth(good,:) f(good,1:2)-truth(good,:)]);
        err = mod(err+180,360)-180;
        stats(j,:) = [sqrt(mean(err.^2)) max(abs(err)) mean(a(:,5)>0) mean(f(:,5)>0)];
    end
    scores = [scores; array2table(mean(stats,1),'RowNames',{name}, ...
        'VariableNames',{'Roll','Pitch','FusedRoll','FusedPitch','PeakRoll','PeakPitch', ...
        'FusedPeakRoll','FusedPeakPitch','Coverage','FusedCoverage'})]; %#ok<AGROW>
end
end
