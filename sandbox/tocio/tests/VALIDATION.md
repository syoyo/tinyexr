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

For the 1D output length, tocio uses the forward table length as a proxy for
file depth. It keeps 256, 1024, 4096 or 65536 rows, defaults to 4096 for other
lengths and uses 65536 for extended range. The CLF differential compares the
C and Lean tables bit for bit, including domain endpoints.

The 1D rule follows OpenColorIO's `initializeFromForward`: a channel is increasing
or decreasing by its ends, reversals are flattened to keep the curve single-valued,
a flat spot at either end narrows the domain to its inner edge, and an output outside
the effective range clamps to that end. The 3D inverse walks its grid in
red-fastest order. It starts at the cube centre and reuses the preceding solution
within a row. Row starts reuse the same position in the previous blue plane, or
the previous green row on the first plane. Each solve evaluates up to 12 residuals
and keeps the best input it evaluated. The bake costs about 80 ms for a 48^3 inverse, once per load.

`scripts/gen_clf_inv_golden.py` writes `tests/golden/clf_inv_golden.h`: twelve CTF
fixtures (forward LUT1D/LUT3D controls, inverse 1D ramps including 8i/16i and 12i,
a decreasing curve, a single-component curve, a flat start, a 1024-entry curve,
and three inverse 3D grids including a curved tetrahedral one) with what
OpenColorIO 2.5.2 makes of four pixels each. OpenColorIO cannot write these nodes
back out, so the fixtures are hand-built text. `make tocio-test` checks that tocio
agrees within 2e-3 on every value.

LUT1D accepts `hueAdjust="dw3"` (other values return UNSUPPORTED). A zero-width output domain returns NONINVERTIBLE. The
1D bake uses the combined RGB range, while the 3D bake tests each channel
independently.

`make tocio-inverse3d-diff` compares all 331,776 float values per grid against
Lean. It exercises identity with 8i input scaling, a singular Jacobian, a
non-unit output box with unreachable corners, and the three OpenColorIO grids.
The generator requires a successful 48³ bake for each and checks the reference
pixels before emitting them. The Lean checker compares domain, interpolation,
table and applied RGBA bits. The ordinary CLF gate covers a short array and a
flat output channel.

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

`scripts/gen_clf_ff_golden.py` writes `tests/golden/clf_ff_golden.h`: 25 CTF fixtures
(every style family, both directions of each pair where they differ, the ACES 2.0
stages, the Function and ACES aliases, and a node after a matrix) with what OpenColorIO 2.5.2 makes of four pixels
each; `make tocio-test` compares within 2e-3. A name that is not a style is
UNSUPPORTED; a missing style, a parameter count the style does not take, or a
`params` list that is not numbers is a parse error.

### ACES 2.0 stage checks

`make tocio-clf-diff` compares the stage, direction and 38 initialization
values for all seven names. The two RGB_TO_JMh_20 cases use Rec.709 and
P3-D65 primaries. Each has 15 RGBA samples including black, negative values,
HDR and both sides of the hue wrap. For the six tone-scale records,
the gate compares all integer and half-degree hues and 18 edge inputs
per record. These exercise forward and inverse at 100 and 1000 nits,
forward at 1 nit and inverse at 10000 nits. The output and gamut records also compare C and Lean pixels. All ten
records with reach tables compare every entry, including the three padding
slots. Nine configurations additionally compare all gamut hue, cusp and
upper-hull gamma entries in `make tocio-aces2-gamut-diff`. The checker rejects missing
pixel data for stages that have an evaluator. Invalid counts, out-of-range
and fractional peaks, zero y coordinates and singular matrices must fail.

After generating the vectors, run the following from the repository root
with PyOpenColorIO installed.

```sh
python3 sandbox/tocio/scripts/check_clf_jmh.py
```

The script adds the CTF version and bit depths required by OpenColorIO to
the minimal differential inputs. OpenColorIO 2.5.2 agreed on all 30
RGB-to-JMh pixels within 2e-3 (maximum absolute component error 0.000573
rounded up).

Of 4428 tone-scale pixels, 4404 are directly comparable. Of these, 4401
meet both the CLF absolute tolerance of 0.002 and the built-in test's scaled
tolerance of 0.002 times the largest absolute reference component (floor
0.001). The script reports both counts and checks these three known cases
separately. The input order is J, M, hue in degrees.

