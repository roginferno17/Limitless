#!/system/bin/sh
layer=$(dumpsys SurfaceFlinger --list | grep 'SurfaceView\[dev.limitless' | grep BLAST | head -1)
echo "LAYER=$layer" >&2
dumpsys SurfaceFlinger --latency "$layer"