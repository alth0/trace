function trials = monte_carlo(n,name,seed)
% Reproducible trials. Keep invalid runs visible via coverage and NaN errors.
if nargin < 1, n = 100; end
if nargin < 2, name = 'dropout'; end
if nargin < 3, seed = 42; end
validateattributes(n,{'numeric'},{'integer','positive','scalar','finite'});
s = RandStream('mt19937ar','Seed',seed);
values = zeros(n,13);
for j = 1:n
    p = sensor_settings();
    p.seed = seed+j;
    p.bias = 0.01*randn(s,1,3);
    p.gpsSigma = 0.02 + 0.13*rand(s);
    p.vibration = 0.1 + 1.4*rand(s);
    p.latencyMs = round(50+150*rand(s));
    p.jitterMs = 1;
    r = run_simulation(name,p,false);
    values(j,:) = [p.seed,p.bias,p.gpsSigma,p.vibration,p.latencyMs,...
        r.coverage,r.rmse,r.peak,r.wheelieCount(end)];
end
trials = array2table(values,'VariableNames',{'Seed','BiasX','BiasY','BiasZ',...
    'GpsSigma','Vibration','LatencyMs','Coverage','RollRMSE','PitchRMSE',...
    'PeakRoll','PeakPitch','Wheelies'});
end