| Direction | Peak (nits) | Input | Max absolute error | Exceeded |
|---|---:|---|---:|---|
| Forward | 100 | 1, 0.1, 360 | 0.000030253 | scaled |
| Forward | 1000 | 1, 0.1, 360 | 0.000083531 | scaled |
| Inverse | 100 | 95, 60, 359.9999 | 0.0039978 | absolute |

The forward exceptions must stay below 0.00009 and the inverse exception
below 0.004. All other directly comparable pixels must meet both tests.
The remaining 24 pixels exercise differences in behaviour. On 12 inputs
with nonpositive J and nonzero M, OpenColorIO returns NaN chroma. The script
checks tocio's explicit bypass (keep M forward, zero it inverse) and compares
J and hue to OpenColorIO. On 12 inputs at ±8000000 degrees, tocio resets
hue to zero while OpenColorIO wraps it. The script checks both hue results
and compares the tocio pixel to OpenColorIO evaluated at zero hue.
The C versus Lean comparison requires identical bits on all 4428 pixels.

The separate `check_clf_gamut.py` compares the four output and gamut
styles with OpenColorIO. In the current fixtures, 1492 pixels meet the
scaled 0.002 tolerance. Four of these test the ±8000000-degree hue reset
separately against OpenColorIO evaluated at zero hue. The maximum scaled
error was 0.000009958. Run it after generating the CLF vectors.

```sh
python3 sandbox/tocio/scripts/check_clf_gamut.py
```

## The ExposureContrast node in a CLF/CTF file

`<ExposureContrast style="...">` with an `<ECParams exposure="1" contrast="1.2"
 pivot="0.18"/>` child holds one exposure/contrast step. The style is `linear`,
`video` or `log`, each also with a `Rev` suffix that asks for the other direction
(`linearRev`, `videoRev`, `logRev`), compared without case. tocio lowers the node to
the same ops as the YAML `ExposureContrastTransform`, so every backend runs it.

OpenColorIO requires `exposure`, `contrast` and `pivot` in `<ECParams>`; `gamma`,
`logExposureStep` and `logMidGray` take their defaults when absent. tocio follows
that: a missing style, a missing `ECParams`, a missing required value or a value that
is not a number is a parse error, and a style OpenColorIO does not have is
UNSUPPORTED.

`scripts/gen_clf_ec_golden.py` writes `tests/golden/clf_ec_golden.h`: ten CTF
fixtures (exposure only, contrast only, both with a gamma, another pivot, all three
styles in both directions, and a node after a matrix) with what OpenColorIO 2.5.2
makes of four pixels each; `make tocio-test` compares within 2e-3.

`Tocio/Clf.lean` models this node (`clfExposureContrast`), so `make tocio-clf-diff`
also compares it: the vectors carry the six style names, a name in capitals, a style
OpenColorIO does not have and a child without `pivot`. The op contents and the pixels
match bit for bit.

## The Gamma node in a CLF/CTF file

`<Gamma style="...">` with `<GammaParams gamma="2.2"/>` children is the CLF 3.0
name of the older `Exponent` node; tocio reads both with one handler, and each takes
the value in `gamma` or `exponent`, as OpenColorIO does. The styles are
`basic{,Mirror,PassThru}{Fwd,Rev}` and `monCurve{,Mirror}{Fwd,Rev}`, compared without
case. The result is the exponent op (basic) or the exp-linear op (monCurve) the YAML
`ExponentTransform` / `ExponentWithLinearTransform` also builds, so every backend runs
it unchanged.

OpenColorIO's `GammaOpData::validateParameters()` bounds the parameters, and tocio
follows it: basic gamma in [0.01, 100], monCurve gamma in [1, 10] and offset in
[0, 0.9]. A parameter element needs `gamma`; an `offset` is illegal on a basic style
and required on a monCurve style. A node with no parameter element (or a self-closing
one) is the identity form of the style: basic clamps negatives, monCurve passes them
through its linear segment. A style name OpenColorIO does not have is UNSUPPORTED;
everything else that OpenColorIO refuses is a parse error.

`scripts/gen_clf_gamma_golden.py` writes `tests/golden/clf_gamma_golden.h`:
twelve CLF fixtures (both directions, mirror and pass-through, a per-channel node,
the `exponent` attribute name, the two identity forms, and a node after a matrix)
with what OpenColorIO 2.5.2 makes of four pixels each (two of them negative);
`make tocio-test` compares within 2e-3.

