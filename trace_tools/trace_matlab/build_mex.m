function build_mex(overrides)
% Compile the production EKF with stock host settings or temporary tuning.
if nargin < 1, overrides = struct(); end
here = fileparts(mfilename('fullpath'));
tools = fileparts(here);
root = fileparts(tools);
core = fullfile(root,'trace_core','main');
cfg = fullfile(tools,'sim_tools','host');
names = fieldnames(overrides);
if ~isempty(names)
    source = fileread(fullfile(cfg,'sdkconfig.h'));
    for j = 1:numel(names)
        key = names{j};
        assert(startsWith(key,'CONFIG_MT07_EKF_'),'Only EKF settings can be overridden.');
        pattern = ['(?m)^#define ' key ' +[0-9]+'];
        assert(~isempty(regexp(source,pattern,'once')),'Unknown setting %s',key);
        value = overrides.(key);
        validateattributes(value,{'numeric'},{'scalar','integer','positive','<=',2147483647});
        source = regexprep(source,pattern,sprintf('#define %s %d',key,value));
    end
    cfg = tempname;
    mkdir(cfg);
    cleanup = onCleanup(@() rmdir(cfg,'s')); %#ok<NASGU>
    fid = fopen(fullfile(cfg,'sdkconfig.h'),'wb');
    assert(fid >= 0,'Cannot write temporary configuration.');
    fwrite(fid,source,'char');
    fclose(fid);
end
clear trace_ekf_mex
mex('-R2018a',['-I' cfg],['-I' core], ...
    ['-I' fullfile(root,'components','bmi270_imu','include')], ...
    fullfile(here,'trace_ekf_mex.c'),fullfile(core,'lean_ekf.c'), ...
    '-outdir',here,'-output','trace_ekf_mex');
rehash
end
