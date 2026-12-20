# Test clips for pdiristest and pdirisdec --selftest

Every clip here is ffmpeg's `testsrc2` test pattern, encoded by `../mkclips.py` with libx264, libx265
or libvpx-vp9. Nothing comes from anywhere else: there is no third-party footage, and the clips are
under the licence of the files around them, MPL-2.0 OR BSD-2-Clause.

A `.pdclip` file holds the access units in decode order and, for every frame, the CRC-32 of the
frame as tight NV12 from ffmpeg's own software decode. A test passes when the hardware decoder's
frames have the same CRC-32s. The file format is in `../pdclip.h`.

| Clip | Frames | What it is for |
|---|---|---|
| `h264_640x360_baseline` | 30 | the smallest ordinary stream, and the clip of `pdirisdec --selftest` |
| `h264_1280x720_main_b` | 30 | Main profile with B-frames, so output order differs from decode order |
| `h264_1920x1080_high_b` | 30 | High profile with B-frames at 1080p |
| `hevc_1280x720_main` | 30 | HEVC Main |
| `hevc_1920x1080_main` | 30 | HEVC Main at 1080p |
| `vp9_1280x720_p0` | 30 | VP9 profile 0 |
| `vp9_1920x1080_p0` | 30 | VP9 profile 0 at 1080p |
| `vp9_641x361_odd` | 15 | odd width and height, which 4:2:0 H.264 and HEVC cannot code |
| `h264_720x1280_portrait` | 15 | portrait, taller than the 1088 of the decoder's short side |
| `h264_reschange_640x360_1280x720` | 30 | the picture size changes in mid-stream, 15 frames at each size |
| `h264_128x128_baseline` | 8 | below 320x240, where the firmware fails (decoder spec 6.7): forces a failure to test the restart |
| `h264_128x128_ultrafast_g4` | 8 | the recipe of the stream that failed on the test equipment, with no access unit delimiters |

The decoder spec is `src/Kernel/Extensions/Media/PDQcomIris/spec/iris-sc8280xp-decode.md`.

To make them again, with an ffmpeg and ffprobe built with libx264, libx265 and libvpx-vp9:

    cd src/Tools/iris
    python3 mkclips.py                         # every clip
    python3 mkclips.py vp9_641x361_odd         # one clip

A different encoder version gives different bytes and different CRC-32s, which is fine: the clip
carries its own.
