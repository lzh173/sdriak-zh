#pragma once
#include <memory>
#include <vector>
#include <math.h>
#include <dsp/buffer/fftw.h>
#include <dsp/block.h>

// Put before a float loop. Clang does not vectorize those for 32-bit ARM on its
// own, because NEON flushes denormals there. That is harmless here.
#if defined(__clang__)
#define NR_VECTORIZE _Pragma("clang loop vectorize(enable)")
#else
#define NR_VECTORIZE
#endif

namespace dsp {

    namespace math {

        // Fill zero-valued gaps in arr by linear interpolation between the
        // surrounding non-zero samples; returns false if arr is all zeros.
        bool linearInterpolateHoles(float *arr, int narr);

        // LogMMSE gain of one frame, bin by bin.
        //   mag       magnitude of the spectrum
        //   invNoise  1 / noise power
        //   prevPower power of the previous output frame; replaced by this one
        //   first     there is no usable previous frame
        // Writes the gain, A * exp(E1(A * gamma) / 2) with A = ksi / (1 + ksi).
        void logmmseGain(int n, const float* mag, const float* invNoise, float* prevPower,
                         float aa, float ksiMin, bool first, float* gain);
    }

    /**
     * NumPy-lookalike vector ops for the LogMMSE port (logmmse.h). The
     * vocabulary deliberately mirrors the Python reference implementation so
     * the port stays line-for-line auditable against it — keep additions
     * limited to what that algorithm needs, and write new in-place/streaming
     * code with raw VOLK instead (see add_noise_history in logmmse.h).
     *
     * Arrays are std::vector values: functions take const references and
     * return fresh vectors. The per-frame path of logmmse_all() does not use
     * them; it works in place on the buffers of SavedParamsC.
     */
    namespace arrays {

        // Storage backend for FloatArray/ComplexArray:
        //   0 (default) - each array is a plain heap allocation
        //   1           - allocations are recycled through a size-class pool
        //                 (see arrays.cpp); trades a few MB of retained RSS
        //                 for less allocator churn on slow allocators
        //                 (Android scudo). Pooled memory is invisible to
        //                 ASan/leak tools; keep 0 for debugging.
        // Must be set identically for every TU of this module (via
        // target_compile_definitions in CMakeLists.txt, not per-file).
#ifndef SDRPP_NR_RECYCLE_ARRAYS
#define SDRPP_NR_RECYCLE_ARRAYS 0
#endif

#if SDRPP_NR_RECYCLE_ARRAYS
        namespace detail {
            void* poolAlloc(size_t bytes);
            void poolFree(void* p, size_t bytes) noexcept;
        }
#endif

        // Allocator for the array types. Regardless of the storage backend
        // it default-initializes instead of value-initializing, so
        // FloatArray(n) / resize(n) skip the zero-fill (a no-op for float /
        // complex_t) and return UNSPECIFIED contents. Every arrays.cpp op
        // overwrites its result in full before returning; npzeros /
        // npzeros_c zero explicitly. Copy/fill construction is unaffected
        // (construct(p, args...) falls back to plain placement new).
        template <class T>
        struct dsp_allocator {
            using value_type = T;
            template <class U> struct rebind { using other = dsp_allocator<U>; };
            dsp_allocator() = default;
            template <class U> dsp_allocator(const dsp_allocator<U>&) noexcept {}

            T* allocate(size_t n) {
#if SDRPP_NR_RECYCLE_ARRAYS
                return (T*)detail::poolAlloc(n * sizeof(T));
#else
                return (T*)::operator new(n * sizeof(T));
#endif
            }

            void deallocate(T* p, size_t n) noexcept {
#if SDRPP_NR_RECYCLE_ARRAYS
                detail::poolFree(p, n * sizeof(T));
#else
                (void)n;
                ::operator delete(p);
#endif
            }

            template <class U> void construct(U* p) { ::new ((void*)p) U; }

            template <class U> bool operator==(const dsp_allocator<U>&) const noexcept { return true; }
            template <class U> bool operator!=(const dsp_allocator<U>&) const noexcept { return false; }
        };

