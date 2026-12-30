function plot_results(r,b,name)
if nargin == 1, b = []; name = 'Recorded ride'; end
figure('Name',['TRACE | ' char(name)],'Color','w');
layout = tiledlayout(4,1,'TileSpacing','compact');
title(layout,['TRACE Core  /  ' char(name)]);
t = r.time;
axesList = gobjects(4,1);
for j = 1:2
    axesList(j) = nexttile;
    hold on
    if j == 1, label = 'roll'; else, label = 'pitch'; end
    if ~isempty(b), plot(t,rad2deg(b.(label)),'k--','DisplayName','Truth'); end
    plot(t,rad2deg(r.(label)),'Color',[0 0.5 0.55],'LineWidth',1.25,'DisplayName','EKF');
    ylabel([label ' (deg)']); grid on; legend('Location','eastoutside');
end
axesList(3) = nexttile;
if isempty(b)
    plot(t,rad2deg(r.bias)); ylabel('Bias (deg/s)'); legend('X','Y','Location','eastoutside');
else
    plot(t,r.errorDeg); ylabel('Error (deg)'); legend('Roll','Pitch','Location','eastoutside');
end
grid on
axesList(4) = nexttile;
stairs(t,r.aiding,'LineWidth',1.2); hold on
plot(t(r.wheelieActive),3.5*ones(nnz(r.wheelieActive),1),'r.');
yticks([0 1 2 3 3.5]); yticklabels({'Invalid','Gyro','Gravity','GNSS','Wheelie'});
ylim([-0.25 3.8]); xlabel('Time (s)'); grid on
linkaxes(axesList,'x');
end
