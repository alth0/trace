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
    hold(ax,'on');
    axis(ax,'equal');
    axis(ax,[-1.2 1.2 -1.2 1.2 -0.5 1.7]);
    axis(ax,'off');
    view(ax,-65,15);
    for d = -1:0.25:1
        plot3(ax,[-1 1],[d d],[0 0],'Color',[0.16 0.23 0.27]);
        plot3(ax,[d d],[-1 1],[0 0],'Color',[0.16 0.23 0.27]);
    end
    group(j) = hgtransform('Parent',ax); %#ok<AGROW>
    draw_bike(group(j),colors(j,:));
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
        % Display axes are forward, left, up. Keep the lowest tire on the grid.
        h = 0.30*hypot(sin(pitch),cos(pitch)*cos(roll)) + 0.7*abs(sin(pitch));
        group(j).Matrix = makehgtform('translate',[0 0 h]) * ...
            makehgtform('yrotate',-pitch) * makehgtform('xrotate',roll);
        caption(j).String = sprintf('%s | %.1f s\nRoll %+.1f deg   Pitch %+.1f deg',...
            labels{j},r.time(k),rad2deg(roll),rad2deg(pitch));
    end
    drawnow
    if k == numel(r.time), break; end
    pause(0.02);
    k = min(numel(r.time),1+floor(100*rate*toc(clockStart)));
end
end

function draw_bike(parent,color)
a = linspace(0,2*pi,64);
for x = [-0.7 0.7]
    line(x+0.30*cos(a),zeros(size(a)),0.30*sin(a),'Parent',parent,...
        'LineWidth',5,'Color',[0.52 0.59 0.65]);
    for t = (0:4)*2*pi/5
        line([x x+0.28*cos(t)],[0 0],[0 0.28*sin(t)],'Parent',parent,...
            'Color',[0.35 0.4 0.45]);
    end
end
frame = [-0.7 0; -0.1 0; 0.43 0.52; -0.32 0.43; -0.1 0; ...
    -0.7 0; -0.32 0.43; -0.77 0.55; NaN NaN; 0.7 0; 0.38 0.64];
line(frame(:,1),zeros(size(frame,1),1),frame(:,2),'Parent',parent,...
    'Color',color,'LineWidth',3);
line([0.38 0.38],[-0.36 0.36],[0.64 0.64],'Parent',parent,...
    'Color',color,'LineWidth',4);
end
