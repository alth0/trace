function [r,imu,gps] = replay_ride(path,mount,ranges)
% Read a single-boot MotoLog or capture CSV via the existing Python decoder.
if nargin < 2, mount = [0 0 0]; end
if nargin < 3, ranges = [8 1000]; end
validateattributes(ranges,{'numeric'},{'finite','positive','numel',2});
folder = tempname;
mkdir(folder);
cleanup = onCleanup(@() rmdir(folder,'s')); %#ok<NASGU>
% Use Python's module loader directly so capture paths never enter a shell.
here = fileparts(mfilename('fullpath'));
if int64(py.sys.path.count(here)) == 0, insert(py.sys.path,int32(0),here); end
decoder = py.importlib.import_module('export_ride');
decoder.export(py.pathlib.Path(char(path)),py.pathlib.Path(folder));
raw = readmatrix(fullfile(folder,'imu.csv'));
fix = readmatrix(fullfile(folder,'gps.csv'));
R = mount_rotation(mount);
imu = [raw(:,1), raw(:,2:4)*R.'*(ranges(1)*9.80665/32768), ...
    raw(:,5:7)*R.'*(deg2rad(ranges(2))/32768)];
gps = [fix(:,1:2),fix(:,3:4)/1000,fix(:,5)<=500 & fix(:,6)==1];
r = run_ekf(imu,gps);
r.marked = logical(raw(:,8));
plot_results(r);
end
