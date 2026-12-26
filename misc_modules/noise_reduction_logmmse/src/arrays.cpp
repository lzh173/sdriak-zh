#include "arrays.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utils/flog.h>

#if SDRPP_NR_RECYCLE_ARRAYS
#include <mutex>
#include <new>
#include <unordered_map>
#endif

namespace dsp {

    namespace math {

        void logmmseGain(int n, const float* __restrict mag, const float* __restrict invNoise, float* __restrict prevPower,
                         float aa, float ksiMin, bool first, float* __restrict gain) {
            // Without a previous frame ksi = aa + (1 - aa) * max(gamma - 1, 0).
            const float prevWeight = first ? 0.0f : aa;
            const float offset = first ? aa : 0.0f;
            const float floorKsi = first ? 0.0f : ksiMin;
            const float rest = 1.0f - aa;

            // The comparisons are written so that NaN takes the limit, and
            // without arithmetic in their branches, which keeps MSVC from
            // vectorizing the loop.
            NR_VECTORIZE
            for (int i = 0; i < n; i++) {
                const float g = mag[i] * mag[i] * invNoise[i];
                const float gamma = (g < 40.0f) ? g : 40.0f;
                const float above = gamma - 1.0f;
                const float excess = (above > 0.0f) ? above : 0.0f;
                const float k = prevWeight * prevPower[i] * invNoise[i] + rest * excess + offset;
                const float ksi = (k > floorKsi) ? k : floorKsi;
                // Keeps A at 1 instead of inf / inf
                const float bounded = (ksi < 1e30f) ? ksi : 1e30f;
                const float a = bounded / (bounded + 1.0f);
                const float root = std::sqrt(a * gamma);
                const float s = (root > 1e-8f) ? root : 1e-8f;
                // s * exp(E1(s * s) / 2) has no singularity. This fit has a
                // relative error below 2.1e-5 for s * s <= 40.
                const float p = ((((0.0546877686f * s + 0.067009679f) * s + 0.0456052104f) * s + 0.513756753f) * s - 0.0387875123f) * s + 0.749291083f;
                const float q = (((0.0556891522f * s + 0.0472776621f) * s + 0.196996432f) * s - 0.0529453769f) * s + 1.0f;
                const float result = a * p / (q * s);
                gain[i] = result;
                const float out = mag[i] * result;
                prevPower[i] = out * out;
            }
        }

        bool linearInterpolateHoles(float *arr, int narr) {
            int firstV = -1;
            int lastV = -1;
            for(int q=0; q < narr; q++) {
                float val = arr[q];
                if(firstV < 0 && val != 0) {
                    firstV = q;
                }
                if (val != 0) {
                    if (lastV != -1) {
                        if (q - lastV > 1) {
                            // fill the gap
                            auto d = (val - arr[lastV]) / (q - lastV);
                            auto running = arr[lastV];
                            for(int w=lastV+1; w<q; w++) {
                                running += d;
                                arr[w] = running;
                            }
                        }
                    }
                    lastV = q;
                }
            }
            if (firstV < 0 || lastV < 0) {
                return false;
            } else {
                auto v = arr[firstV];
                for (int q = firstV - 1; q >= 0; q--) {
                    arr[q] = v;
                }
                v = arr[lastV];
                for (int q = lastV + 1; q < narr; q++) {
                    arr[q] = v;
                }
                return true;
            }
        }
    }

    namespace arrays {

#if SDRPP_NR_RECYCLE_ARRAYS
        namespace detail {

            // Small allocations (vector growth ramp-up, MSVC debug container
            // proxies) are not worth recycling and would pollute the buckets.
            static constexpr size_t POOL_MIN_BYTES = 4096;
            // Peak concurrently-live temporaries per logmmse frame is ~10-12
            // per size class; a slightly larger cap keeps the hit rate at
            // ~100% while bounding retention to a few hundred KB per class.
            static constexpr size_t MAX_PER_BUCKET = 16;

            // Round requests to the next power of two so variable-size
            // allocations (logmmse_all output, worker1c growth) collapse into
            // a bounded set of buckets, at the cost of at most 2x internal
            // fragmentation. alloc and free round identically, so a block
            // always returns to the bucket it came from.
            static size_t sizeClass(size_t bytes) {
                size_t c = POOL_MIN_BYTES;
                while (c < bytes) c *= 2;
                return c;
            }

