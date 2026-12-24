// Accelerate.c - the vDSP vector and FFT routines and a few vImage calls in plain C
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <math.h>
#include <string.h>
#include <stdlib.h>

typedef long vDSP_Stride;
typedef unsigned long vDSP_Length;
typedef struct { float real, imag; } DSPComplex;
typedef struct { float *realp, *imagp; } DSPSplitComplex;
typedef struct { unsigned long log2n; } *FFTSetup;

void vDSP_vadd(const float *a, vDSP_Stride ia, const float *b, vDSP_Stride ib, float *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		c[i * ic] = a[i * ia] + b[i * ib];
}

// c = a - b, b comes first
void vDSP_vsub(const float *b, vDSP_Stride ib, const float *a, vDSP_Stride ia, float *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		c[i * ic] = a[i * ia] - b[i * ib];
}

void vDSP_vmul(const float *a, vDSP_Stride ia, const float *b, vDSP_Stride ib, float *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		c[i * ic] = a[i * ia] * b[i * ib];
}

void vDSP_vsadd(const float *a, vDSP_Stride ia, const float *b, float *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		c[i * ic] = a[i * ia] + *b;
}

void vDSP_vsmul(const float *a, vDSP_Stride ia, const float *b, float *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		c[i * ic] = a[i * ia] * *b;
}

void vDSP_vsma(const float *a, vDSP_Stride ia, const float *b, const float *c, vDSP_Stride ic, float *d, vDSP_Stride id,
    vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		d[i * id] = a[i * ia] * *b + c[i * ic];
}

// c = a / b, b comes first
void vDSP_vdiv(const float *b, vDSP_Stride ib, const float *a, vDSP_Stride ia, float *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		c[i * ic] = a[i * ia] / b[i * ib];
}

// d = a * b + c with b and c scalars
void vDSP_vsmsa(const float *a, vDSP_Stride ia, const float *b, const float *c, float *d, vDSP_Stride id, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++)
		d[i * id] = a[i * ia] * *b + *c;
}

void vDSP_maxv(const float *a, vDSP_Stride ia, float *c, vDSP_Length n)
{
	float m = -INFINITY;
	for (vDSP_Length i = 0; i < n; i++)
		if (a[i * ia] > m)
			m = a[i * ia];
	*c = m;
}

void vDSP_sve(const float *a, vDSP_Stride ia, float *c, vDSP_Length n)
{
	float s = 0;
	for (vDSP_Length i = 0; i < n; i++)
		s += a[i * ia];
	*c = s;
}

void vDSP_measqv(const float *a, vDSP_Stride ia, float *c, vDSP_Length n)
{
	float s = 0;
	for (vDSP_Length i = 0; i < n; i++)
		s += a[i * ia] * a[i * ia];
	*c = n ? s / n : 0;
}

void vDSP_vclip(const float *a, vDSP_Stride ia, const float *lo, const float *hi, float *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++) {
		float v = a[i * ia];
		c[i * ic] = v < *lo ? *lo : v > *hi ? *hi : v;
	}
}

void vDSP_maxmgv(const float *a, vDSP_Stride ia, float *c, vDSP_Length n)
{
	float m = 0;
	for (vDSP_Length i = 0; i < n; i++)
		if (fabsf(a[i * ia]) > m)
			m = fabsf(a[i * ia]);
	*c = m;
}

void vDSP_svesq(const float *a, vDSP_Stride ia, float *c, vDSP_Length n)
{
	float s = 0;
	for (vDSP_Length i = 0; i < n; i++)
		s += a[i * ia] * a[i * ia];
	*c = s;
}

// correlation for a positive filter stride, convolution when f points at the filter's last element with a negative one
void vDSP_conv(const float *a, vDSP_Stride ia, const float *f, vDSP_Stride ifl, float *c, vDSP_Stride ic, vDSP_Length n,
    vDSP_Length p)
{
	for (vDSP_Length i = 0; i < n; i++) {
		float s = 0;
		for (vDSP_Length k = 0; k < p; k++)
			s += a[(i + k) * ia] * f[(long)k * ifl];
		c[i * ic] = s;
	}
}

// the 2-pole 2-zero filter, a and c hold n + 2 values, the first two of c are the history
void vDSP_deq22D(const double *a, vDSP_Stride ia, const double *b, double *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 2; i < n + 2; i++)
		c[i * ic] = a[i * ia] * b[0] + a[(i - 1) * ia] * b[1] + a[(i - 2) * ia] * b[2] - c[(i - 1) * ic] * b[3] -
		    c[(i - 2) * ic] * b[4];
}

