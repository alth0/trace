function [r,b,imu,gps] = run_simulation(name,p,show)
% Run one independent ride. All outputs are in SI except timestamps in ms.
if nargin < 1, name = 'corner'; end
if nargin < 2 || isempty(p), p = sensor_settings(); end
if nargin < 3, show = true; end
stream = RandStream('mt19937ar','Seed',p.seed);
b = motorcycle_model(name);
imu = bmi270_model(b,p,stream,strcmp(name,'stress'));
gps = gnss_model(b,p,stream,name);
r = run_ekf(imu,gps);
r.errorDeg = rad2deg([r.roll-b.roll,r.pitch-b.pitch]);
r.errorDeg = mod(r.errorDeg+180,360)-180;
good = r.errorDeg(r.valid,:);
r.coverage = mean(r.valid);
if isempty(good)
    r.rmse = [NaN NaN];
    r.peak = [NaN NaN];
else
    r.rmse = sqrt(mean(good.^2,1));
    r.peak = max(abs(good),[],1);
end
if show
    fprintf('%s | valid %.1f%% | RMSE roll %.3f, pitch %.3f deg | peak %.3f, %.3f deg\n',...
        name,100*r.coverage,r.rmse,r.peak);
    plot_results(r,b,name);
end
end