`Tocio/Clf.lean` models both nodes (`clfGammaLike`), so `make tocio-clf-diff` covers
them too: the vectors carry every style, the attribute names, the identity forms and
the refusals. The op contents and the pixels match bit for bit.

## The GradingPrimary node in a CLF/CTF file

`<GradingPrimary style="linear|video|log" ...>` (each with an optional `Rev`
suffix) reads the Brightness, Contrast, Gamma, Offset, Exposure, Lift, Gain,
Saturation, Pivot and Clamp children and calls the same
`toc_lower_grading_primary_values` builder as the YAML
`GradingPrimaryTransform`, so every backend runs the resulting affine/power/
clamp ops. `scripts/gen_clf_gp_golden.py` writes
`tests/golden/clf_gp_golden.h` with OpenColorIO 2.5.2's answers for eight
configs; `make tocio-test` checks them within 2e-3. `lean/Tocio/Clf.lean`
models the node's XML parsing and `lean/Tocio/ProcessorModel.lean` shares
`lowerGradingPrimaryValues` with the YAML path; `make tocio-clf-diff` compares
the lowered op recipes and pixels bit for bit.

`<GradingRGBCurve>` and `<GradingHueCurve>` are also implemented in C and
Lean: `toc_grading.c` exposes `toc_lower_grading_rgb_values` /
`toc_lower_grading_hue_values`, `Tocio.Grading` exposes `lowerRgbValues` /
`lowerHueValues`, and `Tocio.Clf.clfGradingCurve` parses the CLF child
elements (`<Red>`, `<ControlPoints>`, `<Slopes>`, `<HueSat>`, …) into the
shared curve inputs. `scripts/gen_clf_curves_golden.py` writes
`tests/golden/clf_curves_golden.h` with OpenColorIO 2.5.2's answers;
`make tocio-test` checks them within 2e-3 and `make tocio-clf-diff` compares
all lowered ops (including `TOC_OP_CURVE` recipes) and pixels bit for bit.
`<GradingTone>` is also implemented in C and Lean: `toc_lower_grading_tone_values`
/ `Cv.lowerToneValues` are shared with the YAML transform, and `clfGradingTone`
/ `clfToneCtlAttrs` parse the attribute-based `<Blacks>`, `<Shadows>`,
`<Midtones>`, `<Highlights>`, `<Whites>` and `<SContrast>` children.
`scripts/gen_clf_tone_golden.py` writes `tests/golden/clf_tone_golden.h` with
OpenColorIO 2.5.2's answers; `make tocio-test` checks them within 2e-3 and
`make tocio-clf-diff` compares all lowered ops and pixels bit for bit (572
lines). `<Reference path="..."/>` is resolved through the config's file-reader hook
with a recursion cap of 8 (`toc_clf_load_r`, `toc_load_lutfile_r`,
`clf_reader_adapter` in `toc_platform.c`; `resolveClfRefs` / `loadClfFiles`
in `lean/Tocio/Clf.lean`). `scripts/gen_clf_ref_golden.py` writes
`tests/golden/clf_ref_golden.h` with OpenColorIO 2.5.2's answers for a direct
and a nested reference; `make tocio-test` checks them within 2e-3, and
`make tocio-clf-diff` compares authority files (`cfile` records), resolved
ops and pixels bit for bit.

`<LUT1D halfDomain="true">` is implemented as `TOC_OP_LUT1D_HALF` with a
freestanding binary32→binary16 truncation-toward-zero + half→float kernel
(`toc_math.c`), linearly interpolating between the two bracketing half-value
entries as OpenColorIO does (overflow clamped to `0x7bff`, `-0` preserving its
sign bit). `scripts/gen_clf_halfdomain_golden.py` writes
`tests/golden/clf_halfdomain_golden.h` for a 65536-entry analytic table;
`make tocio-test` checks 10 pixels within 2e-6, and `make tocio-clf-diff`
compares all 65536 table entries and pixels bit for bit (578 lines).

