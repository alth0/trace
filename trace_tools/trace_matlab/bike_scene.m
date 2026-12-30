function group = bike_scene(ax,color)
% A schematic motorcycle with 1.4 m wheelbase in forward-left-up axes.
hold(ax,'on');
axis(ax,'equal');
axis(ax,[-1.1 1.1 -0.95 0.95 -0.32 1.55]);
axis(ax,'off');
view(ax,-43,16);
for d = -1:0.25:1
    plot3(ax,[-1 1],[d d],[0 0],'Color',[0.16 0.23 0.27]);
    plot3(ax,[d d],[-1 1],[0 0],'Color',[0.16 0.23 0.27]);
end
group = hgtransform('Parent',ax);
steel = [0.48 0.57 0.65];
dark = [0.19 0.25 0.31];
[a,b] = meshgrid(linspace(0,2*pi,48),linspace(0,2*pi,16));
for x = [-0.7 0.7]
    width = 0.075 - 0.015*sign(x);
    radius = 0.24+0.06*cos(b);
    shade = 0.15+0.07*cos(b)+0.04*sin(a);
    surface(x+radius.*cos(a),width*sin(b),radius.*sin(a),...
        cat(3,shade,shade+0.025,shade+0.055),'Parent',group,'EdgeColor','none');
    for side = [-1 1]
        t = a(1,:);
        line(x+0.19*cos(t),side*0.04*ones(size(t)),0.19*sin(t),...
            'Parent',group,'Color',steel,'LineWidth',1.5);
        for angle = (0:4)*2*pi/5
            line([x x+0.19*cos(angle)],side*[0.04 0.04],[0 0.19*sin(angle)],...
                'Parent',group,'Color',steel);
        end
        line([-0.7 0 0.4 -0.4 -0.7],side*[.11 .15 .1 .13 .11],[0 .05 .5 .4 0],...
            'Parent',group,'Color',color,'LineWidth',3);
        line([.7 .38],side*[.09 .09],[0 .64],'Parent',group,'Color',steel,'LineWidth',3);
    end
end
% Cross sections [forward, half-width, lower edge, upper edge].
body(group,[-.27 .12 -.06 .25; .12 .19 -.08 .34; .27 .12 .06 .33],dark);
body(group,[-.73 .11 .46 .52; -.32 .17 .36 .47; -.08 .13 .34 .43],steel);
body(group,[-.16 .13 .29 .43; .1 .23 .27 .61; .32 .18 .35 .59; .4 .1 .42 .5],color);
body(group,[-.78 .10 .43 .48; -.70 .13 .43 .5],[1 .24 .21]);
body(group,[.43 .10 .34 .53; .53 .07 .38 .47],[.85 .94 1]);
line([.36 .39 .39 .36],[-.37 -.13 .13 .37],[.66 .6 .6 .66],...
    'Parent',group,'Color',color,'LineWidth',4);
end

function body(parent,sections,color)
x = sections(:,1); w = sections(:,2); lo = sections(:,3); hi = sections(:,4);
vertices = [x -w lo; x w lo; x w hi; x -w hi];
n = numel(x);
faces = [1:n:4*n; n:n:4*n];
for j = 1:n-1
    ring = j+(0:3)*n;
    next = ring([2 3 4 1]);
    faces = [faces; ring' next' next'+1 ring'+1]; %#ok<AGROW>
end
shade = [0.85; 0.8; repmat([0.6; 0.83; 1; 0.78],n-1,1)];
patch('Parent',parent,'Vertices',vertices,'Faces',faces,'FaceColor','flat',...
    'FaceVertexCData',shade*color,'EdgeColor','none');
end
