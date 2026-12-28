#ifndef EZ_EFFECT_TRANSITION_H
#define EZ_EFFECT_TRANSITION_H
#include <math.h>

/* Local slots in each 32-bit effect's separate state lane. */
enum { ez_level, ez_rate, ez_wet, ez_target, ez_step };

static inline void ezEffectReset(float* state, float sampleRate)
{
    state[ez_level] = -1.0f;
    /* Two-millisecond level time constant, five-millisecond bypass fade. */
    state[ez_rate] = sampleRate > 0.0f ? (float)(1.0 - exp(-500.0 / sampleRate)) : 1.0f;
    state[ez_wet] = 0.0f;
    state[ez_target] = 1.0f;
    state[ez_step] = sampleRate > 200.0f ? 200.0f / sampleRate : 1.0f;
}

static inline float ezEffectLevel(float* state, float target)
{
    const float previous = state[ez_level];
    const float level = previous < 0.0f ? target : previous + state[ez_rate] * (target - previous);
    state[ez_level] = level;
    return level;
}

static inline int ezEffectShouldProcess(float* state, int enabled)
{
    state[ez_target] = enabled ? 1.0f : 0.0f;
    return enabled || state[ez_wet] > 0.0f;
}

static inline float ezEffectNextWet(float* state)
{
    const float target = state[ez_target];
    const float previous = state[ez_wet];
    const float step = state[ez_step];
    const float remaining = target - previous;
    float wet = target;
    if (remaining > step) wet = previous + step;
    if (remaining < -step) wet = previous - step;
    state[ez_wet] = wet;
    return wet;
}

static inline float ezEffectBlend(float dry, float processed, float wet)
{
    if (wet == 0.0f) return dry;
    if (wet == 1.0f) return processed;
    return dry + wet * (processed - dry);
}
#endif
