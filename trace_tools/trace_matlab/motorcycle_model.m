function b = motorcycle_model(name)
% Prescribed kinematics in a horizontal heading frame. Positive yaw turns right.
dt = 1/200;
t = (0:dt:60)';
g = 9.80665;
step = @(start,len) smoothstep((t-start)/len);
pulse = @(a,b,len) step(a,len)-step(b,len);
speed = 17*step(3,6) - 17*step(53,6);
yaw = 0.42*pulse(12,21,2) - 0.48*pulse(30,40,2);
pitch = zeros(size(t));
grade = pitch;
switch char(name)
    case {'corner','dropout','stress'}
    case 'slalom'
        yaw = 0.36*sin(2*pi*(t-12)/6).*pulse(12,46,3);
    case 'braking'
        speed = speed - 14*pulse(14,32,3.5);
        yaw(:) = 0;
        pitch = deg2rad(-4*pulse(14,17,0.5));
    case 'wheelie'
        yaw(:) = 0;
        speed = speed + 10*pulse(13,25,3);
        pitch = deg2rad(17*pulse(13.4,15.2,0.8));
    case 'hill'
        grade = deg2rad(7*pulse(10,31,9));
        pitch = grade;
    otherwise
        error('TRACE:scenario','Choose corner, dropout, stress, slalom, braking, wheelie or hill.');
end
% Horizontal speed and grade give upward velocity on a climb.

af = gradient(speed,dt);
ar = speed.*yaw;
down = -g - gradient(speed.*tan(grade),dt);
roll = atan2(ar,-down);
heading = cumtrapz(t,yaw);
sr = sin(roll); cr = cos(roll); sp = sin(pitch); cp = cos(pitch);
% Rotate specific force and Euler rates into the tilted body frame.
W = sp.*af + cp.*down;
b.accel = [cp.*af-sp.*down, cr.*ar+sr.*W, -sr.*ar+cr.*W];
pitchRate = gradient(pitch,dt);
b.gyro = [gradient(roll,dt)-sp.*yaw, ...
    cr.*pitchRate+sr.*cp.*yaw, -sr.*pitchRate+cr.*cp.*yaw];
b.velocity = speed.*[cos(heading),sin(heading)];
b.time = t;
b.speed = speed;
b.roll = roll;
b.pitch = pitch;
b.heading = heading;
end

function y = smoothstep(x)
x = max(0,min(1,x));
y = x.^2.*(3-2*x);
end
