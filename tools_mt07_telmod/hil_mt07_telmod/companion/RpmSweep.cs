using System.Diagnostics;

namespace Mt07Hil;

internal sealed class RpmSweep
{
    private const double TransitionMs = 50;
    private double start = -1;
    private double target = -1;
    private long started;

    public void SetTarget(double rpm, long now, bool animate)
    {
        if (!animate || rpm < 0 || target < 0)
        {
            start = target = rpm;
            started = now;
            return;
        }
        if (target == rpm) return;
        start = ValueAt(now);
        target = rpm;
        started = now;
    }

    public double ValueAt(long now)
    {
        if (start == target) return target;
        double fraction = Math.Clamp(Stopwatch.GetElapsedTime(started, now).TotalMilliseconds / TransitionMs, 0, 1);
        return start + (target - start) * fraction;
    }
}
