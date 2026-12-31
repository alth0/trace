function z = wheel_model(name,p,b,ms)
t = b.time;
z = nan(numel(t),2);
stream = RandStream('mt19937ar','Seed',p.seed+1);
% Illustrative wheel errors and delivery delays. Rates follow Lab HiL.
period = [100 50];
delay = [20 15];
for wheel = 1:2
    idx = find(mod(ms,period(wheel)) == 0);
    speed = max(0,b.speed(idx) + 0.03*randn(stream,numel(idx),1));
    if strcmp(name,'stress') && wheel == 2
        slip = t(idx)>=19 & t(idx)<20;
        speed(slip) = speed(slip)+5;
    end
    if strcmp(name,'wheelie') && wheel == 1
        lift = t(idx)>=14 & t(idx)<15;
        speed(lift) = speed(lift)*0.8;
    end
    [ok,row] = ismember(ms(idx)+delay(wheel),ms);
    z(row(ok),wheel) = round(speed(ok)*360)/360;
end
end
