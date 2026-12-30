function r = run_ekf(imu,gps)
% IMU [ms ax ay az p q r], GPS [receive_ms epoch_ms north east valid].
if exist('trace_ekf_mex','file') ~= 3, build_mex(); end
y = trace_ekf_mex(imu,gps);
r.time = imu(:,1)/1000;
r.roll = y(:,1); r.pitch = y(:,2); % radians
r.bias = y(:,3:4); % rad/s
r.aiding = y(:,5);
r.valid = r.aiding ~= 0;
r.wheelieActive = logical(y(:,6));
r.wheelieCount = y(:,7);
r.baselineDeg = y(:,8);
r.forwardAcceleration = y(:,9);
r.dynamicHold = logical(y(:,10));
r.recoveryMs = y(:,11:12);
r.longitudinalResidual = y(:,13);
r.gpsValid = logical(y(:,14));
r.covariance = reshape(y(:,15:30).',4,4,[]);
end
