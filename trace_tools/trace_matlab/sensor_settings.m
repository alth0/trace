function p = sensor_settings()
% Illustrative values, not measurements from a particular board.
p.accelSigma = 0.08;           % m/s^2
p.gyroSigma = 0.0015;          % rad/s
p.bias = [0.010 -0.005 0];    % rad/s
p.walk = 0.00005;              % rad/s per sqrt(s)
p.vibration = 0.12;           % m/s^2 peak
p.mountError = [0 0 0];       % residual roll, pitch, yaw in degrees
p.jitterMs = 0;               % integer timestamp variation, 0 to 2
p.gpsSigma = 0.03;             % m/s
p.latencyMs = 80;
p.seed = 42;
end
