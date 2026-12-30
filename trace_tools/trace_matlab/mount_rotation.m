function R = mount_rotation(degrees)
% Sensor to FRD, Rz(yaw) Ry(pitch) Rx(roll), as in lean_mount_rotation.
validateattributes(degrees,{'numeric'},{'real','finite','numel',3});
s = sind(degrees); c = cosd(degrees);
R = [c(3) -s(3) 0; s(3) c(3) 0; 0 0 1] * ...
    [c(2) 0 s(2); 0 1 0; -s(2) 0 c(2)] * ...
    [1 0 0; 0 c(1) -s(1); 0 s(1) c(1)];
end
