# tocio validation against the real ACES OCIO configs

This harness validates the `tocio` engine against the actual
[AcademySoftwareFoundation ACES OCIO configs](https://github.com/AcademySoftwareFoundation/OpenColorIO-Config-ACES),
using [OpenColorIO](https://github.com/AcademySoftwareFoundation/OpenColorIO)
itself (via the `PyOpenColorIO` C++ reference engine) as the numerical oracle.

## Layout

| Path | What | Committed? |
|------|------|------------|
| `scripts/fetch_ocio_ref.sh` | downloads configs + OCIO/ACES repos into `ref/` | yes |
| `ref/` | fetched configs, repos, and the isolated PyOCIO install | **no** (gitignored) |
| `scripts/gen_golden.py` | applies real transforms with PyOCIO → golden TSV | yes |
| `tests/golden/aces_golden.tsv` | reference outputs for fixed input samples | yes |
| `tests/toc_validate.c` | parses configs, builds transforms, compares to golden | yes |

Only `gen_golden.py` needs PyOpenColorIO. The golden TSV is committed, so the
validation itself (`tests/toc_validate.c`) runs oracle-free.

## Running

```sh
make tocio-fetch-ref     # one-time: download configs into ref/ (needs network)
make tocio-validate      # build + run the harness against ref/configs
```

`tocio-validate` parses each config, builds every colorspace conversion and
display/view transform that has a golden row, applies the input samples, and
compares to the reference. It classifies each transform as **OK** (built and
verified), **UNSUPPORTED**/**NOT-FOUND** (a feature tocio doesn't implement —
reported, not a failure), or **ERROR** (an unexpected build failure — a real
bug). Sample comparisons are split into **core** (inputs in `[0,1]`) and
**extended-domain** (negative or `>1` inputs).

### Regenerating the golden values

The fetch script installs PyOpenColorIO into an isolated, gitignored location
(`ref/.pyoracle`). To rebuild the golden TSV after changing the samples or
configs:

```sh
make tocio-gen-golden
```

## Gate policy

`make tocio-validate` **fails** (exit 1) on:
- a config that fails to parse,
- an unexpected build **ERROR**, or
- a wrong result on a **core** (`[0,1]`) input.

It **reports but tolerates** extended-domain differences (see below) and
coverage gaps. Run with `TOC_VALIDATE_STRICT=1` to fail on extended-domain
differences too.

## Bugs this harness found (and fixed)

Running tocio against the real configs immediately surfaced five issues that the
small hand-written unit-test configs never exercised:

1. **YAML parser hang** on a flow sequence containing a colon-bearing scalar,
   e.g. `aliases: [a, b, ocio:c]` (the `ocio:`-namespaced aliases are pervasive
   in real configs). `flow_scalar_end` treated `:` as a delimiter unconditionally
   and the flow loop then spun without advancing. Fixed in `toc_yaml.c`
   (`:` separates only when followed by whitespace/flow-delimiter/end) plus a
   forward-progress guard so the parser can never hang on any input.
2. **`view_transforms` ignored** — tocio read the singular key `view_transform`,
   but the OCIO v2 spec and every real config use plural `view_transforms`.
   Fixed in `toc_config.c` (accept both).
3. **Display colorspaces silently became identity** — `toc_cfg_cs_transform`
   knew `to/from_scene_reference` but not `to/from_display_reference`, so display
   colorspaces produced wrong (near-identity) output instead of reporting their
   unimplemented builtin. Fixed in `toc_config.c`.
4. **`LogCameraTransform` parse error** on every camera-log colorspace (ARRI,
   Sony S-Log3, RED, BMD, Panasonic V-Log, DJI D-Log). tocio read the CLF/XML
   camelCase keys (`linSideBreak`); OCIO YAML uses snake_case (`lin_side_break`).
   Fixed in `toc_processor.c` (accept both).
5. **Data colorspaces not passed through** — a conversion touching an
   `isdata: true` colorspace (e.g. the `Raw` view) must be identity, but tocio
   still applied the non-data side's reference transform. Fixed in
   `toc_processor.c`.

A colorspace→colorspace request that crosses between the scene and display references
goes through the config's default view transform, as in OCIO, at the top level and in
nested transforms alike. Without a usable one it is `UNSUPPORTED`.

## Every built-in transform

`make tocio-builtin-check` needs no download. It reads
`tests/golden/builtin_golden.tsv` (all 98 `BuiltinTransform` styles of
OpenColorIO 2.5.2, forward and inverse, 12 colours each, written by
`scripts/gen_builtin_golden.py`) and runs each one in the interpreter, the JIT,
and the generated C, GLSL and Metal, compiling the last three with `$CC` / `$CXX`
(the shaders as C++, through `tests/toc_shader_shim.h`). A result may differ by
0.2% of its largest channel, and alpha must pass through.

`make tocio-builtin-lean-check` evaluates the Lean model on the same file, and
builds the proofs in `lean/Tocio/BuiltinProofs.lean`. The ACES 2.0 output
transforms are only expanded there: the model has no hue tables.

## Every other transform

The same two targets then read `tests/golden/transform_golden.tsv`, written by
`scripts/gen_transform_golden.py`: every kind of transform that stands on its own
(fixed functions, CDL, Range, Log, exponents, Matrix, Group, grading, ...), forward
and inverse, exactly as OpenColorIO 2.5.2 writes it in a config. This catches keys,
style names and defaults that tocio reads differently, not only wrong maths.

The grading tone, RGB curve and hue curve transforms become one op, a list of
piecewise quadratics (`toc_grading.c`). `lean/Tocio/Grading.lean` lowers them the
same way, compared with the C code bit for bit by `make tocio-proc-diff`, and
`lean/Tocio/GradingProofs.lean` proves in exact arithmetic that the pieces join up.

`tests/golden/transform_unsupported.txt` names the ones tocio cannot do yet; it is
empty now. Transforms on it must be rejected as UNSUPPORTED, and the check fails when one starts to work, so
the list stays true. Colorspace, look and display/view transforms have
their own table, `golden/look_golden.h` (118 cases, `scripts/gen_look_golden.py`),
checked by `make tocio-test`. Transforms that need a file are not in
there; `make tocio-validate` and the unit tests cover those tocio has.

Not covered: Apple's Metal compiler, a GPU, and inputs far outside the display's
range for an inverse output transform (the golden file feeds each inverse what the
forward transform produced).

## The inverse LUT nodes in a CLF/CTF file

`InverseLUT1D` and `InverseLUT3D` hold the array of a forward LUT and mean "apply
that LUT backwards". OpenColorIO inverts them once, when the processor is built: a
1D inverse is resampled to the LUT's file depth (8i 256 entries, 10i 1024, 12i 4096,
16i and half-float 65536, and half-float for an extended-range array), a 3D inverse
is sampled on a fixed 48^3 grid by solving the forward map. tocio does the same at
load time and bakes the result into an ordinary forward `LUT1D` / `LUT3D` op, so
every backend (interpreter, JIT, generated C, GLSL, Metal) runs it unchanged.

The 1D rule follows OpenColorIO's `initializeFromForward`: a channel is increasing
or decreasing by its ends, reversals are flattened to keep the curve single-valued,
a flat spot at either end narrows the domain to its centre, and an output outside
the effective range clamps to that end. The 3D inverse walks its grid in
red-fastest order and seeds each solve from the previous point, so it follows one
branch of the inverse; a target outside the reachable gamut keeps the closest
input it reached. The bake costs about 80 ms for a 48^3 inverse, once per load.

`scripts/gen_clf_inv_golden.py` writes `tests/golden/clf_inv_golden.h`: eleven CTF
fixtures (forward LUT1D/LUT3D controls, an inverse 1D ramp in 32f and in 8i/16i,
a decreasing curve, a single-component curve, a flat start, a 1024-entry curve,
and three inverse 3D grids including a curved tetrahedral one) with what
OpenColorIO 2.5.2 makes of four pixels each. OpenColorIO cannot write these nodes
back out, so the fixtures are hand-built text. `make tocio-test` checks that tocio
agrees within 2e-3 on every value.

What the nodes still refuse, as UNSUPPORTED: `halfDomain="true"`, `rawHalfs="true"`
and `hueAdjust` (they change how a LUT1D is indexed or evaluated, and no tocio
kernel does that), and a LUT with no inverse (a constant one).

## The FixedFunction node in a CLF/CTF file

`<FixedFunction style="..." params="..."/>` names one of OpenColorIO's
fixed-function styles. tocio maps the name to the fixed-function op it already has
(the one a `BuiltinTransform` produces), so every backend (interpreter, JIT,
generated C, GLSL, Metal) runs it unchanged. The names are OpenColorIO's own, compared
without case: `RedMod03Fwd` / `RedMod03Rev`, `RedMod10Fwd` / `Rev`, `Glow03Fwd` /
`Rev`, `Glow10Fwd` / `Rev`, `DarkToDim10`, `DimToDark10`, `GamutComp13Fwd` / `Rev`,
`Rec2100SurroundFwd` / `Rev` (`Surround` is the older name of the forward one),
`RGB_TO_HSV`, `HSV_TO_RGB`, `XYZ_TO_xyY`, `xyY_TO_XYZ`, `XYZ_TO_uvY`, `uvY_TO_XYZ`,
`XYZ_TO_LUV`, `LUV_TO_XYZ`, and the ACES 2.0 styles `ACESOutputTransform20Fwd` /
`Inv`, `RGB_TO_JMh_20`, `ToneScaleCompress20Fwd` / `Inv`, `GamutCompress20Fwd` / `Inv`.

Parameter counts follow OpenColorIO's own validation: only `GamutComp13` (seven: the
limits CMY, the thresholds CMY and the power) and `Rec2100Surround` (one: the
surround parameter) take any; every other style takes none, because its kernel uses
fixed constants, and OpenColorIO refuses a file that gives it parameters. The ACES 2.0
styles take a peak luminance in nits and the chromaticities, as their
`BuiltinTransform` does.

`scripts/gen_clf_ff_golden.py` writes `tests/golden/clf_ff_golden.h`: 21 CTF fixtures
(every style family, both directions of each pair where they differ, the ACES 2.0
stages, and a node after a matrix) with what OpenColorIO 2.5.2 makes of four pixels
each; `make tocio-test` compares within 2e-3. A name that is not a style is
UNSUPPORTED; a missing style, a parameter count the style does not take, or a
`params` list that is not numbers is a parse error.

## Known limitations (reported, not failed)

- **ExposureContrast, `style: log`**: OCIO's CPU inverse ignores
  `log_exposure_step`. tocio's inverse uses it and undoes the forward transform, so
  that case is compared forward only.
- **Looks** separated by `|` are alternatives for when a file is missing. tocio uses the
  first one and reports the missing file. A look without a `process_space` is applied in
  the scene reference; OCIO refuses it.
- **`InverseLUT1D` / `InverseLUT3D`** are baked into a forward LUT at load time, so
  the result is a resample of the true inverse: within 2e-3, not bit-exact, and the
  cost is paid once per load. `lean/Tocio/Clf.lean` does not model the bake and
  reports both nodes as UNSUPPORTED; the C side is checked against OpenColorIO
  instead.
- **`FixedFunction`** is lowered to the fixed-function op, which `lean/Tocio/Clf.lean`
  does not carry in its op list: the Lean CLF model reports the node as UNSUPPORTED.
  The C side is checked against OpenColorIO in `tests/golden/clf_ff_golden.h`. The CTF
  1.x `ACES` node, which names the same styles another way, is still UNSUPPORTED (it
  used to be skipped without a word).
- **Numbers** in a transform must be plain decimals: `abc`, `1x` and `[0, ~, 1]` are
  parse errors, as in OCIO. YAML's `.inf` and `.nan`, which OCIO takes, are errors
  too. A list of the wrong length is an error, as in OCIO.
- **CDL**: no clamp unless `style: asc`, as in OCIO 2 (tocio used to clamp by
  default). In a version 1 config a CDL clamps below 0 before the power, and its
  style is ignored.
- **RedMod10** (ACES 1.x red modifier): the inverse is approximate, as in OCIO.
- **Wrapped flow lists**: `[...]` and `{...}` may span lines, with comments. A
  quoted string or a tag broken over two lines is an error.
- **Negative-input handling**: the exponent transforms follow OCIO's `style`
  (`clamp`, `mirror`, `pass_thru`; `linear` or `mirror` for MonCurve) in every
  backend, and a style OCIO rejects is UNSUPPORTED. HLG mirrors
  in every backend, and its display transform ends at 65504 like OCIO's table.
  PQ (ST 2084) mirrors in every backend, and decoding saturates at 65504,
  the end of OCIO's half-domain PQ display tables.
- **Camera and film log curves**: Apple Log, Canon Log 2 / 3 and ADX10 / ADX16 are
  closed-form curves with the limits of OCIO's tables: Canon code values stop at
  0 and 1, Apple Log codes below 0 give the bottom of its toe, and ADX exposure
  stays within 1e-10..65504. Close to that upper end OCIO's ADX table rounds the
  corner by up to 0.2%.
- **ACEScc above 1.5** saturates (96618 linear), where OCIO's table for the curve
  ends; ACEScct has no upper limit in either. Neighbouring matrices that undo
  each other are dropped when a processor is built, as OCIO's optimizer does, so
  channels far apart in magnitude do not leak rounding error into each other.
