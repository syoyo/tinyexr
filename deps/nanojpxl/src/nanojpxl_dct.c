/*
 * nanojpxl - discrete cosine transforms.
 *
 * Cut from jxldec (MIT, see LICENSE): SIMD paths removed, allocation from the
 * decoder's arena, no libc or libm.
 *
 * Copyright (c) 2026 Krzysztof Kowalczyk (jxldec)
 * Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: MIT
 */
#include "nanojpxl_vardct.h"

/* SSE2 is baseline on x64. -DJXL_DCT_FORCE_SCALAR builds the scalar path
   alone, so the "bit-identical" claim can be checked by diffing the two
   builds' output rather than taken on trust. */



#define NJ_SQRT2 1.4142135623730951f

/* 1 / (2 nj_cos((2k+1)pi/(2n))) for k < n/2, tabulated for n = 4..32 and
   computed on demand for the larger sizes. */
static const float sec_half_4[2] = {0.541196100146197f, 1.3065629648763764f};
static const float sec_half_8[4] = {
    0.5097955791041592f, 0.6013448869350453f, 0.8999762231364156f,
    2.5629154477415055f
};
static const float sec_half_16[8] = {
    0.5024192861881557f, 0.5224986149396889f, 0.5669440348163577f,
    0.6468217833599901f, 0.7881546234512502f, 1.060677685990347f,
    1.7224470982383342f, 5.101148618689155f
};
static const float sec_half_32[16] = {
    0.5006029982351963f, 0.5054709598975436f, 0.5154473099226246f,
    0.5310425910897841f, 0.5531038960344445f, 0.5829349682061339f,
    0.6225041230356648f, 0.6748083414550057f, 0.7445362710022984f,
    0.8393496454155268f, 0.9725682378619608f, 1.1694399334328847f,
    1.4841646163141662f, 2.057781009953411f, 3.407608418468719f,
    10.190008123548033f
};

/* Half-tables for n = 64, 128 and 256: (float)(1 / (2 nj_cos((2k+1) pi / 2n))),
   k < n/2. Precomputed rather than filled in on first use, so there is no
   shared mutable state for two contexts on two threads to race on. */
