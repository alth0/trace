function animate_ride(r,b,rate)
% Compare attitude in a heading-following view. No yaw estimate is implied.
if nargin < 3, rate = 2; end
validateattributes(rate,{'numeric'},{'scalar','finite','positive'});
fig = figure('Name','TRACE | Attitude comparison','Color',[0.05 0.08 0.1]);
layout = tiledlayout(fig,1,2,'TileSpacing','compact');
labels = {'Ground truth','TRACE EKF'};
colors = [0.2 0.92 0.78; 1 0.65 0.3];
for j = 1:2
    ax = nexttile(layout);
    group(j) = bike_scene(ax,colors(j,:)); %#ok<AGROW>
    caption(j) = title(ax,labels{j},'Color',colors(j,:)); %#ok<AGROW>
end
clockStart = tic;
k = 1;
while isgraphics(fig)
    for j = 1:2
        if j == 2 && ~r.valid(k)
            group(j).Visible = 'off';
            caption(j).String = 'TRACE EKF | waiting for initialization';
            continue
        end
        if j == 1
            roll = b.roll(k); pitch = b.pitch(k);
        else
            roll = r.roll(k); pitch = r.pitch(k);
        end
        group(j).Visible = 'on';
        group(j).Matrix = bike_pose(roll,pitch);
        caption(j).String = sprintf('%s | %.1f s\nRoll %+.1f deg   Pitch %+.1f deg',...
            labels{j},r.time(k),rad2deg(roll),rad2deg(pitch));
    end
    drawnow
    if k == numel(r.time), break; end
    pause(0.02);
    k = min(numel(r.time),1+floor(rate*toc(clockStart)/(b.time(2)-b.time(1))));
end
end
