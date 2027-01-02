function [scores,events] = evaluate_longitudinal(n,show)
% Compare longitudinal acceleration signals on matched synthetic rides.
% n random trials per scenario, plus one nominal run. No production edits.
if nargin < 1, n=100; end
if nargin < 2, show=true; end
validateattributes(n,{'numeric'},{'integer','scalar','nonnegative'});
here=fileparts(mfilename('fullpath'));
out=fullfile(here,'build','acceleration');
if ~isfolder(out), mkdir(out); end
root=fileparts(fileparts(here));
core=fullfile(root,'trace_core','main');
cfg=fullfile(root,'trace_tools','sim_tools','host');
flags={'-R2018a',['-I' cfg],['-I' core], ...
    ['-I' fullfile(root,'components','bmi270_imu','include')], ...
    ['-I' fullfile(root,'components','ble_telemetry','include')], ...
    fullfile(core,'lean_ekf.c'),'-outdir',out};
clear longitudinal_probe longitudinal_reference
mex(flags{:},fullfile(here,'longitudinal_probe.c'),'-output','longitudinal_probe');
mex(flags{:},fullfile(here,'trace_ekf_mex.c'),'-output','longitudinal_reference');
prior=path;
cleanup=onCleanup(@() path(prior));
addpath(out); rehash
cases=["braking","corner","slalom","hill","wheelie","dropout","stress", ...
       "shifts","descent","touchdown","steps","quiet","blindBrake","slipBrake","slowSlip"];
methods=["A_wheel","B_grade","C_raw","C_25ms","D_gnss","E_blend","F_xyz25","C_10ms","E_10ms"];
g=9.80665;
k=numel(methods);
data=nan((n+1)*numel(cases)*k,17);
timing=nan((n+1)*k,2);
rngParams=RandStream('mt19937ar','Seed',1042);
plots=struct();
still=nan(n+1,9);
profiling=nan(n+1,4);
for trial=0:n
    p=sensor_settings();
    phase=25;
    if trial>0
        p.seed=1042+trial;
        p.bias=.01*randn(rngParams,1,3);
        p.gpsSigma=.02+.13*rand(rngParams);
        p.vibration=.1+1.4*rand(rngParams);
        p.latencyMs=round(50+150*rand(rngParams));
        p.jitterMs=1;
        p.rearDelayMs=5*randi(rngParams,[1 7]);
        phase=5*randi(rngParams,[0 9]);
    end
    if trial==0, p.rearDelayMs=15; end
    profiling(trial+1,:)=[p.gpsSigma p.latencyMs phase p.rearDelayMs];
    for sc=1:numel(cases)
        name=char(cases(sc));
        [b,imu,gps,w]=longitudinal_case(name,p);
        t=b.time;
        truth=gradient(b.speed,.005);
        y=longitudinal_probe(imu,gps);
        if trial==0
            ref=longitudinal_reference(imu,gps);
            assert(isequaln(y(:,1:2),ref(:,1:2)),'C EKF parity failed');
            good=isfinite(y(:,4));
            assert(isequal(y(good,4),ref(good,9)),'GNSS parity failed');
            % Algebra check with perfect orientation, including vertical force.
            h=b.accel(:,1).*cos(b.pitch)+sin(b.pitch).*(b.accel(:,2).*sin(b.roll)+b.accel(:,3).*cos(b.roll));
            assert(max(abs(h-truth))<1e-8);
        end
        a=wheelDecel(w(:,2),phase);
        c=lowpass(y(:,5),.025);
        e=blendWheel(y(:,5),w(:,2),c);
        f=lowpass(y(:,6),.025);
        fast=lowpass(y(:,5),.01);
        v=[a,y(:,3),y(:,5),c,y(:,4),e,f,fast,blendWheel(y(:,5),w(:,2),fast)];
        if strcmp(name,'quiet')
            % Replay a paired stationary control with identical noise and zero harmonic.
            ref=longitudinal_reference(imu,gps);
            short=t>=2 & t<=5;
            long=t>=2;
            noVibe=p;
            noVibe.vibration=0;
            [~,stillImu,stillGps]=longitudinal_case('quiet',noVibe);
            ctrl=longitudinal_reference(stillImu,stillGps);
            ctrlC=lowpass((stillImu(:,2)-g*sin(ctrl(:,2)))./cos(ctrl(:,2)),.025);
            still(trial+1,:)=[p.seed p.vibration rmsError(c(short)/g) rmsError(c(long)/g) ...
                rmsError(ctrlC(long)/g) 100*mean(ref(long,5)==2) 100*mean(ctrl(long,5)==2) ...
                rad2deg(rmsError(ref(long,2))) rad2deg(rmsError(ctrl(long,2)))];
        end
        id=(trial*numel(cases)+sc-1)*k+(1:k);
        % A is intrinsically one-sided. Signed error is undefined for A.
        active=t>=2;
        braking=active & truth<-.5;
        accel=active & truth>.5;
        common=active & all(isfinite(v),2);
        err=(v-truth)/g;
        signed=err; signed(:,1)=NaN;
        % Brake-only display error also penalizes spurious decel on throttle.
        brakeErr=(min(v,0,'includemissing')-min(truth,0))/g;
        [focus,titleText]=focusWindow(name,t);
        focus=focus & active;
        data(id,:)=reshape([100*mean(isfinite(v(active,:))), ...
            rmsError(signed(active,:)), rmsError(err(braking,:)), ...
            rmsError(signed(accel,:)), rmsError(brakeErr(active,:)), ...
            max(abs(signed(active,:)),[],1,'omitnan'), ...
            rmsError(signed(common,:)), rmsError(err(common & braking,:)), ...
            100*mean(isfinite(v(focus,:))),rmsError(signed(focus,:)), ...
            max(abs(err(focus,:)),[],1,'omitnan'), ...
            rmsError(brakeErr(focus,:)), 100*mean(common(active))*ones(1,k), ...
            std(err(focus,:),0,1,'omitnan'),mean(err(focus,:),1,'omitnan'), ...
            rmsError(err(focus,:)), rmsError(err(t>=12.5 & t<=16.9 & strcmp(name,'shifts'),:))],k,[]);
        if strcmp(name,'steps')
            for j=1:k
                timing(trial*k+j,1)=crossing(t,v(:,j),12.1,2.5);
                timing(trial*k+j,2)=crossing(t,-v(:,j),20.1,3);
            end
        end
        if trial==0
            plots.(name)=struct('t',t,'truth',truth/g,'signals',v/g,'focus',focus,'label',titleText);
        end
    end