`<LUT1D rawHalfs="true">` decodes array entries as unsigned binary16 bit
patterns (`xuints` in `toc_clf.c`, `xbits` in `Tocio/Clf.lean`) through
`toc_half_bits_to_f32` / `halfBitsToF32`; it works both with ordinary LUT1D
and with `halfDomain="true"`. `scripts/gen_clf_rawhalfs_golden.py` writes
`tests/golden/clf_rawhalfs_golden.h`; `make tocio-test` checks 16 pixels
against OpenColorIO 2.5.2, and `make tocio-clf-diff` checks two new vectors
bit-exactly (583 lines with `hueAdjust` vectors). CLF `hueAdjust="dw3"`
(forward, halfDomain, inverse) matches OpenColorIO 2.5.2 via
`tests/golden/clf_hue_golden.h` and the differential vectors. AOT-C, GLSL
and Metal codegens support both `hueAdjust` and `TOC_OP_LUT1D_HALF`; the
x86-64 SSE2 and AArch64 scalar JIT emitters inline `TOC_OP_LUT1D` bit-exactly
with the scalar interpreter (1/3-channel, linear/nearest, out-of-range, NaN/Inf;
`tocio-test` checks 64 configurations), while other LUT ops still use the
helper-call path.

## Known limitations (reported, not failed)

- **ExposureContrast, `style: log`**: OCIO's CPU inverse ignores
  `log_exposure_step`. tocio's inverse uses it and undoes the forward transform, so
  that case is compared forward only.
- **Look alternatives** (`a | b`) try the next option only on a missing *file*
  (`TOC_ERROR_IO`), as OpenColorIO's `BuildLookOps` does; an unknown look name is
  still an error. `scripts/gen_look_alt_golden.py` writes
  `tests/golden/look_alt_golden.h` with OpenColorIO 2.5.2's answers for ten
  configs; `make tocio-test` checks them and `make tocio-proc-diff` checks the
  chosen option bit for bit against the Lean model. A look without a
  `process_space` is applied in the scene reference; OCIO refuses it.
- **`InverseLUT1D` / `InverseLUT3D`** are baked into a forward LUT at load time, so
  the cost is paid once per load. Lean models both bakes. OpenColorIO agreement
  within 2e-3 applies to the reference samples. Singular tables and unreachable
  targets can have no exact inverse.
- **`Gamma` / `Exponent`** styles that OpenColorIO only rejects for old CTF
  versions (`basicMirrorFwd` in a CTF 1.4 file) are accepted: the tocio loader does
  not branch on the file version, and CLF 3.0 takes them.
- **`FixedFunction`** is lowered to the fixed-function op and modelled in
  `lean/Tocio/Clf.lean` for the 23 non-ACES-2.0 names (the name table, the exact
  parameter counts, the defaults and the derived log-curve layouts), so
  `make tocio-clf-diff` covers them bit for bit. For the ACES 2.0 stages the
  Lean models gamut tables and all four gamut-dependent directions. Its
  search fuel limits, ordering and index bounds still need general proofs. The C tests also
  compare selected stages to `tests/golden/clf_ff_golden.h`. The CTF 1.x `ACES` node,
  which names the same styles another way, now lowers to the same fixed-function
  op (with its optional `<ACESParams gamma="...">` child).
- **Numbers** in a transform must be plain decimals: `abc`, `1x` and `[0, ~, 1]` are
  parse errors, as in OCIO. YAML 1.1 special floats (`[+-]?.inf` / `[+-]?.Inf` /
  `[+-]?.INF`, `.nan` / `.NaN` / `.NAN`, with no sign on NaN) are accepted as in
  yaml-cpp; transform-level validation still applies (`±inf` is rejected by
  `ExponentTransform`'s 0.01..100 bounds, NaN by CDL slope/power > 0), and a
  folded CDL op can propagate NaN from an infinite slope into other channels
  where OCIO's optimizer drops a unit saturation step.
  `scripts/gen_special_float_golden.py` writes `tests/golden/special_float_golden.h`
  with OpenColorIO 2.5.2's answers, and `test/v3/processor_vectors.c` checks
  the C and Lean acceptance/op bits. A list of the wrong length is an error, as
  in OCIO.
- **`named_transforms`** are read (name and aliases) and usable as
  `ColorSpaceTransform` endpoints (src forward, dst inverse), as a view's
  `view_transform` or `colorspace`, and via `toc_config_num_named_transforms` /
  `toc_config_named_transform_name`. `scripts/gen_named_transform_golden.py`
  writes `tests/golden/named_transform_golden.h` with OpenColorIO 2.5.2's
  answers. The Lean processor model covers the same four paths.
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
