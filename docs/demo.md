# The demo

`docs/images/demo.mp4` is a 37 second recording of the pipeline running end to
end. This page is how it was shot and how to shoot it again.

## What the video shows

Five commands with a pause before each, then a hold on the last line:

1. `wc -l` over the sources, which prints the size of the thing.
2. `check` on `examples/feature_showcase.c`.
3. `codegen` on `examples/asm_fib.c`, which prints the textual IR.
4. `codegen --target=x86_64` on the same file, which prints assembly for `fib`.
5. `build` and then run the binary, which prints `fib(0)=0` through `fib(9)=34`.

If the recording does not end on `fib(9)=34`, it is not finished.

## How to shoot it again

`scripts/demo.sh` runs the same commands without timing, so a wrong build shows
up before the camera rolls:

```sh
make && sh scripts/demo.sh
```

For a recording, wrap each command from that script in a `sleep` before and
after it, and do not build on camera: a make log is thirty seconds of scrolling
that says nothing.