// ic counts floats, 2 for packed complex values
void vDSP_ctoz(const DSPComplex *c, vDSP_Stride ic, const DSPSplitComplex *z, vDSP_Stride iz, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++) {
		z->realp[i * iz] = c[i * ic / 2].real;
		z->imagp[i * iz] = c[i * ic / 2].imag;
	}
}

void vDSP_ztoc(const DSPSplitComplex *z, vDSP_Stride iz, DSPComplex *c, vDSP_Stride ic, vDSP_Length n)
{
	for (vDSP_Length i = 0; i < n; i++) {
		c[i * ic / 2].real = z->realp[i * iz];
		c[i * ic / 2].imag = z->imagp[i * iz];
	}
}

// conjugate -1 multiplies by a's conjugate
void vDSP_zvmul(const DSPSplitComplex *a, vDSP_Stride ia, const DSPSplitComplex *b, vDSP_Stride ib, const DSPSplitComplex *c,
    vDSP_Stride ic, vDSP_Length n, int conjugate)
{
	for (vDSP_Length i = 0; i < n; i++) {
		float ar = a->realp[i * ia], ai = conjugate == -1 ? -a->imagp[i * ia] : a->imagp[i * ia];
		float br = b->realp[i * ib], bi = b->imagp[i * ib];
		c->realp[i * ic] = ar * br - ai * bi;
		c->imagp[i * ic] = ar * bi + ai * br;
	}
}

FFTSetup vDSP_create_fftsetup(vDSP_Length log2n, int radix)
{
	FFTSetup s = malloc(sizeof(*s));
	if (s != NULL)
		s->log2n = log2n;
	return s;
}

void vDSP_destroy_fftsetup(FFTSetup s)
{
	free(s);
}

