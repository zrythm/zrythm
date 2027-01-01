<!---
SPDX-FileCopyrightText: © 2027 Alexandros Theodotou <alex@zrythm.org>
SPDX-License-Identifier: FSFAP
-->

# Local changes to Rubber Band

This tree is Rubber Band 4.0.0 with the changes listed here. Zrythm renders
audio clips offline with a key frame map that comes from the tempo map, and
the rendered audio has to follow that map.

`git diff f64a4475f -- ext/rubberband/src` gives the patch against upstream;
f64a4475f is the commit that added this tree. The tests of the changes are
in `tests/unit/dsp/rubberband_timestretch_engine_test.cpp`.

The changes that alter the output apply only when a key frame map is set.
Without a map the R3 engine produces the output of upstream, in offline mode
and in real-time mode. With `OptionWindowShort` that output starts 256 times
the ratio minus one output frames late at 44.1 kHz (256 frames at ratio 2,
64 at 5/4, 43 early at 5/6); with a map the start skip below corrects this.

## R3 stretcher (`src/finer/R3Stretcher.{h,cpp}`)

- `setKeyFrameMap()` rejects a map whose output frames do not increase, and a
  map whose first key frame maps source frame 0 to a later output frame. It
  records whether every key frame has the same source and output frame
  (`m_keyFrameMapUnity`).
- The map is applied once per frame in `consume()`, before the frame is
  analysed. `updateRatioFromMap()` takes the ratio of the segment that holds
  the centre of the frame (`getSegmentRatio()`, `getCentreSourceFrame()`).
  After the first frame, `alignHopToKeyFrame()` shortens the hop so that the
  centre of a frame lands on the next key frame where the ratio changes. Each
  ratio change sets a checkpoint in the stretch calculator, so that the output
  continues from the key frame.
- The start skip ends at the output of the first source frame. The centre of
  the first frame lies `inputOffset` source frames before the start of the
  source, where `inputOffset` is half the window source size minus half the
  longest FFT size; it is zero unless `OptionWindowShort` is set.
- The overlap-add is divided by the sum of the scaled window products of the
  frames (`windowSum`, `windowProduct`), so the level stays even when hops
  change length. The first half window of the output and the last half window
  before the target duration are left as they are.
- A frame at ratio 1.0 in a map that changes the ratio takes the normal
  multi-band path of the guide (`unityOnNormalPath`) and gets a full phase
  reset, so that a part at the original tempo after a change reproduces the
  original audio.
- At a key frame where the ratio returns to unity, the frames before it fade
  out and the frames at unity fade in over 256 samples around the key frame
  (`calculateSpliceWeights()`, `spliceHalfWidth`).
- With a key frame map and a pitch scale other than 1.0 the output is
  resampled after the stretch. The window sum and the crossfade count
  positions in returned output frames and convert accumulator positions with
  the resample ratio.

### Limits

- Apart from the first frame with the default window, which is centred on key
  frame (0, 0) when the map has one, no frame is centred on a key frame inside
  the first hop of the input. The frames are not aligned to key frames from
  the point where less than one window of input remains. Of two key frames
  that are passed at once there, the later one sets the ratio and the
  checkpoint, and the output continues from it.
- The output length comes from the expected input duration and the time ratio
  set before processing, as without a map. The last segment runs from the
  last key frame to that end.
- The R2 engine maps key frames in blocks of 170 source frames at 44.1 kHz and
  ratio 2. A key frame within its first block replaces the origin, and the
  engine maps that block to the output frame of the key frame.
- Measured with a click train: a click lands within 61 source frames of its
  planned position at ratio 2, within 36 at ratio 5/6 and within 24 at ratio
  5/4. This is the spread of the engine without a map, where the same clicks
  land at the same positions. With `OptionWindowShort` a click lands within
  97 source frames of the plan, and the clicks of a clip average within 21
  source frames of it.
- Measured with the same click train at pitch scale 1.5, where the stretch
  before the resampler runs at 1.5 times the time ratio of each part: a
  click lands within 25 source frames of its planned position at effective
  ratio 1.25, within 47 at 1.5, within 68 at 1.875 and within 85 at 3.
- In a map that changes the ratio, a part at the original tempo after a change
  is the original audio within 5 percent of its level from 200 samples after
  the change and within 1 percent from 1000 samples after it; the crossfade
  around the key frame is 256 samples long. A map whose key frames all have
  the same source and output frame passes the audio through, apart from the
  edges of its first and last window and the two highest frequency bins.

## Guide (`src/finer/Guide.h`, `src/finer/R3LiveShifter.cpp`)

- `updateGuidance()` takes `unityOnNormalPath`. When it is set, a frame at
  unity takes the normal path, gets no kick or pre-kick guidance and gets a
  full phase reset. The live shifter passes `false`.

## Stretch calculator (`src/common/StretchCalculator.{h,cpp}`)

- `setFrameCheckpoint()` pins the expected output frame numbers to a line
  through a point for the next call to `calculateSingle()`. That call returns
  the increment that places the next frame on the line, unless the block is a
  transient or the correction would take the increment out of the range from
  0.3 to 2 times its usual value.
