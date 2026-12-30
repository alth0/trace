%% TRACE Core | Run this script with F5. Edit these settings before running.
traceSettings = sensor_settings();
traceScenario = 'braking';
traceRate = 2;
traceTrials = 0; % Optional randomized trials for the initial scenario

%% Evaluate the same sensor settings on every ride, then open the dashboard.
traceNames = {'corner','braking','wheelie','hill','slalom','dropout','stress'};
traceRides = struct();
traceScores = zeros(numel(traceNames),6);
for traceIndex = 1:numel(traceNames)
    traceName = traceNames{traceIndex};
    [r,b,imu,gps] = run_simulation(traceName,traceSettings,false);
    traceRides.(traceName) = struct('r',r,'b',b,'imu',imu,'gps',gps);
    traceScores(traceIndex,:) = [r.rmse r.peak 100*r.coverage r.wheelieCount(end)];
end
traceSummary = array2table(traceScores,'RowNames',traceNames,'VariableNames',...
    {'RollRMSE','PitchRMSE','PeakRoll','PeakPitch','ValidPercent','Wheelies'});
disp(traceSummary)
traceTrialsTable = table();
if traceTrials > 0
    traceTrialsTable = monte_carlo(traceTrials,traceScenario,traceSettings.seed);
    summary(traceTrialsTable)
end
% Keep the initial ride in the workspace. Changing the viewer never changes it.
[r,b,imu,gps] = unpack_ride(traceRides.(traceScenario));
delete(findall(groot,'Type','figure','Tag','TraceDashboard'));
traceFigure = dashboard(traceNames,traceRides,traceScenario,traceRate);

function [r,b,imu,gps] = unpack_ride(ride)
r = ride.r; b = ride.b; imu = ride.imu; gps = ride.gps;
end

function fig = dashboard(names,rides,initial,initialRate)
bg = [0.047 0.075 0.095];
fg = [0.87 0.92 0.95];
colors = [0.2 0.92 0.78; 1 0.65 0.30];
rates = [0.25 0.5 1 2 4 8];
assert(ismember(initialRate,rates),'Choose 0.25, 0.5, 1, 2, 4 or 8 for traceRate.');
fig = figure('Name','TRACE Core  /  EKF ride laboratory','NumberTitle','off',...
    'Tag','TraceDashboard','Color',bg,'MenuBar','none','ToolBar','none',...
    'Units','normalized','Position',[0.07 0.08 0.86 0.82]);
picker = control('popupmenu',names,[.025 .935 .14 .045],@selectRide);
picker.Value = find(strcmp(names,initial));
play = control('pushbutton','Pause',[.18 .935 .09 .045],@toggle);
control('pushbutton','Restart',[.28 .935 .09 .045],@restart);
speed = control('popupmenu',compose('%gx',rates),[.38 .935 .08 .045],@setRate);
speed.Value = find(rates==initialRate);
camera = control('popupmenu',{'Perspective','Rear','Side'},[.47 .935 .13 .045],@setView);
control('pushbutton','Peak roll',[.62 .935 .11 .045],@(~,~) peak(1));
control('pushbutton','Peak pitch',[.74 .935 .11 .045],@(~,~) peak(2));
repeat = control('checkbox','Loop',[.87 .935 .10 .045],[]);
repeat.Value = 1;
stats = control('text','',[.02 .865 .96 .046],[]);
status = control('text','',[.02 .097 .96 .045],[]);
slider = control('slider','',[.05 .04 .90 .038],@seek);
slider.Min = 0; slider.Max = 60;
labels = {'Ground truth','TRACE EKF'};
scene = gobjects(2,1); bike = gobjects(2,1); caption = gobjects(2,1);
for j = 1:2
    scene(j) = axes(fig,'Position',[.025 .505-.35*(j-1) .38 .30]);
    bike(j) = bike_scene(scene(j),colors(j,:));
    caption(j) = title(scene(j),labels{j},'Color',colors(j,:),'FontSize',11);
end
graphs = gobjects(3,1); cursor = gobjects(3,1);
for j = 1:3
    graphs(j) = axes(fig,'Position',[.485 .667-.24*(j-1) .475 .173],...
        'Color',bg,'XColor',fg,'YColor',fg,'GridColor',fg,'GridAlpha',0.15);
end
modes = {'Initializing','Gyro only','Gravity','GNSS'};
r = []; b = []; k = 1; anchor = 0; started = tic;
ticker = timer('ExecutionMode','fixedSpacing','Period',0.033,...
    'TimerFcn',@tick,'Name','TRACE ride playback');
