# ColorChecker Classic spectral images

These images contain estimated reflectances from [the source CSV](EstimatedReflectanceColorcheckerClassic2018_20201027.csv), described by the provider as an X-Rite ColorChecker Classic 2018 measured with a CS-2000 Spectroradiometer. The CSV measurement was performed by Light Transport Entertainment, Inc. in October 2020 using a CS-2000 Spectroradiometer and a halogen lamp. The CSV itself does not document the measurement geometry, lamp spectrum, calibration, uncertainty, or estimation procedure; the measurement attribution and equipment details are supplied with this dataset, not independently verified here. Reflectance is dimensionless.

- `1.DS.exr` through `24.BK.exr`: one 1 × 1 image per patch, in CSV order. Column `0.SD` is not included: it is the reference standard white used for the measurement (reflectance ≈ 0.99, nearly flat across 380–780 nm), not a chart patch.
- `colorchecker_320x224.exr`: 6 × 4 chart with square patches, a black frame and corner registration marks. Its proportions are estimated from [this reference photograph](https://web.tecgraf.puc-rio.br/~mgattass/modvis/t1/t1Color.html); branding and title are omitted. The image was sampled without averaging.
- `colorchecker_320x224.png`: an sRGB visual preview, using approximate CIE matching functions and a 6504 K blackbody illuminant, with white normalization. It is not a calibrated D65 rendering.

Each EXR uses lossless OpenEXR ZIP compression (16-scanline blocks) and has 401 float channels from 380 to 780 nm inclusive, in 1 nm steps, named `T.380,000000nm` through `T.780,000000nm`; the file carries `spectralLayoutVersion = 1.0`. Patch values are the CSV values rounded to float32. In the geometry EXR, the frame is assumed to have zero reflectance and the crosses unit reflectance at all wavelengths; these are geometric aids, not measurements.

## Spectral curves

![Spectral reflectance of the 24 patches and the 0.SD reference white](colorchecker_spectral_curves.png)

`colorchecker_spectral_curves.png` / `.svg`: reflectance (380–780 nm) of each patch in a 6 × 4 grid, plus `0.SD` (reference standard white) as an extra chart. Panel tints are approximate published sRGB patch colors, for orientation only.

## Comparison with the older Ohta / ISO data

X-Rite states that the Classic and SG color formulations changed for charts manufactured from November 2014. [BabelColor](https://babelcolor.com/colorchecker.htm) reports that the change was announced in October 2015 for regulatory and compliance reasons and that many patches have visibly different reference colors. Its [30-chart average](https://babelcolor.com/colorchecker-2.htm) represents earlier charts. A 2018 chart belongs to the later manufacturing period, assuming its stated date is correct.

The [Colour project’s dataset](https://github.com/colour-science/colour/blob/develop/colour/characterisation/datasets/colour_checkers/sds.py) identifies the Ohta spectra as 1997 measurements and states that those data agree with the ISO 17321-1:2012 data. Thus the older reference should not be assumed to describe this 2018 chart exactly. The following examples compare values at matching wavelengths directly, without interpolation. Differences are 2018 estimate minus Ohta, in reflectance units (1.0 = 100%):

| Patch | Wavelength | 2018 estimate | Ohta | Difference |
|---|---:|---:|---:|---:|
| Dark skin | 550 nm | 0.1340 | 0.079 | +0.0550 |
| Dark skin | 650 nm | 0.2227 | 0.188 | +0.0347 |
| Dark skin | 780 nm | 0.2320 | 0.421 | −0.1890 |
| Light skin | 550 nm | 0.2831 | 0.300 | −0.0169 |
| Light skin | 650 nm | 0.5771 | 0.590 | −0.0129 |
| Light skin | 780 nm | 0.6107 | 0.734 | −0.1233 |
| Blue sky | 550 nm | 0.1880 | 0.191 | −0.0030 |
| Blue sky | 650 nm | 0.1525 | 0.118 | +0.0345 |

These are spectral differences, not CIE ΔE color differences. Appearance depends on illumination and observer, and a spectral difference does not necessarily mean an equally obvious visual difference. Reformulation is a plausible contributor, but these examples alone cannot attribute any individual discrepancy to pigment changes: chart variation, aging, measurement geometry and the CSV estimation procedure may also matter. See also [X-Rite’s formulation notice](https://www.xrite.com/en/service-support/new_color_specifications_for_colorchecker_sg_and_classic_charts).
