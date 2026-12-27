/* Made by scripts/gen_clf_ec_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
/* The CLF "ExposureContrast" node: each entry is CTF text OpenColorIO
 * reads, with what it makes of four pixels. */
static const float CLF_EC_PIXEL[4][3] = {
    {0.5f, 0.4f, 0.3f},
    {0.2f, 0.6f, 0.9f},
    {1.0f, 0.5f, 0.25f},
    {0.05f, 0.1f, 0.15f}};
static const struct { const char *ctf; float rgb[4][3]; } CLF_EC_GOLDEN[] = {
    /* linear exposure */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linear\">\n<ECParams exposure=\"1.5\" contrast=\"1\" pivot=\"0.18\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {1.4142135381698608f, 1.1313709020614624f, 0.8485281467437744f},
     {0.5656854510307312f, 1.6970562934875488f, 2.545584201812744f},
     {2.8284270763397217f, 1.4142135381698608f, 0.7071067690849304f},
     {0.1414213627576828f, 0.2828427255153656f, 0.4242640733718872f}}},
    /* linear contrast */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linear\">\n<ECParams exposure=\"0\" contrast=\"1.2\" pivot=\"0.18\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {0.6133486032485962f, 0.4692634344100952f, 0.33227309584617615f},
     {0.2042582929134369f, 0.7633593082427979f, 1.2417699098587036f},
     {1.4091055393218994f, 0.6133486032485962f, 0.26697495579719543f},
     {0.03869972378015518f, 0.08890852332115173f, 0.1446295827627182f}}},
    /* linear both */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linear\">\n<ECParams exposure=\"-1.5\" contrast=\"0.8\" gamma=\"1.1\" pivot=\"0.18\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {0.1771596372127533f, 0.1455739587545395f, 0.11301687359809875f},
     {0.07910040020942688f, 0.20799309015274048f, 0.2971727252006531f},
     {0.3260410726070404f, 0.1771596372127533f, 0.09626256674528122f},
     {0.023354176431894302f, 0.0429806187748909f, 0.06140957027673721f}}},
    /* linearRev */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linearRev\">\n<ECParams exposure=\"-1.5\" contrast=\"0.8\" gamma=\"1.1\" pivot=\"0.18\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {1.6256093978881836f, 1.2615187168121338f, 0.9097499251365662f},
     {0.5738690495491028f, 1.999865174293518f, 3.1703317165374756f},
     {3.573528289794922f, 1.6256093978881836f, 0.7394979000091553f},
     {0.11875584721565247f, 0.261055588722229f, 0.41384801268577576f}}},
    /* linear other pivot */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linear\">\n<ECParams exposure=\"0.5\" contrast=\"1.6\" pivot=\"0.4\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {0.995283305644989f, 0.6964341998100281f, 0.4395166337490082f},
     {0.2297375202178955f, 1.3323662281036377f, 2.549025058746338f},
     {3.017134666442871f, 0.995283305644989f, 0.3283196985721588f},
     {0.02499968744814396f, 0.07578489929437637f, 0.14498645067214966f}}},
    /* video */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"1.6\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"video\">\n<ECParams exposure=\"1\" contrast=\"1.2\" pivot=\"0.18\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {0.827083170413971f, 0.6327824592590332f, 0.4480559825897217f},
     {0.2754349708557129f, 1.029363989830017f, 1.6744850873947144f},
     {1.9001474380493164f, 0.827083170413971f, 0.36001065373420715f},
     {0.05218505859375f, 0.11989039927721024f, 0.19502727687358856f}}},
    /* videoRev */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"1.6\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"videoRev\">\n<ECParams exposure=\"1\" contrast=\"1.2\" pivot=\"0.18\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {0.3287171423435211f, 0.27293500304222107f, 0.21475398540496826f},
     {0.15317967534065247f, 0.3826485574245453f, 0.5364699363708496f},
     {0.5857046842575073f, 0.3287171423435211f, 0.18448583781719208f},
     {0.04824850335717201f, 0.08596937358379364f, 0.12052711099386215f}}},
    /* log */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"1.6\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"log\">\n<ECParams exposure=\"0.5\" contrast=\"1.3\" pivot=\"0.18\" logExposureStep=\"0.088\" logMidGray=\"0.435\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {0.57669997215271f, 0.44669997692108154f, 0.3167000114917755f},
     {0.1866999864578247f, 0.7067000269889832f, 1.0966999530792236f},
     {1.226699948310852f, 0.57669997215271f, 0.2516999840736389f},
     {-0.00830000638961792f, 0.05669999122619629f, 0.12170000374317169f}}},
    /* logRev */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"1.6\">\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"logRev\">\n<ECParams exposure=\"0.5\" contrast=\"1.3\" pivot=\"0.18\" logExposureStep=\"0.088\" logMidGray=\"0.435\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {0.4410000145435333f, 0.3640769422054291f, 0.28715386986732483f},
     {0.2102307826280594f, 0.51792311668396f, 0.7486923336982727f},
     {0.825615406036377f, 0.4410000145435333f, 0.2486923187971115f},
     {0.09484615921974182f, 0.13330769538879395f, 0.17176924645900726f}}},
    /* after a matrix */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<Matrix inBitDepth=\"32f\" outBitDepth=\"32f\">\n<Array dim=\"3 4\">1 0 0 0 0 1 0 0 0 0 1 0</Array>\n</Matrix>\n<ExposureContrast inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"linear\">\n<ECParams exposure=\"1\" contrast=\"1.4\" pivot=\"0.18\"/>\n</ExposureContrast>\n</ProcessList>\n",
     {
     {1.9855858087539673f, 1.4528318643569946f, 0.9711957573890686f},
     {0.5505185127258301f, 2.563002347946167f, 4.521437644958496f},
     {5.2400031089782715f, 1.9855858087539673f, 0.7523943185806274f},
     {0.07904774695634842f, 0.20860819518566132f, 0.3680136799812317f}}},
};
