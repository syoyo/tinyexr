/* Made by scripts/gen_clf_gamma_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
/* The CLF "Gamma" node: each entry is CLF text OpenColorIO reads,
 * with what it makes of four pixels. */
static const float CLF_GAMMA_PIXEL[4][3] = {
    {0.5f, 0.4f, 0.3f},
    {0.2f, 0.6f, 0.9f},
    {1.0f, 0.5f, 0.25f},
    {-0.25f, 0.05f, 1.5f}};
static const struct { const char *clf; float rgb[4][3]; } CLF_GAMMA_GOLDEN[] = {
    /* basicFwd */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicFwd\">\n<GammaParams gamma=\"2.2\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.21764209866523743f, 0.13320805132389069f, 0.07074148207902908f},
     {0.028991229832172394f, 0.32504329085350037f, 0.7931175231933594f},
     {1.000022292137146f, 0.21764209866523743f, 0.047366946935653687f},
     {0.0f, 0.0013731983490288258f, 2.44002366065979f}}},
    /* basicRev */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicRev\">\n<GammaParams gamma=\"2.2\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.7297416925430298f, 0.6593543291091919f, 0.5785351395606995f},
     {0.48115718364715576f, 0.7927936911582947f, 0.9532418251037598f},
     {1.0000066757202148f, 0.7297416925430298f, 0.5325213074684143f},
     {0.0f, 0.2562253773212433f, 1.202377438545227f}}},
    /* monCurveFwd */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"monCurveFwd\">\n<GammaParams gamma=\"2.4\" offset=\"0.055\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.21403686702251434f, 0.1328708678483963f, 0.07323913276195526f},
     {0.03310399502515793f, 0.31855452060699463f, 0.7874181866645813f},
     {1.0000240802764893f, 0.21403686702251434f, 0.05087645351886749f},
     {-0.019345039501786232f, 0.003935934044420719f, 2.5371108055114746f}}},
    /* monCurveRev */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"monCurveRev\">\n<GammaParams gamma=\"2.4\" offset=\"0.055\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.7353580594062805f, 0.6651853919029236f, 0.5838350057601929f},
     {0.48452866077423096f, 0.7977387309074402f, 0.9546913504600525f},
     {1.0000066757202148f, 0.7353580594062805f, 0.5371004343032837f},
     {-3.230802536010742f, 0.2478005588054657f, 1.1941742897033691f}}},
    /* basicMirrorFwd */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicMirrorFwd\">\n<GammaParams gamma=\"2.2\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.21764209866523743f, 0.13320805132389069f, 0.07074148207902908f},
     {0.028991229832172394f, 0.32504329085350037f, 0.7931175231933594f},
     {1.000022292137146f, 0.21764209866523743f, 0.047366946935653687f},
     {-0.047366946935653687f, 0.0013731983490288258f, 2.44002366065979f}}},
    /* basicPassThruFwd */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicPassThruFwd\">\n<GammaParams gamma=\"2.2\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.21764209866523743f, 0.13320805132389069f, 0.07074148207902908f},
     {0.028991229832172394f, 0.32504329085350037f, 0.7931175231933594f},
     {1.000022292137146f, 0.21764209866523743f, 0.047366946935653687f},
     {-0.25f, 0.0013731983490288258f, 2.44002366065979f}}},
    /* monCurveMirrorFwd */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"monCurveMirrorFwd\">\n<GammaParams gamma=\"2.4\" offset=\"0.055\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.21403686702251434f, 0.1328708678483963f, 0.07323913276195526f},
     {0.03310399502515793f, 0.31855452060699463f, 0.7874181866645813f},
     {1.0000240802764893f, 0.21403686702251434f, 0.05087645351886749f},
     {-0.05087645351886749f, 0.003935934044420719f, 2.5371108055114746f}}},
    /* per channel */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicFwd\">\n<GammaParams gamma=\"2.2\" channel=\"R\"/>\n<GammaParams gamma=\"1.8\" channel=\"G\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.21764209866523743f, 0.19217926263809204f, 0.3000029921531677f},
     {0.028991229832172394f, 0.3987286388874054f, 0.9000066518783569f},
     {1.000022292137146f, 0.2871793210506439f, 0.2500028908252716f},
     {0.0f, 0.004551411140710115f, 1.4999842643737793f}}},
    /* exponent attribute */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicFwd\">\n<GammaParams exponent=\"2.2\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.21764209866523743f, 0.13320805132389069f, 0.07074148207902908f},
     {0.028991229832172394f, 0.32504329085350037f, 0.7931175231933594f},
     {1.000022292137146f, 0.21764209866523743f, 0.047366946935653687f},
     {0.0f, 0.0013731983490288258f, 2.44002366065979f}}},
    /* no params element */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicFwd\">\n</Gamma>\n</ProcessList>\n",
     {
     {0.5f, 0.4000000059604645f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0f, 0.5f, 0.25f},
     {0.0f, 0.05000000074505806f, 1.5f}}},
    /* self closing */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"monCurveFwd\"/>\n</ProcessList>\n",
     {
     {0.5f, 0.4000000059604645f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0f, 0.5f, 0.25f},
     {-0.25f, 0.05000000074505806f, 1.5f}}},
    /* after a matrix */
    {"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ProcessList compCLFversion=\"3.0\" id=\"gen\" name=\"gen\">\n<Matrix inBitDepth=\"32f\" outBitDepth=\"32f\">\n<Array dim=\"3 4\">1.5 0 0 0 0 0.5 0 0 0 0 2 0</Array>\n</Matrix>\n<Gamma inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"basicFwd\">\n<GammaParams gamma=\"2.2\"/>\n</Gamma>\n</ProcessList>\n",
     {
     {0.5310382843017578f, 0.028991229832172394f, 0.32504329085350037f},
     {0.07074148207902908f, 0.07074148207902908f, 3.644228935241699f},
     {2.44002366065979f, 0.047366946935653687f, 0.21764209866523743f},
     {0.0f, 0.0002988603664562106f, 11.211372375488281f}}},
};
