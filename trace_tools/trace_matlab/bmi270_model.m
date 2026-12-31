function imu = bmi270_model(b,p,stream,stress)
n = numel(b.time);
validateattributes(p.jitterMs,{'numeric'},{'scalar','integer','>=',0,'<=',2});
ms = round(b.time*1000);
ms(2:end) = ms(2:end) + round(p.jitterMs*(2*rand(stream,n-1,1)-1));
R = mount_rotation(p.mountError);
a = b.accel*R.' + p.accelSigma*randn(stream,n,3);
drift = cumsum(p.walk*sqrt(b.time(2)-b.time(1))*randn(stream,n,3),1);
w = b.gyro*R.' + p.bias + drift + p.gyroSigma*randn(stream,n,3);
% Sample an engine harmonic at IMU rate, including aliasing.
phase = 2*pi*cumtrapz(b.time,21+3.5*b.speed);
% Leave the first second quiet for stationary bias initialization.
amplitude = p.vibration*max(0,min(1,b.time-1));
a = a + (amplitude.*sin(phase))*[0.3 0.1 1];
if stress
    bump = b.time >= 18 & b.time < 18.02;
    a(bump,3) = a(bump,3) - 12;
    w(:,1) = w(:,1) + 0.0005*max(0,b.time-3);
end
quantize = @(x,scale) max(-32768,min(32767,round(x/scale)))*scale;
imu = [ms,quantize(a,8*9.80665/32768),quantize(w,deg2rad(500)/32768)];
end