end
scores=array2table(data,'VariableNames',{'CoveragePct','SignedRMSE','BrakingRMSE', ...
    'AccelRMSE','BrakeDisplayRMSE','PeakSigned','MatchedRMSE','MatchedBraking', ...
    'FocusCoverage','FocusSigned','FocusPeak','FocusBrakeDisplay','CommonPct','FocusStd','FocusBias','FocusRMSE','RunDownWindow'});
scores=addvars(scores,repelem((0:n)',k*numel(cases)),repmat(repelem(cases',k),n+1,1), ...
    repmat(methods',(n+1)*numel(cases),1),'Before',1,'NewVariableNames',{'Trial','Scenario','Method'});
events=table(repelem((0:n)',k),repmat(methods',n+1,1),timing(:,1),timing(:,2), ...
    'VariableNames',{'Trial','Method','AccelMs','BrakeMs'});
params=array2table([still profiling],'VariableNames',{'Seed','Vibration','Idle3s','IdleLong','IdleControl', ...
    'GravityPct','GravityControlPct','PitchRMS','PitchControlRMS','GpsSigma','LatencyMs','PhaseMs','RearDelayMs'});
writetable(params,fullfile(out,'stationary.csv'));
writetable(scores,fullfile(out,'scores.csv'));
if n>0
    summary=groupsummary(scores(scores.Trial>0,:),{'Scenario','Method'}, ...
        @(x) median(x,'omitnan'),{'CoveragePct','FocusCoverage','FocusSigned', ...
        'FocusBrakeDisplay','FocusPeak','MatchedRMSE','MatchedBraking','RunDownWindow'});
    summary.Properties.VariableNames(4:end)={'CoveragePct','FocusCoveragePct','Signed_g', ...
        'BrakeDisplay_g','Peak_g','MatchedSigned_g','MatchedBraking_g','EngineBraking_g'};
    writetable(summary,fullfile(out,'summary.csv'));
end
writetable(events,fullfile(out,'timing.csv'));
save(fullfile(out,'nominal.mat'),'plots','methods');
fprintf('C parity verified on %d nominal rides. %d randomized rides. Errors in g.\n',numel(cases),n*numel(cases));
disp(events(events.Trial==0,:))
if show
    showResults(plots,out);
end
end

function showResults(plots,out)
fig=figure('Name','TRACE longitudinal evaluation','Color','white','Position',[60 60 1240 840]);
layout=tiledlayout(fig,3,2,'TileSpacing','compact','Padding','compact');
title(layout,'TRACE  /  Longitudinal acceleration     ·     Nominal simulation','FontSize',16,'Color',[.08 .16 .21]);
palette=[.08 .16 .21; .76 .42 .03; .29 .55 .28; .06 .39 .82; .68 .27 .58; .00 .58 .55];
for name=["steps","braking","shifts","descent","wheelie","slipBrake"]
    r=plots.(name);
    ax=nexttile(layout);
    h=plot(ax,r.t,[r.truth,r.signals(:,[1 2 4 5 6])],'LineWidth',1.45);
    for i=1:numel(h), h(i).Color=palette(i,:); end
    set(h(1),'LineWidth',2.4);
    set(h(3),'LineStyle','-.');
    set(h(5),'LineStyle','--');
    set(h(6),'LineStyle',':','LineWidth',2.1);
    ax.Color=[.97 .98 .99]; ax.XColor=palette(1,:); ax.YColor=palette(1,:);
    xlim([min(r.t(r.focus))-.2,max(r.t(r.focus))+.3]);
    ylabel('Acceleration (g)'); xlabel('Time (s)'); grid on;
    title(r.label,'Color',palette(1,:));
end
key=legend(h,{'Truth','Wheel DECEL','Grade input','Pitch 25 ms','GNSS','Blend 25 ms'}, ...
    'NumColumns',6,'Color','white','TextColor',palette(1,:));
key.Layout.Tile='south';
exportgraphics(fig,fullfile(out,'comparison.png'),'Resolution',115,'BackgroundColor','white');
end

function a=wheelDecel(rear,phase)
% Connect prefers the rear while available. These traces have no CAN loss.
% Sample latest wheel speed at 20 Hz. Hold the causal result to the next tick.
idx=(1+phase/5:10:numel(rear))';
z=fillmissing(rear,'previous');
v=z(idx);
a=nan(size(rear));
a(idx(5:end))=min(0,(v(5:end)-v(1:end-4))/.2);
a=fillmissing(a,'previous');
end

function u=lowpass(x,tau)
% Nominal 5 ms sample interval. Reset on invalid estimates.
alpha=.005/(tau+.005);
u=nan(size(x));
starts=find(isfinite(x) & [true;~isfinite(x(1:end-1))]);
ends=find(isfinite(x) & [~isfinite(x(2:end));true]);
for i=1:numel(starts)
    rows=starts(i):ends(i);
    u(rows)=filter(alpha,[1 alpha-1],x(rows),(1-alpha)*x(rows(1)));
end
end

function out=blendWheel(raw,rear,filtered)
% Correct slow residual bias using change of rear speed over 200 ms.
% Use a fixed 15 ms wheel delay. The speed sample at i refers to i-3.
% Mean IMU acceleration is taken over the same preceding 40 samples.
n=numel(raw);
idx=find(isfinite(rear));
idx=idx(idx>43);
s=cumsum([0;raw],'omitnan');
valid=cumsum([0;isfinite(raw)]);
stop=idx-3;
mu=(s(stop+1)-s(stop-39))/40;
wheel=(rear(idx)-rear(idx-40))/.2;
residual=wheel-mu;
bias=zeros(n,1);
state=0;
for j=1:numel(idx)
    if valid(stop(j)+1)-valid(stop(j)-39)<40
        state=0;
    elseif isfinite(residual(j)) && abs(residual(j))<1.0
        state=state+(.05/.55)*(residual(j)-state);
    end
    bias(idx(j):min(n,idx(j)+9))=state;
end
out=filtered+bias;
end

function r=rmsError(x)
if isempty(x), r=nan(1,size(x,2)); else, r=sqrt(mean(x.^2,1,'omitnan')); end
end

function delay=crossing(t,x,onset,level)
% First threshold crossing sustained for 30 ms, no retrospective time shift.
idx=find(t>=onset-.1 & t<=onset+1);
cross=find(movsum(x(idx)>=level,[5 0])==6,1);
delay=NaN;
if ~isempty(cross), delay=round(1000*(t(idx(cross-5))-onset)); end
end

function [mask,label]=focusWindow(name,t)
switch name
    case 'slipBrake', range=[14 17.5]; label='Rear slip while braking';
    case {'braking','blindBrake','slowSlip'}, range=[14 17.5]; label='Hard braking';
    case 'corner', range=[12 23]; label='Corner';
    case 'slalom', range=[12 46]; label='Slalom';
    case 'hill', range=[10 40]; label='Climb and crest';
    case 'wheelie', range=[13 16.5]; label='Front lift';
    case 'dropout', range=[16 26]; label='GNSS outage';
    case 'stress', range=[18.8 20.5]; label='Wheel slip during GNSS outage';
    case 'shifts', range=[5.7 8.6]; label='Two simulated torque cuts';
    case 'descent', range=[20 24.5]; label='Downhill braking';
    case 'touchdown', range=[15.6 16.4]; label='Touchdown';
    case 'steps', range=[19.8 21]; label='Brake onset';
    case 'quiet', range=[2 60]; label='Stationary vibration';
end
mask=t>=range(1) & t<=range(2);
end
