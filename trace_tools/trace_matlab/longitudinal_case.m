function [b,imu,gps,wheels] = longitudinal_case(name,p)
% Keep the seven original trajectories. Synthetic probes use horizontal
% speed, road slope and independent chassis pitch, all in SI units.
g = 9.80665;
if ismember(string(name),["shifts","descent","touchdown","steps","quiet"])
    t = (0:.005:60)';
    rise = @(a,h) min(1,max(0,(t-a)/h));
    step = @(a,h) (3-2*rise(a,h)).*rise(a,h).^2;
    pulse = @(a,b,h) step(a,h)-step(b,h);
    slope = zeros(size(t));
    pitch = slope; heave = slope;
    switch name
        case 'shifts'
            % Two torque cuts, closed-throttle run-down and hard stop.
            a = 4.8*pulse(4,10,.2)-5.8*pulse(6,6.16,.045)-5.8*pulse(8,8.16,.045) ...
                -1.6*pulse(12,17,.4)-7.2*pulse(19,21.5,.25);
            speed = cumtrapz(t,a);
            pitch = deg2rad(3*pulse(4,10,.4)-1.4*pulse(6,6.16,.1)-1.4*pulse(8,8.16,.1) ...
                -1*pulse(12,17,.4)-4*pulse(19,21.5,.35));
        case 'descent'
            speed = 23*step(3,8)-16*pulse(20,33,4);
            slope = deg2rad(-7*pulse(11,39,7));
            pitch = slope + deg2rad(-4*pulse(20,23.5,.5)+2*pulse(33,36.5,.5));
        case 'touchdown'
            speed = 16*step(3,6)+9*step(13,3);
            pitch = deg2rad(18*pulse(13.4,15.2,.65)-2*pulse(15.85,16.05,.17));
            % A short upward shock and a softer rebound (zero net impulse).
            heave = 9*pulse(15.80,15.84,.02)-3*pulse(15.85,15.97,.04);
        case 'steps'
            % 50% points of each 200 ms acceleration ramp are known.
            a = 3*pulse(3,7,.2)+5*pulse(12,14,.2)-6*pulse(20,22,.2);
            speed = cumtrapz(t,a);
            pitch = deg2rad(3*pulse(12,14,.33)-4*pulse(20,22,.33));
        case 'quiet'
            speed = zeros(size(t));
    end
    af = gradient(speed,.005);
    down = -g-gradient(speed.*tan(slope),.005)-heave;
    z = zeros(size(t));
    b = struct('time',t,'speed',speed,'roll',z,'pitch',pitch,'heading',z, ...
        'velocity',[speed z], 'accel',[cos(pitch).*af-sin(pitch).*down, z, ...
        sin(pitch).*af+cos(pitch).*down], 'gyro',[z gradient(pitch,.005) z]);
elseif ismember(string(name),["blindBrake","slipBrake","slowSlip"])
    b = motorcycle_model('braking');
else
    b = motorcycle_model(name);
end
stream = RandStream('mt19937ar','Seed',p.seed);
imu = bmi270_model(b,p,stream,strcmp(name,'stress'));
gps = gnss_model(b,p,stream,name);
if strcmp(name,'blindBrake')
    gps(gps(:,2)>=12500 & gps(:,2)<19000,:) = [];
end
% Wheel clocks are independent of IMU timestamp jitter.
wheels = wheel_model(name,p,b,round(1000*b.time));
if strcmp(name,'slipBrake')
    % Brief 8% rear wheel underspeed under braking, returning to road speed.
    t=b.time;
    dip=max(0,min(1,min((t-14.65)/.25,(15.65-t)/.25)));
    wheels(:,2)=wheels(:,2).*(1-.08*dip);
end
if strcmp(name,'slowSlip')
    % A gradual 4% rear-speed deficit can pass an acceleration outlier test.
    t=b.time;
    dip=max(0,min(1,min((t-14)/1.2,(17.5-t)/1.2)));
    wheels(:,2)=wheels(:,2).*(1-.04*dip);
end
if isfield(p,'rearDelayMs')
    % Keep 20 Hz sampling, vary the constant transport delay per ride.
    shift=(p.rearDelayMs-15)/5;
    idx=find(isfinite(wheels(:,2)));
    src=wheels(:,2);
    wheels(:,2)=NaN;
    wheels(idx+shift,2)=src(idx);
end
if strcmp(name,'touchdown')
    lift = b.time>13.7 & b.time<15.85;
    wheels(lift,1) = .8*wheels(lift,1);
end
end