        typedef std::vector<float, dsp_allocator<float>> FloatArray;
        typedef std::vector<dsp::complex_t, dsp_allocator<dsp::complex_t>> ComplexArray;

        FloatArray npzeros(int size);
        ComplexArray npzeros_c(int size);

        // hanning window
        FloatArray nphanning(int len);

        // add all items together
        float npsum(const FloatArray& v);
        // true if no element is zero (numpy.all on the != 0 mask)
        bool npall(const float* v, int n);

        // multiply by scalar
        FloatArray mul(const FloatArray& v, float e);
        // divide by scalar
        FloatArray div(const FloatArray& v, float e);

        // elementwise binary ops
        FloatArray addeach(const FloatArray& v, const FloatArray& w);
        FloatArray muleach(const FloatArray& v, const FloatArray& w);

        // centered moving average, only even window sizes
        FloatArray npmavg(const FloatArray& v, int windowSize);

        // Transform pair for frames of n samples padded with n zeros. The even
        // bins of the 2n-point spectrum are the n-point transform of the
        // frame, the odd bins that of the frame shifted by half a bin. Two
        // n-point transforms are faster than one of 2n points, and the inverse
        // leaves out the n samples nobody needs.
        //
        // Spectra are in split order: n even bins, then n odd bins.
        class HalfPaddedFFT {
        public:
            HalfPaddedFFT(const FloatArray& window) : n((int)window.size()), m_window(window) {
                for (auto* a : { &m_in, &m_spectrum, &m_product, &m_out }) { a->assign(2 * n, dsp::complex_t{ 0, 0 }); }
                m_windowShift.resize(n);
                m_unshift.resize(n);
                for (int i = 0; i < n; i++) {
                    const double phase = 3.14159265358979323846 * i / n;
                    const float re = (float)std::cos(phase);
                    const float im = (float)std::sin(phase);
                    m_windowShift[i] = dsp::complex_t{ window[i] * re, -window[i] * im };
                    m_unshift[i] = dsp::complex_t{ re, im };
                }
                for (int half = 0; half < 2; half++) {
                    m_forward[half].planDFT1D(n, at(m_in, half), at(m_spectrum, half), FFTW_FORWARD);
                    m_inverse[half].planDFT1D(n, at(m_product, half), at(m_out, half), FFTW_BACKWARD);
                }
            }

            // Applies the window and transforms n samples into spectrum().
            void forward(const dsp::complex_t* frame) {
                volk_32fc_32f_multiply_32fc((lv_32fc_t*)m_in.data(), (const lv_32fc_t*)frame, m_window.data(), n);
                volk_32fc_x2_multiply_32fc((lv_32fc_t*)m_in.data() + n, (const lv_32fc_t*)frame, (const lv_32fc_t*)m_windowShift.data(), n);
                fftwf_execute(m_forward[0]);
                fftwf_execute(m_forward[1]);
            }

            // Transforms product() back. The first n samples are the sum of
            // even() and odd(), not normalized.
            void inverse() {
                fftwf_execute(m_inverse[0]);
                fftwf_execute(m_inverse[1]);
                lv_32fc_t* shifted = (lv_32fc_t*)m_out.data() + n;
                volk_32fc_x2_multiply_32fc(shifted, shifted, (const lv_32fc_t*)m_unshift.data(), n);
            }

            const dsp::complex_t* spectrum() const { return m_spectrum.data(); }
            dsp::complex_t* product() { return m_product.data(); }
            const dsp::complex_t* even() const { return m_out.data(); }
            const dsp::complex_t* odd() const { return m_out.data() + n; }

        private:
            fftwf_complex* at(ComplexArray& a, int half) { return (fftwf_complex*)(a.data() + half * n); }

            const int n;
            FloatArray m_window;
            ComplexArray m_windowShift;
            ComplexArray m_unshift;
            // The plans are bound to these buffers; they must never reallocate.
            ComplexArray m_in;
            ComplexArray m_spectrum;
            ComplexArray m_product;
            ComplexArray m_out;
            dsp::buffer::FFTWPlan m_forward[2];
            dsp::buffer::FFTWPlan m_inverse[2];
        };
   } // namespace arrays
} // namespace dsp
