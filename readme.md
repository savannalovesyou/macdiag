# macdiag

small mac hardware check in c and arm64 assembly. no sudo, no installs.

- battery: health and cycles
- disk: space, errors, smart, writes 256 mb and reads it back
- ram: fills some free ram with patterns and checks it
- cpu: 10 sec of math on all cores, answer has to match
- screen: full screen colors so you can spot dead pixels
- sound: left, right, low and high tone

## build

```
clang -O2 macdiag.c core.s -framework IOKit -framework AppKit -framework AudioToolbox -framework CoreAudio -o macdiag
```

## use

```
./macdiag
./macdiag screen
./macdiag sound
./macdiag all
```

plain `./macdiag` runs the first four. lines with `!` are problems. exit code is 1 if it found any.

## limits

- apple silicon only, tested on one m1 pro
- ram test cant reach memory other apps are using, so 0 bad doesnt clear all of it
- most usb drives dont show smart info