            class BytePool {
                std::mutex mtx;
                std::unordered_map<size_t, std::vector<void*>> buckets;

            public:
                void* alloc(size_t bytes) {
                    {
                        std::lock_guard<std::mutex> lck(mtx);
                        auto it = buckets.find(bytes);
                        if (it != buckets.end() && !it->second.empty()) {
                            void* p = it->second.back();
                            it->second.pop_back();
                            return p;
                        }
                    }
                    // volk alignment lets volk dispatch its aligned kernels.
                    void* p = volk_malloc(bytes, volk_get_alignment());
                    if (!p) { throw std::bad_alloc(); }
                    return p;
                }

                void free(void* p, size_t bytes) noexcept {
                    {
                        std::lock_guard<std::mutex> lck(mtx);
                        auto& bucket = buckets[bytes];
                        if (bucket.size() < MAX_PER_BUCKET) {
                            bucket.push_back(p);
                            return;
                        }
                    }
                    volk_free(p);
                }
            };

            // Leaked: arrays with static storage duration may deallocate
            // during static destruction, so the pool must never be destroyed.
            static BytePool& pool() {
                static BytePool* p = new BytePool();
                return *p;
            }

            void* poolAlloc(size_t bytes) {
                if (bytes < POOL_MIN_BYTES) { return ::operator new(bytes); }
                return pool().alloc(sizeClass(bytes));
            }

            void poolFree(void* p, size_t bytes) noexcept {
                if (bytes < POOL_MIN_BYTES) {
                    ::operator delete(p);
                    return;
                }
                pool().free(p, sizeClass(bytes));
            }
        }
#endif

        FloatArray npzeros(int size) {
            FloatArray r(size);
            memset(r.data(), 0, size * sizeof(float));
            return r;
        }

        ComplexArray npzeros_c(int size) {
            ComplexArray r(size);
            memset(r.data(), 0, size * sizeof(dsp::complex_t));
            return r;
        }

        // hanning window
        FloatArray nphanning(int len) {
            FloatArray retval(len);
            for (int i = 0; i < len; i++) {
                retval[i] = (0.5 - 0.5 * cos(2.0 * M_PI * i / (len - 1)));
            }
            return retval;
        }

        // add all items together
        float npsum(const FloatArray& v) {
            float f = 0;
            for (auto d : v) {
                f += d;
            }
            return f;
        }

        bool npall(const float* v, int n) {
            // No early exit: usually there is no zero, and the loop vectorizes.
            int zeros = 0;
            NR_VECTORIZE
            for (int i = 0; i < n; i++) { zeros += (v[i] == 0); }
            return zeros == 0;
        }

        // multiply by scalar
        FloatArray mul(const FloatArray& v, float e) {
            FloatArray retval(v.size());
            volk_32f_s32f_multiply_32f(retval.data(), v.data(), e, v.size());
            return retval;
        }

        FloatArray div(const FloatArray& v, float e) {
            FloatArray retval(v.size());
            volk_32f_s32f_multiply_32f(retval.data(), v.data(), 1.0 / e, v.size());
            return retval;
        }

        // add two arrays
        FloatArray addeach(const FloatArray& v, const FloatArray& w) {
            FloatArray retval(v.size());
            volk_32f_x2_add_32f(retval.data(), v.data(), w.data(), v.size());
            return retval;
        }

        // multiply two arrays
        FloatArray muleach(const FloatArray& v, const FloatArray& w) {
            FloatArray retval(v.size());
            volk_32f_x2_multiply_32f(retval.data(), v.data(), w.data(), v.size());
            return retval;
        }

        // only even window sizes
        FloatArray npmavg(const FloatArray& v, int windowSize) {
            FloatArray retval(v.size());
            auto rvD = retval.data();
            size_t written = 0;
            float sum = 0;
            float count = 0;
            auto ws2 = windowSize / 2;
            for (int ix = 0; ix < v.size() + ws2; ix++) {
                if (ix < v.size()) {
                    sum += v[ix];
                    count++;
                }
                if (ix > windowSize) {
                    count--;
                    sum -= v[ix - count];
                }
                if (ix >= ws2) {
                    rvD[written++] = sum / count;
                }
            }
            if (written != v.size()) {
                flog::info("FloatArray npmavg: written != v.size() {} {}\n", (int)written, (int)v.size());
                abort();
            }
            return retval;
        }
    } // namespace arrays
} // namespace dsp
