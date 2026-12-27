/* Made by scripts/gen_clf_ff_golden.py with OpenColorIO 2.5.2; do not edit.
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause */
/* The CLF "FixedFunction" node: each entry is CTF text OpenColorIO reads,
 * with what it makes of four pixels. */
static const float CLF_FF_PIXEL[4][3] = {
    {0.5f, 0.4f, 0.3f},
    {0.2f, 0.6f, 0.9f},
    {1.0f, 0.5f, 0.25f},
    {0.05f, 0.1f, 0.15f}};
static const struct { const char *ctf; float rgb[4][3]; } CLF_FF_GOLDEN[] = {
    /* legacy ACES redmod */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<ACES inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"RedMod03Rev\"/>\n</ProcessList>\n",
     {
     {0.5073145627975464f, 0.40365728735923767f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0699729919433594f, 0.5233243703842163f, 0.25f},
     {0.05000000074505806f, 0.10000000149011612f, 0.15000000596046448f}}},
    /* legacy Function hsv */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<Function inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"HSV_TO_RGB\"/>\n</ProcessList>\n",
     {
     {0.18000000715255737f, 0.30000001192092896f, 0.30000001192092896f},
     {0.7919999361038208f, 0.8999999761581421f, 0.35999995470046997f},
     {0.25f, 0.125f, 0.125f},
     {0.15000000596046448f, 0.13950000703334808f, 0.13500000536441803f}}},
    /* legacy ACES surround */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<ACES inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"Surround\"><ACESParams gamma=\"1.2\"/></ACES>\n</ProcessList>\n",
     {
     {0.42042654752731323f, 0.3363412320613861f, 0.25225594639778137f},
     {0.17498640716075897f, 0.5249592661857605f, 0.7874388098716736f},
     {0.9077998995780945f, 0.45389994978904724f, 0.22694997489452362f},
     {0.03087836317718029f, 0.06175672635436058f, 0.09263508766889572f}}},
    /* canonical surround */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"Surround\" params=\"1.2\"/>\n</ProcessList>\n",
     {
     {0.42042654752731323f, 0.3363412320613861f, 0.25225594639778137f},
     {0.17498640716075897f, 0.5249592661857605f, 0.7874388098716736f},
     {0.9077998995780945f, 0.45389994978904724f, 0.22694997489452362f},
     {0.03087836317718029f, 0.06175672635436058f, 0.09263508766889572f}}},
    /* redmod03 fwd */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"RedMod03Fwd\"/>\n</ProcessList>\n",
     {
     {0.4929499924182892f, 0.39647501707077026f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {0.9361274242401123f, 0.4787091612815857f, 0.25f},
     {0.05000000074505806f, 0.10000000149011612f, 0.15000000596046448f}}},
    /* redmod03 rev */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"RedMod03Rev\"/>\n</ProcessList>\n",
     {
     {0.5073145627975464f, 0.40365728735923767f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0699729919433594f, 0.5233243703842163f, 0.25f},
     {0.05000000074505806f, 0.10000000149011612f, 0.15000000596046448f}}},
    /* redmod10 fwd */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"RedMod10Fwd\"/>\n</ProcessList>\n",
     {
     {0.48844146728515625f, 0.4000000059604645f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {0.9141834378242493f, 0.5f, 0.25f},
     {0.05000000074505806f, 0.10000000149011612f, 0.15000000596046448f}}},
    /* glow03 fwd */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"Glow03Fwd\"/>\n</ProcessList>\n",
     {
     {0.5f, 0.4000000059604645f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0f, 0.5f, 0.25f},
     {0.0505821518599987f, 0.1011643037199974f, 0.151746466755867f}}},
    /* glow10 rev */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"Glow10Rev\"/>\n</ProcessList>\n",
     {
     {0.5f, 0.4000000059604645f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0f, 0.5f, 0.25f},
     {0.04992383345961571f, 0.09984766691923141f, 0.14977151155471802f}}},
    /* darktodim10 */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"DarkToDim10\"/>\n</ProcessList>\n",
     {
     {0.5082231163978577f, 0.40657851099967957f, 0.3049338757991791f},
     {0.2025824636220932f, 0.6077473759651184f, 0.9116210341453552f},
     {1.008993148803711f, 0.5044965744018555f, 0.25224828720092773f},
     {0.05233832076191902f, 0.10467664152383804f, 0.15701496601104736f}}},
    /* dimtodark10 */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"DimToDark10\"/>\n</ProcessList>\n",
     {
     {0.49175533652305603f, 0.3934042751789093f, 0.2950532138347626f},
     {0.19740165770053864f, 0.5922049880027771f, 0.8883074522018433f},
     {0.9909160137176514f, 0.4954580068588257f, 0.24772900342941284f},
     {0.04772410914301872f, 0.09544821828603745f, 0.14317232370376587f}}},
    /* gamutcomp13 fwd */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"GamutComp13Fwd\" params=\"1.147 1.264 1.312 0.815 0.803 0.88 1.2\"/>\n</ProcessList>\n",
     {
     {0.5f, 0.4000000059604645f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0f, 0.5f, 0.25f},
     {0.05000000074505806f, 0.10000000149011612f, 0.15000000596046448f}}},
    /* gamutcomp13 rev */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"GamutComp13Rev\" params=\"1.147 1.264 1.312 0.815 0.803 0.88 1.2\"/>\n</ProcessList>\n",
     {
     {0.5f, 0.4000000059604645f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {1.0f, 0.5f, 0.25f},
     {0.05000000074505806f, 0.10000000149011612f, 0.15000000596046448f}}},
    /* rec2100 surround fwd */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"Rec2100SurroundFwd\" params=\"0.78\"/>\n</ProcessList>\n",
     {
     {0.6050313115119934f, 0.4840250611305237f, 0.36301881074905396f},
     {0.23166382312774658f, 0.6949914693832397f, 1.0424871444702148f},
     {1.1122716665267944f, 0.5561358332633972f, 0.2780679166316986f},
     {0.08496055006980896f, 0.16992110013961792f, 0.2548816502094269f}}},
    /* surround (older name) */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"Surround\" params=\"0.78\"/>\n</ProcessList>\n",
     {
     {0.6050313115119934f, 0.4840250611305237f, 0.36301881074905396f},
     {0.23166382312774658f, 0.6949914693832397f, 1.0424871444702148f},
     {1.1122716665267944f, 0.5561358332633972f, 0.2780679166316986f},
     {0.08496055006980896f, 0.16992110013961792f, 0.2548816502094269f}}},
    /* rgb to hsv */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"RGB_TO_HSV\"/>\n</ProcessList>\n",
     {
     {0.0833333358168602f, 0.3999999761581421f, 0.5f},
     {0.5714285373687744f, 0.7777777910232544f, 0.8999999761581421f},
     {0.055555559694767f, 0.75f, 1.0f},
     {0.5833333730697632f, 0.6666666865348816f, 0.15000000596046448f}}},
    /* hsv to rgb */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"HSV_TO_RGB\"/>\n</ProcessList>\n",
     {
     {0.18000000715255737f, 0.30000001192092896f, 0.30000001192092896f},
     {0.7919999361038208f, 0.8999999761581421f, 0.35999995470046997f},
     {0.25f, 0.125f, 0.125f},
     {0.15000000596046448f, 0.13950000703334808f, 0.13500000536441803f}}},
    /* xyz to xyy */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"XYZ_TO_xyY\"/>\n</ProcessList>\n",
     {
     {0.4166666567325592f, 0.3333333432674408f, 0.4000000059604645f},
     {0.11764705181121826f, 0.3529411554336548f, 0.6000000238418579f},
     {0.5714285969734192f, 0.2857142984867096f, 0.5f},
     {0.1666666716337204f, 0.3333333432674408f, 0.10000000149011612f}}},
    /* xyy to xyz */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"xyY_TO_XYZ\"/>\n</ProcessList>\n",
     {
     {0.375f, 0.30000001192092896f, 0.07499999552965164f},
     {0.29999998211860657f, 0.8999999761581421f, 0.2999999523162842f},
     {0.5f, 0.25f, -0.25f},
     {0.07500000298023224f, 0.15000000596046448f, 1.274999976158142f}}},
    /* xyz to uvy */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"XYZ_TO_uvY\"/>\n</ProcessList>\n",
     {
     {0.2702702581882477f, 0.4864864945411682f, 0.4000000059604645f},
     {0.06722689419984818f, 0.4537815451622009f, 0.6000000238418579f},
     {0.4324324429035187f, 0.4864864945411682f, 0.5f},
     {0.10000000149011612f, 0.45000001788139343f, 0.10000000149011612f}}},
    /* xyz to luv */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"XYZ_TO_LUV\"/>\n</ProcessList>\n",
     {
     {0.694695234298706f, 0.6542106866836548f, 0.1640624701976776f},
     {0.8183819055557251f, -1.389481782913208f, -0.15467391908168793f},
     {0.7606925964355469f, 2.3199844360351562f, 0.17964871227741241f},
     {0.3784242570400238f, -0.48127618432044983f, -0.09012534469366074f}}},
    /* aces 2.0 output transform */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.1\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"ACESOutputTransform20Fwd\" params=\"100 0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0.329\"/>\n</ProcessList>\n",
     {
     {0.36075010895729065f, 0.22692587971687317f, 0.18111063539981842f},
     {-0.007153231650590897f, 0.32705768942832947f, 0.386292427778244f},
     {0.7960058450698853f, 0.25149354338645935f, 0.16463589668273926f},
     {-5.565467290580273e-05f, 0.04448152706027031f, 0.05728444457054138f}}},
    /* aces 2.0 tone scale compress */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.1\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"ToneScaleCompress20Fwd\" params=\"100\"/>\n</ProcessList>\n",
     {
     {0.0025904709473252296f, 0.003909194841980934f, 0.30000001192092896f},
     {0.0003147355164401233f, 0.002055869670584798f, 0.8999999761581421f},
     {0.012762743979692459f, 0.010795866139233112f, 0.25f},
     {1.2974820492672734e-05f, 6.729673623340204e-05f, 0.15000000596046448f}}},
    /* aces 2.0 rgb to jmh */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.1\">\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"RGB_TO_JMh_20\" params=\"0.64 0.33 0.3 0.6 0.15 0.06 0.3127 0.329\"/>\n</ProcessList>\n",
     {
     {65.77584838867188f, 7.895136833190918f, 65.4949951171875f},
     {76.27867126464844f, 20.463966369628906f, 229.64480590820312f},
     {77.11583709716797f, 25.16080665588379f, 51.7225341796875f},
     {33.56370162963867f, 8.242426872253418f, 237.9383544921875f}}},
    /* after a matrix */
    {"<ProcessList id=\"gen\" name=\"gen\" version=\"2.0\">\n<Matrix inBitDepth=\"32f\" outBitDepth=\"32f\">\n<Array dim=\"3 4\">1 0 0 0 0 1 0 0 0 0 1 0</Array>\n</Matrix>\n<FixedFunction inBitDepth=\"32f\" outBitDepth=\"32f\" style=\"RedMod03Fwd\"/>\n</ProcessList>\n",
     {
     {0.4929499924182892f, 0.39647501707077026f, 0.30000001192092896f},
     {0.20000000298023224f, 0.6000000238418579f, 0.8999999761581421f},
     {0.9361274242401123f, 0.4787091612815857f, 0.25f},
     {0.05000000074505806f, 0.10000000149011612f, 0.15000000596046448f}}},
};
