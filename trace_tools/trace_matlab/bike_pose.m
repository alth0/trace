function matrix = bike_pose(roll,pitch)
% Display axes are forward, left, up. Keep the lowest tire on the grid.
h = 0.30*hypot(sin(pitch),cos(pitch)*cos(roll)) + 0.7*abs(sin(pitch));
matrix = makehgtform('translate',[0 0 h]) * ...
    makehgtform('yrotate',-pitch) * makehgtform('xrotate',roll);
end
