function gps = gnss_model(b,p,stream,name)
validateattributes(p.latencyMs,{'numeric'},{'integer','scalar','nonnegative','finite'});
stride = round(0.1/(b.time(2)-b.time(1)));  % 10 Hz fixes
idx = 1:stride:numel(b.time);
epoch = round(1000*b.time(idx));
v = b.velocity(idx,:) + p.gpsSigma*randn(stream,numel(idx),2);
gps = [epoch+p.latencyMs,epoch,round(v*1000)/1000,ones(size(epoch))];
if strcmp(name,'dropout') || strcmp(name,'stress')
    gps(epoch >= 15000 & epoch < 26000,:) = [];
end
if strcmp(name,'stress')
    gps(gps(:,2)==35000,3) = gps(gps(:,2)==35000,3) + 5;
end
end