fig.DeleteFcn = @dispose;
selectRide();

    function h = control(style,str,pos,callback)
        h = uicontrol(fig,'Style',style,'String',str,'Units','normalized',...
            'Position',pos,'Callback',callback,'FontSize',10,'ForegroundColor',fg,...
            'BackgroundColor',[0.11 0.16 0.20]);
        if strcmp(style,'text'), h.BackgroundColor = bg; end
    end

    function selectRide(~,~)
        stop(ticker);
        ride = rides.(names{picker.Value});
        r = ride.r; b = ride.b;
        stats.String = sprintf(['Full ride   |   RMSE   roll %.3f / pitch %.3f deg' ...
            '     |     Peak   %.3f / %.3f deg     |     Valid %.1f%%     |     Wheelies %d'],...
            r.rmse,r.peak,100*r.coverage,r.wheelieCount(end));
        titles = {'Roll (deg)','Pitch (deg)','Error (deg)'};
        truth = rad2deg([b.roll b.pitch]);
        estimate = rad2deg([r.roll r.pitch]);
        for q = 1:3
            ax = graphs(q);
            cla(ax); hold(ax,'on'); grid(ax,'on');
            if q < 3
                plot(ax,r.time,truth(:,q),'Color',colors(1,:),'LineWidth',2);
                plot(ax,r.time,estimate(:,q),'--','Color',colors(2,:),'LineWidth',1.4);
            else
                plot(ax,r.time,r.errorDeg(:,1),'Color',[.45 .72 1]);
                plot(ax,r.time,r.errorDeg(:,2),'Color',[1 .46 .60]);
                legend(ax,{'Roll','Pitch'},'TextColor',fg,'Color',bg,...
                    'Location','northeast','AutoUpdate','off','Orientation','horizontal');
                xlabel(ax,'Time (s)');
            end
            ylabel(ax,titles{q});
            xlim(ax,[0 r.time(end)]);
            ylim(ax,'padded');
            cursor(q) = xline(ax,0,'Color',fg,'HandleVisibility','off');
        end
        slider.Max = r.time(end);
        slider.SliderStep = [1 100]/(numel(r.time)-1);
        restart();
    end

    function setView(~,~)
        views = [-43 16; -90 5; 0 4];
        for q = 1:2, view(scene(q),views(camera.Value,:)); end
    end

    function restart(~,~)
        stop(ticker);
        render(1);
        resumePlay();
    end

    function resumePlay()
        anchor = r.time(k); started = tic;
        play.String = 'Pause';
        start(ticker);
    end

    function pausePlay()
        stop(ticker);
        play.String = 'Play';
    end

    function toggle(~,~)
        if strcmp(ticker.Running,'on')
            pausePlay();
        elseif k == numel(r.time)
            restart();
        else
            resumePlay();
        end
    end

    function setRate(~,~)
        anchor = r.time(k); started = tic;
    end

    function seek(~,~)
        pausePlay();
        [~,idx] = min(abs(r.time-slider.Value));
        render(idx);
    end

    function peak(axisIndex)
        pausePlay();
        [value,idx] = max(abs(r.errorDeg(:,axisIndex)),[],'omitnan');
        if isfinite(value), render(idx); end
    end

    function tick(~,~)
        if ~isgraphics(fig), return; end
        elapsed = anchor + toc(started)*rates(speed.Value);
        if elapsed >= r.time(end)
            if ~repeat.Value
                pausePlay();
                render(numel(r.time));
                return
            end
            elapsed = mod(elapsed,r.time(end));
            anchor = elapsed; started = tic;
        end
        [~,idx] = min(abs(r.time-elapsed));
        render(idx);
    end

    function render(idx)
        k = idx;
        slider.Value = r.time(k);
        for q = 1:3, cursor(q).Value = r.time(k); end
        angles = [b.roll(k) b.pitch(k); r.roll(k) r.pitch(k)];
        for q = 1:2
            if q == 2 && ~r.valid(k)
                bike(q).Visible = 'off';
                caption(q).String = 'TRACE EKF   |   Initializing';
                continue
            end
            bike(q).Visible = 'on';
            bike(q).Matrix = bike_pose(angles(q,1),angles(q,2));
            caption(q).String = sprintf('%s   |   Roll %+.2f   Pitch %+.2f deg',...
                labels{q},rad2deg(angles(q,:)));
        end
        flags = modes{1+r.aiding(k)};
        if r.dynamicHold(k), flags = [flags '  /  Hold']; end
        if r.wheelieActive(k), flags = [flags '  /  Wheelie']; end
        status.String = sprintf('%.2f s    |    %.1f km/h    |    %s    |    Roll error %+.3f deg    |    Pitch error %+.3f deg',...
            r.time(k),3.6*b.speed(k),flags,r.errorDeg(k,:));
    end

    function dispose(~,~)
        stop(ticker);
        delete(ticker);
    end
end

