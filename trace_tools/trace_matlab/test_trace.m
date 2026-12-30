function test_trace()
build_mex();
p = sensor_settings();
for name = {'corner','dropout','stress','slalom','braking','wheelie','hill'}
    [r,b,imu,gps] = run_simulation(name{1},p,false);
    assert(r.coverage > 0.95 && all(isfinite(r.rmse)));
    assert(~r.valid(1) && r.valid(101) && any(r.aiding == 3));
    assert(isequaln(r,run_simulation(name{1},p,false)));
    assert(all(size(r.covariance) == [4 4 numel(b.time)]));
    if strcmp(name{1},'dropout')
        assert(~any(r.aiding(r.time>16 & r.time<26)==3));
        assert(any(r.aiding(r.time>27)==3));
    elseif strcmp(name{1},'corner')
        assert(max(abs(b.accel(:,2))) < 1e-10);
        assert(max(r.roll) > 0.35 && min(r.roll) < -0.35);
        assert(r.wheelieCount(end)==0);
    elseif strcmp(name{1},'wheelie')
        assert(r.wheelieCount(end)==1);
    end
end
% A constant body-Z offset must not create a turn during straight braking.
[reference,~,straight,fix] = run_simulation('braking',p,false);
straight(:,7) = straight(:,7) + 0.03;
shifted = run_ekf(straight,fix);
assert(isequal(reference.valid,shifted.valid));
assert(max(abs(reference.roll(reference.valid)-shifted.roll(shifted.valid))) < 1e-4);
r = run_ekf(imu,zeros(0,5));
assert(~any(r.aiding==3));
imu(2,1) = imu(1,1);
try
    run_ekf(imu,gps);
    error('TRACE:test','Duplicate timestamp accepted.');
catch err
    assert(strcmp(err.identifier,'TRACE:time'));
end
disp('TRACE MATLAB checks passed.');
end