static const float sec_half_big[32 + 64 + 128] = {
    /* n = 64 */
    0.500150621f, 0.501358449f, 0.50378871f, 0.507471144f,
    0.51245147f, 0.518792689f, 0.526577294f, 0.535909832f,
    0.546920419f, 0.559769809f, 0.574655175f, 0.591818511f,
    0.611557364f, 0.634238958f, 0.660319805f, 0.690372109f,
    0.725120544f, 0.765494168f, 0.812702119f, 0.868344724f,
    0.934583604f, 1.01440823f, 1.11207163f, 1.23383272f,
    1.38929391f, 1.59397233f, 1.87467599f, 2.28205013f,
    2.9246285f, 4.08461094f, 6.79675055f, 20.3738785f,
    /* n = 128 */
    0.50003767f, 0.500339031f, 0.500942707f, 0.501850545f,
    0.503065169f, 0.504590452f, 0.506430984f, 0.508592427f,
    0.511081576f, 0.5139063f, 0.517075658f, 0.520599842f,
    0.524490535f, 0.528760731f, 0.533424914f, 0.538499415f,
    0.544002235f, 0.549953401f, 0.556374967f, 0.563291669f,
    0.570730567f, 0.578721881f, 0.58729893f, 0.596498787f,
    0.606362462f, 0.61693573f, 0.628269434f, 0.640420318f,
    0.65345192f, 0.667435229f, 0.682450116f, 0.698586643f,
    0.715946436f, 0.73464483f, 0.754812956f, 0.776600659f,
    0.800179899f, 0.825748801f, 0.853536725f, 0.883810997f,
    0.916884422f, 0.953125894f, 0.99297297f, 1.03694904f,
    1.08568501f, 1.13994873f, 1.20068324f, 1.26906121f,
    1.34655762f, 1.43505514f, 1.5369941f, 1.65559649f,
    1.79520524f, 1.96181786f, 2.16395783f, 2.41416001f,
    2.73164511f, 3.14746213f, 3.71524262f, 4.53629112f,
    5.82768822f, 8.15384865f, 13.5842905f, 40.7446899f,
    /* n = 256 */
    0.500009418f, 0.500084698f, 0.500235379f, 0.500461578f,
    0.500763357f, 0.501141071f, 0.501594901f, 0.502125263f,
    0.502732575f, 0.503417194f, 0.504179776f, 0.505020797f,
    0.505940974f, 0.506940961f, 0.508021593f, 0.509183705f,
    0.51042819f, 0.511756003f, 0.513168216f, 0.514665961f,
    0.516250491f, 0.517922997f, 0.519684911f, 0.521537721f,
    0.5234828f, 0.525521934f, 0.527656794f, 0.529889226f,
    0.532221079f, 0.534654438f, 0.537191391f, 0.539834261f,
    0.542585313f, 0.545447171f, 0.548422396f, 0.551513731f,
    0.554724157f, 0.558056712f, 0.561514676f, 0.565101326f,
    0.568820298f, 0.572675407f, 0.576670527f, 0.580809832f,
    0.58509779f, 0.589538991f, 0.594138265f, 0.598900735f,
    0.603831887f, 0.608937383f, 0.614223182f, 0.619695723f,
    0.625361741f, 0.631228209f, 0.637302637f, 0.643593013f,
    0.650107682f, 0.656855524f, 0.663845956f, 0.671088874f,
    0.678594947f, 0.68637532f, 0.694442034f, 0.702807665f,
    0.711485744f, 0.720490694f, 0.729837835f, 0.739543557f,
    0.749625266f, 0.760101736f, 0.770992875f, 0.782320261f,
    0.794106781f, 0.806377232f, 0.819158077f, 0.832477987f,
    0.846367836f, 0.860860825f, 0.875993133f, 0.891803563f,
    0.908334553f, 0.925632f, 0.943745911f, 0.962730765f,
    0.982646167f, 1.00355732f, 1.02553546f, 1.04865944f,
    1.07301545f, 1.09869921f, 1.12581646f, 1.15448427f,
    1.18483341f, 1.21700943f, 1.25117552f, 1.28751481f,
    1.32623386f, 1.36756623f, 1.41177726f, 1.45916927f,
    1.51008904f, 1.56493533f, 1.62416947f, 1.6883285f,
    1.75804067f, 1.83404565f, 1.91722119f, 2.00861621f,
    2.10949445f, 2.22139382f, 2.34620261f, 2.48626781f,
    2.64454198f, 2.82479143f, 3.03189945f, 3.27231169f,
    3.55471539f, 3.8911078f, 4.29853773f, 4.80207586f,
    5.440166f, 6.27490854f, 7.41356659f, 9.05875111f,
    11.6446276f, 16.300024f, 27.1639786f, 81.4878387f
};

static const float *sec_half(int n) {
    switch (n) {
        /* Every caller handles n <= 8 itself, so these two never run -- but
           without them sec_half_4 is referenced only from the x86 kernels,
           and a build for anything else (arm64) fails on an unused variable
           under -Werror. */
        case 4: return sec_half_4;
        case 8: return sec_half_8;
        case 16: return sec_half_16;
        case 32: return sec_half_32;
        default: break;
    }
    if (n == 64) return sec_half_big;
    if (n == 128) return sec_half_big + 32;
    return sec_half_big + 32 + 64;
}

/* Precomputed for c = 0..31, b = 256. */
static const float nj_scale_f_tbl[32] = {
    1.0000000000000000f, 0.9996047255830407f, 0.9984194528776054f,
    0.9964458326264695f, 0.9936866130906366f, 0.9901456355893141f,
    0.9858278282666936f, 0.9807391980963174f, 0.9748868211368796f,
    0.9682788310563117f, 0.9609244059440204f, 0.9528337534340876f,
    0.9440180941651672f, 0.9344896436056892f, 0.9242615922757944f,
    0.9133480844001980f, 0.9017641950288744f, 0.8895259056651056f,
    0.8766500784429904f, 0.8631544288990163f, 0.8490574973847023f,
    0.8343786191696513f, 0.8191378932865928f, 0.8033561501721485f,
    0.7870549181591013f, 0.7702563888779096f, 0.7529833816270532f,
    0.7352593067735488f, 0.7171081282466044f, 0.6985543251889097f,
    0.6796228528314652f, 0.6603391026591464f
};

