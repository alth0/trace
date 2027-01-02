#include <math.h>
// Size probe only. Compare object sections with -Os -ffunction-sections.
// Assumes full history, valid 200 Hz IMU and one rear sample every 10 ticks.
// Pass the raw pitch-compensated value as x and pitch_signal() as smoothed.
float pitch_signal(float fx, float pitch, float last) {
    float x=(fx-9.80665f*sinf(pitch))/cosf(pitch);
    return last+(x-last)*(1.f/6);
}
typedef struct {
    float imu[44], rear[4], error;
    unsigned pos, slot;
} correction_t;
float blend(correction_t *s,float x,float smoothed,float rear,int received) {
    s->imu[s->pos]=x;
    if (received) {
        float total=0;
        for (int i=0;i<40;i++) total+=s->imu[(s->pos+41-i)%44];
        float residual=5*(rear-s->rear[s->slot])-total*.025f;
        s->rear[s->slot]=rear;
        s->slot=(s->slot+1)%4;
        if(fabsf(residual)<1.f)s->error+=(residual-s->error)/11.f;
    }
    s->pos=(s->pos+1)%44;
    return smoothed+s->error;
}
char correction_state_bytes[sizeof(correction_t)];
