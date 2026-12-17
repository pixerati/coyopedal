// This board has no audio codec or speaker. Gea's own audio API (oscillators,
// HTMLAudioElement) is served by the framework's no-op backend, which the
// target selects as its audio source; this file stands in for the codec-backed
// runtime that a board with a codec would link. CoyoPedal's guitar audio does
// not use this path: it runs over I2S in src/native/drivers.