float nj_scale_f(int c, int logb) {
    return nj_scale_f_tbl[(c << logb) & 31];
}

static void dct4(const float in[4], float out[4], int inverse) {
    const float sec0 = 0.5411961f, sec1 = 1.306563f;
    if (!inverse) {
        float sum03 = in[0] + in[3];
        float sum12 = in[1] + in[2];
        float tmp0 = (in[0] - in[3]) * sec0;
        float tmp1 = (in[1] - in[2]) * sec1;
        float out0 = (tmp0 + tmp1) / 4.0f;
        float out1 = (tmp0 - tmp1) / 4.0f;
        out[0] = (sum03 + sum12) / 4.0f;
        out[1] = out0 * NJ_SQRT2 + out1;
        out[2] = (sum03 - sum12) / 4.0f;
        out[3] = out1;
    } else {
        float tmp0 = in[1] * NJ_SQRT2;
        float tmp1 = in[1] + in[3];
        float out0 = (tmp0 + tmp1) * sec0;
        float out1 = (tmp0 - tmp1) * sec1;
        float sum02 = in[0] + in[2];
        float sub02 = in[0] - in[2];
        out[0] = sum02 + out0;
        out[1] = sub02 + out1;
        out[2] = sub02 - out1;
        out[3] = sum02 - out0;
    }
}

/* In-place 1D DCT over n samples; scratch must hold n floats. */
static void dct_1d(float *io, int n, float *scratch, int inverse) {
    int i;
    if (n <= 1) return;
    if (n == 2) {
        float t0 = io[0] + io[1];
        float t1 = io[0] - io[1];
        if (!inverse) { io[0] = t0 / 2.0f; io[1] = t1 / 2.0f; }
        else { io[0] = t0; io[1] = t1; }
        return;
    }
    if (n == 4) {
        float in[4], out[4];
        nj_memcpy(in, io, sizeof(in));
        dct4(in, out, inverse);
        nj_memcpy(io, out, sizeof(out));
        return;
    }
    if (n == 8) {
        const float *sec = sec_half_8;
        float in0[4], in1[4], out0[4], out1[4];
        if (!inverse) {
            for (i = 0; i < 4; i++) {
                in0[i] = (io[i] + io[7 - i]) / 2.0f;
                in1[i] = (io[i] - io[7 - i]) * sec[i] / 2.0f;
            }
            dct4(in0, out0, 0);
            dct4(in1, out1, 0);
            for (i = 0; i < 4; i++) io[i * 2] = out0[i];
            out1[0] *= NJ_SQRT2;
            for (i = 0; i < 3; i++) io[i * 2 + 1] = out1[i] + out1[i + 1];
            io[7] = out1[3];
        } else {
            in0[0] = io[0]; in0[1] = io[2]; in0[2] = io[4]; in0[3] = io[6];
            in1[0] = io[1] * NJ_SQRT2;
            in1[1] = io[3] + io[1];
            in1[2] = io[5] + io[3];
            in1[3] = io[7] + io[5];
            dct4(in0, out0, 1);
            dct4(in1, out1, 1);
            for (i = 0; i < 4; i++) {
                float r = out1[i] * sec[i];
                io[i] = out0[i] + r;
                io[7 - i] = out0[i] - r;
            }
        }
        return;
    }

    {
        const float *sec = sec_half(n);
        int half = n / 2;
        float *in0 = scratch;
        float *in1 = scratch + half;
        if (!inverse) {
            for (i = 0; i < half; i++) {
                in0[i] = (io[i] + io[n - i - 1]) / 2.0f;
                in1[i] = (io[i] - io[n - i - 1]) / 2.0f;
            }
            for (i = 0; i < half; i++) in1[i] *= sec[i];
            dct_1d(in0, half, io, 0);
            dct_1d(in1, half, io + half, 0);
            in1[0] *= NJ_SQRT2;
            for (i = 0; i < half - 1; i++) in1[i] += in1[i + 1];
            for (i = 0; i < half; i++) io[i * 2] = in0[i];
            for (i = 0; i < half; i++) io[i * 2 + 1] = in1[i];
        } else {
            for (i = 0; i < half; i++) {
                in0[i] = io[i * 2];
                in1[i] = io[i * 2 + 1];
            }
            for (i = 1; i < half; i++) in1[half - i] += in1[half - i - 1];
            in1[0] *= NJ_SQRT2;
            dct_1d(in0, half, io, 1);
            dct_1d(in1, half, io + half, 1);
            for (i = 0; i < half; i++) in1[i] *= sec[i];
            for (i = 0; i < half; i++) {
                float a = scratch[i];
                float b = scratch[i + half];
                io[i] = a + b;
                io[n - i - 1] = a - b;
            }
        }
    }
}