// in-place radix-2 complex FFT of n points, sign -1 forward, +1 inverse, unscaled
static void fft(double *re, double *im, unsigned long n, int sign)
{
	for (unsigned long i = 1, j = 0; i < n; i++) {
		unsigned long bit = n >> 1;
		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j) {
			double t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (unsigned long len = 2; len <= n; len <<= 1) {
		double ang = sign * 2 * M_PI / len;
		for (unsigned long i = 0; i < n; i += len)
			for (unsigned long k = 0; k < len / 2; k++) {
				double wr = cos(ang * k), wi = sin(ang * k);
				double xr = re[i + k + len / 2] * wr - im[i + k + len / 2] * wi;
				double xi = re[i + k + len / 2] * wi + im[i + k + len / 2] * wr;
				re[i + k + len / 2] = re[i + k] - xr; im[i + k + len / 2] = im[i + k] - xi;
				re[i + k] += xr; im[i + k] += xi;
			}
	}
}

// real FFT on n = 2^log2n points held as n/2 even/odd pairs, the spectrum packed with DC in realp[0] and Nyquist in imagp[0],
// forward results are twice the DFT, inverse ones are not scaled
void vDSP_fft_zrip(FFTSetup setup, const DSPSplitComplex *c, vDSP_Stride ic, vDSP_Length log2n, int direction)
{
	unsigned long n = 1UL << log2n, h = n / 2;
	double *re = calloc(n, sizeof(double)), *im = calloc(n, sizeof(double));

	if (re == NULL || im == NULL || n < 2) {
		free(re);
		free(im);
		return;
	}
	if (direction >= 0) {
		for (unsigned long k = 0; k < h; k++) {
			re[2 * k] = c->realp[k * ic];
			re[2 * k + 1] = c->imagp[k * ic];
		}
		fft(re, im, n, -1);
		c->realp[0] = 2 * re[0];
		c->imagp[0] = 2 * re[h];
		for (unsigned long k = 1; k < h; k++) {
			c->realp[k * ic] = 2 * re[k];
			c->imagp[k * ic] = 2 * im[k];
		}
	} else {
		re[0] = c->realp[0];
		re[h] = c->imagp[0];
		for (unsigned long k = 1; k < h; k++) {
			re[k] = c->realp[k * ic];
			im[k] = c->imagp[k * ic];
			re[n - k] = re[k];
			im[n - k] = -im[k];
		}
		fft(re, im, n, 1);
		for (unsigned long k = 0; k < h; k++) {
			c->realp[k * ic] = re[2 * k];
			c->imagp[k * ic] = re[2 * k + 1];
		}
	}
	free(re);
	free(im);
}

// complex FFT of 2^log2n points in place, neither direction is scaled
void vDSP_fft_zip(FFTSetup setup, const DSPSplitComplex *c, vDSP_Stride ic, vDSP_Length log2n, int direction)
{
	unsigned long n = 1UL << log2n;
	double *re = malloc(n * sizeof(double)), *im = malloc(n * sizeof(double));

	if (re != NULL && im != NULL) {
		for (unsigned long k = 0; k < n; k++) {
			re[k] = c->realp[k * ic];
			im[k] = c->imagp[k * ic];
		}
		fft(re, im, n, direction >= 0 ? -1 : 1);
		for (unsigned long k = 0; k < n; k++) {
			c->realp[k * ic] = re[k];
			c->imagp[k * ic] = im[k];
		}
	}
	free(re);
	free(im);
}

// vImage: channel permutes and the colour matrices in plain C, no format converters, so conversions report unsupported
typedef unsigned long vImagePixelCount;
typedef long vImage_Error;
typedef unsigned int vImage_Flags;
typedef struct { void *data; vImagePixelCount height, width; size_t rowBytes; } vImage_Buffer;
typedef struct { float R_Yp, G_Yp, B_Yp, R_Cb, G_Cb, B_Cb_R_Cr, G_Cr, B_Cr; } vImage_ARGBToYpCbCrMatrix;

enum { kvImageNoError = 0, kvImageNullPointerArgument = -21772, kvImageInvalidParameter = -21773,
       kvImageBufferSizeMismatch = -21774, kvImageUnsupportedConversion = -21783 };

// BT.709 and BT.601 luma weights, chroma scaled to half range
static const vImage_ARGBToYpCbCrMatrix matrix709 = { 0.2126f, 0.7152f, 0.0722f, -0.114572f, -0.385428f, 0.5f, -0.454153f, -0.045847f };
static const vImage_ARGBToYpCbCrMatrix matrix601 = { 0.299f, 0.587f, 0.114f, -0.168736f, -0.331264f, 0.5f, -0.418688f, -0.081312f };
const vImage_ARGBToYpCbCrMatrix *kvImage_ARGBToYpCbCrMatrix_ITU_R_709_2 = &matrix709;
const vImage_ARGBToYpCbCrMatrix *kvImage_ARGBToYpCbCrMatrix_ITU_R_601_4 = &matrix601;

vImage_Error vImagePermuteChannels_ARGB8888(const vImage_Buffer *src, const vImage_Buffer *dest, const unsigned char permuteMap[4],
                                            vImage_Flags flags)
{
	if (src == NULL || dest == NULL || permuteMap == NULL || src->data == NULL || dest->data == NULL)
		return kvImageNullPointerArgument;
	if (dest->width > src->width || dest->height > src->height)
		return kvImageBufferSizeMismatch;
	for (int i = 0; i < 4; i++)
		if (permuteMap[i] > 3)
			return kvImageInvalidParameter;
	for (vImagePixelCount y = 0; y < dest->height; y++) {
		const unsigned char *in = (const unsigned char *)src->data + y * src->rowBytes;
		unsigned char *out = (unsigned char *)dest->data + y * dest->rowBytes;
		for (vImagePixelCount x = 0; x < dest->width; x++, in += 4, out += 4) {
			unsigned char p[4] = { in[0], in[1], in[2], in[3] };
			for (int i = 0; i < 4; i++)
				out[i] = p[permuteMap[i]];
		}
	}
	return kvImageNoError;
}

void *vImageCVImageFormat_Create(unsigned int imageFormatType, const void *matrix, const void *chromaSiting, const void *colorSpace,
                                 int alphaIsOpaqueHint)
{
	return NULL;
}

void vImageCVImageFormat_Release(void *format)
{
}

static void *noConverter(vImage_Error *error)
{
	if (error)
		*error = kvImageUnsupportedConversion;
	return NULL;
}

void *vImageConverter_CreateWithCGImageFormat(const void *src, const void *dest, const double *background, vImage_Flags flags,
                                              vImage_Error *error)
{
	return noConverter(error);
}

void *vImageConverter_CreateForCGToCVImageFormat(const void *src, void *dest, const double *background, vImage_Flags flags,
                                                 vImage_Error *error)
{
	return noConverter(error);
}

void *vImageConverter_CreateForCVToCGImageFormat(void *src, const void *dest, const double *background, vImage_Flags flags,
                                                 vImage_Error *error)
{
	return noConverter(error);
}

void vImageConverter_Release(void *converter)
{
}

unsigned long vImageConverter_GetNumberOfSourceBuffers(const void *converter)
{
	return 0;
}

unsigned long vImageConverter_GetNumberOfDestinationBuffers(const void *converter)
{
	return 0;
}

vImage_Error vImageConvert_AnyToAny(const void *converter, const vImage_Buffer *srcs, const vImage_Buffer *dests, void *tempBuffer,
                                    vImage_Flags flags)
{
	return converter == NULL ? kvImageNullPointerArgument : kvImageUnsupportedConversion;
}

vImage_Error vImageBuffer_InitForCopyFromCVPixelBuffer(vImage_Buffer *buffers, const void *converter, void *pixelBuffer,
                                                       vImage_Flags flags)
{
	return converter == NULL ? kvImageNullPointerArgument : kvImageUnsupportedConversion;
}

vImage_Error vImageBuffer_InitForCopyToCVPixelBuffer(vImage_Buffer *buffers, const void *converter, void *pixelBuffer,
                                                     vImage_Flags flags)
{
	return converter == NULL ? kvImageNullPointerArgument : kvImageUnsupportedConversion;
}

// every pixel of the buffer set to the four bytes of color
long vImageBufferFill_ARGB8888(const vImage_Buffer *dest, const unsigned char color[4], unsigned int flags)
{
    if (dest == NULL || dest->data == NULL || color == NULL)
        return kvImageInvalidParameter;
    for (unsigned long y = 0; y < dest->height; y++) {
        unsigned char *row = (unsigned char *)dest->data + y * dest->rowBytes;

        for (unsigned long x = 0; x < dest->width; x++)
            memcpy(row + x * 4, color, 4);
    }
    return kvImageNoError;
}

// dest[i] = table[src[i]] with 8 bit planar source and float planar destination
long vImageLookupTable_Planar8toPlanarF(const vImage_Buffer *src, const vImage_Buffer *dest, const float table[256], unsigned int flags)
{
    if (src == NULL || dest == NULL || table == NULL || src->data == NULL || dest->data == NULL)
        return kvImageInvalidParameter;
    if (src->width != dest->width || src->height != dest->height)
        return kvImageBufferSizeMismatch;
    for (unsigned long y = 0; y < src->height; y++) {
        const unsigned char *s = (const unsigned char *)src->data + y * src->rowBytes;
        float *d = (float *)((unsigned char *)dest->data + y * dest->rowBytes);

        for (unsigned long x = 0; x < src->width; x++)
            d[x] = table[s[x]];
    }
    return kvImageNoError;
}

vImage_Error vImagePremultiplyData_RGBA8888(const vImage_Buffer *src, const vImage_Buffer *dest, vImage_Flags flags)
{
    (void)flags;
    if (!src || !dest || !src->data || !dest->data)
        return kvImageNullPointerArgument;
    for (vImagePixelCount y = 0; y < src->height; y++) {
        const uint8_t *sp = (const uint8_t *)src->data + y * src->rowBytes;
        uint8_t *dp = (uint8_t *)dest->data + y * dest->rowBytes;
        for (vImagePixelCount x = 0; x < src->width; x++) {
            uint8_t a = sp[x * 4 + 3];
            dp[x * 4 + 0] = (uint8_t)((sp[x * 4 + 0] * a + 127) / 255);
            dp[x * 4 + 1] = (uint8_t)((sp[x * 4 + 1] * a + 127) / 255);
            dp[x * 4 + 2] = (uint8_t)((sp[x * 4 + 2] * a + 127) / 255);
            dp[x * 4 + 3] = a;
        }
    }
    return kvImageNoError;
}

vImage_Error vImageUnpremultiplyData_RGBA8888(const vImage_Buffer *src, const vImage_Buffer *dest, vImage_Flags flags)
{
    (void)flags;
    if (!src || !dest || !src->data || !dest->data)
        return kvImageNullPointerArgument;
    for (vImagePixelCount y = 0; y < src->height; y++) {
        const uint8_t *sp = (const uint8_t *)src->data + y * src->rowBytes;
        uint8_t *dp = (uint8_t *)dest->data + y * dest->rowBytes;
        for (vImagePixelCount x = 0; x < src->width; x++) {
            uint8_t a = sp[x * 4 + 3];
            if (a == 0) {
                dp[x * 4 + 0] = dp[x * 4 + 1] = dp[x * 4 + 2] = 0;
            } else {
                uint32_t r = (sp[x * 4 + 0] * 255u + a / 2u) / a;
                uint32_t g = (sp[x * 4 + 1] * 255u + a / 2u) / a;
                uint32_t b = (sp[x * 4 + 2] * 255u + a / 2u) / a;
                dp[x * 4 + 0] = r > 255u ? 255u : (uint8_t)r;
                dp[x * 4 + 1] = g > 255u ? 255u : (uint8_t)g;
                dp[x * 4 + 2] = b > 255u ? 255u : (uint8_t)b;
            }
            dp[x * 4 + 3] = a;
        }
    }
    return kvImageNoError;
}

vImage_Error vImagePremultiplyData_BGRA8888(const vImage_Buffer *src, const vImage_Buffer *dest, vImage_Flags flags)
{
    return vImagePremultiplyData_RGBA8888(src, dest, flags);
}

vImage_Error vImageUnpremultiplyData_BGRA8888(const vImage_Buffer *src, const vImage_Buffer *dest, vImage_Flags flags)
{
    return vImageUnpremultiplyData_RGBA8888(src, dest, flags);
}
