# JPEG fixtures

Our own synthetic pictures, encoded with libjpeg-turbo 3.2 (`/opt/homebrew/bin`). The tests read the files and need neither tool.

| Source | Picture |
|--------|---------|
| `source.ppm.gz` | 61x43: four flat saturated blocks, a diagonal edge beside one-pixel stripes, a gradient |
| `key.ppm.gz` | 96x80: an anti-aliased disc (200, 60, 150), radius 28, centre (48, 40), on a flat green key (12, 244, 20) |
| `tiny.ppm.gz` | 3x5: so narrow that its chroma is repeated instead of filtered |

A picture is `<name>.jpg` with its reference `<name>.pnm.gz`: the pixels `djpeg` gives for it with its default integer IDCT and its default ("fancy") upsampling, in C (`JSIMD_FORCENONE=1`). `artgen_jpeg` implements the same arithmetic. In this folder:

```bash
make() { # name source cjpeg-switches...
  name=$1; source=$2; shift 2
  gunzip -c "$source.ppm.gz" | cjpeg "$@" -outfile "$name.jpg"
  JSIMD_FORCENONE=1 djpeg -pnm "$name.jpg" | gzip -9n > "$name.pnm.gz"
}
make s444 source -quality 90 -sample 1x1
make s420 source -quality 90 -sample 2x2
make s422 source -quality 90 -sample 2x1
make s440 source -quality 90 -sample 1x2
make subsampled_luma source -quality 90 -sample 1x1,2x2,2x2
make grey source -quality 90 -grayscale
make separate_scans source -quality 90 -scans scans.txt   # the three lines "0;", "1;", "2;"
make progressive source -quality 90 -progressive
make progressive_444 source -quality 95 -sample 1x1 -progressive -optimize
make restart source -quality 90 -restart 1
make progressive_restart source -quality 90 -progressive -restart 3B
make extended source -quality 2                           # 16-bit tables: an extended sequential frame
make tiny tiny -quality 90 -sample 2x2
make key_420 key -quality 90 -sample 2x2
```

The files the decoder refuses (no reference):

```bash
gunzip -c tiny.ppm.gz | cjpeg -arithmetic -outfile refused_arithmetic.jpg
gunzip -c tiny.ppm.gz | cjpeg -precision 12 -outfile refused_12bit.jpg
gunzip -c tiny.ppm.gz | cjpeg -lossless 1 -outfile refused_lossless.jpg
gunzip -c tiny.ppm.gz | cjpeg -rgb -outfile refused_rgb.jpg
gunzip -c source.ppm.gz | cjpeg -sample 4x1 -outfile refused_411.jpg
```