/* 2D DCT over a w x h block with the given row stride (in floats). */

/* Declared for the batched VarDCT path in decode.c, which is compiled out
   together with this kernel (NJ_HAVE_BATCH_DCT8), so this is never called. */
/* `nz_rows` is how many leading rows can hold a nonzero coefficient. The row
   pass of an all-zero row leaves it zero, so those rows are skipped; a block
   that received no HF coefficients has only its LF corner filled in, an
   eighth of its rows. */
static void dct_2d_rows(float *data, size_t stride, int w, int h, int inverse,
                        int nz_rows) {
    float mul = inverse ? 1.0f : 0.5f;
    float scratch[256];
    float col[256];
    int x, y;

    if (w * h <= 1) return;

    if (w == 2 && h == 1) {
        float v0 = data[0], v1 = data[1];
        data[0] = (v0 + v1) * mul;
        data[1] = (v0 - v1) * mul;
        return;
    }
    if (w == 1 && h == 2) {
        float v0 = data[0], v1 = data[stride];
        data[0] = (v0 + v1) * mul;
        data[stride] = (v0 - v1) * mul;
        return;
    }
    if (w == 2 && h == 2) {
        float v00 = data[0], v01 = data[1];
        float v10 = data[stride], v11 = data[stride + 1];
        data[0] = (v00 + v01 + v10 + v11) * mul * mul;
        data[1] = (v00 - v01 + v10 - v11) * mul * mul;
        data[stride] = (v00 + v01 - v10 - v11) * mul * mul;
        data[stride + 1] = (v00 - v01 - v10 + v11) * mul * mul;
        return;
    }

    if (h == 1) {
        dct_1d(data, w, scratch, inverse);
        return;
    }
    if (w == 1) {
        for (y = 0; y < h; y++) col[y] = data[(size_t)y * stride];
        dct_1d(col, h, scratch, inverse);
        for (y = 0; y < h; y++) data[(size_t)y * stride] = col[y];
        return;
    }

    if (h == 2) {
        /* Vertical butterfly first, then the two rows. */
        float *row0 = data;
        float *row1 = data + stride;
        for (x = 0; x < w; x++) {
            float v0 = row0[x], v1 = row1[x];
            row0[x] = (v0 + v1) * mul;
            row1[x] = (v0 - v1) * mul;
        }
        dct_1d(row0, w, scratch, inverse);
        dct_1d(row1, w, scratch, inverse);
        return;
    }

    y = 0;
    for (; y < h && y < nz_rows; y++)
        dct_1d(data + (size_t)y * stride, w, scratch, inverse);
    x = 0;
    for (; x < w; x++) {
        for (y = 0; y < h; y++) col[y] = data[(size_t)y * stride + x];
        dct_1d(col, h, scratch, inverse);
        for (y = 0; y < h; y++) data[(size_t)y * stride + x] = col[y];
    }
}

void nj_dct_2d(float *data, size_t stride, int w, int h, int inverse) {
    dct_2d_rows(data, stride, w, h, inverse, h);
}

void nj_idct_2d_lf_only(float *data, size_t stride, int w, int h) {
    dct_2d_rows(data, stride, w, h, 1, h / 8);
}
