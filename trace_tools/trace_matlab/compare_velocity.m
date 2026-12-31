function result = compare_velocity(name,show)
% Compare the standalone C filter with the untouched production GNSS regression.
if nargin < 1, name = 'braking'; end
if nargin < 2, show = true; end
if exist('trace_velocity_mex','file') ~= 3, build_mex(); end
p = sensor_settings();
[r,b,imu,gps] = run_simulation(name,p,false);
t = b.time;
ms = imu(:,1);
z = [wheel_model(name,p,b,ms) nan(size(ms))];
[ok,row] = ismember(gps(:,1),ms);
ok = ok & gps(:,5)==1;
z(row(ok),3) = hypot(gps(ok,3),gps(ok,4));
y = trace_velocity_mex([ms z]);
truth = gradient(b.speed,t);
base = r.forwardAcceleration;
% Compare on identical moving samples with a recent GNSS fix.
last = cummax(ms.*isfinite(z(:,3)));
base(last==0 | ms-last>300) = NaN;
mask = b.speed>3 & isfinite(base) & isfinite(y(:,2));
rmse = sqrt(mean(([base(mask) y(mask,2)]-truth(mask)).^2,1));
fprintf('%s | acceleration RMSE (m/s^2) GNSS %.3f, standalone %.3f | rejected %d\n', ...
    name,rmse,y(end,5));
result = table(t,b.speed,y(:,1),truth,base,y(:,2),y(:,3),logical(y(:,4)),y(:,5), ...
    'VariableNames',{'Time','Speed','EstimatedSpeed','Acceleration','GNSS','VelocityKF','Sources','Disagreement','Rejected'});
if show
    figure('Name',['TRACE | Velocity comparison | ' name]);
    tiledlayout(3,1);
    nexttile; plot(t,[b.speed y(:,1)]); ylabel('Speed (m/s)'); legend('Truth','VelocityKF');
    nexttile; plot(t,[truth base y(:,2)]); ylabel('Acceleration (m/s^2)');
    legend('Truth','GNSS regression','VelocityKF');
    nexttile; stairs(t,[y(:,3) y(:,4)]); legend('Source mask','Wheel disagreement');
    xlabel('Time (s)');
end
end
