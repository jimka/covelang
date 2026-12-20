// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// glm's contenders of the math works (source/math_test.cove), declared in foreign.h. run.py compiles this file twice:
// once as it is, its loops named cxx_math_glm_<work>, and once with GLM_FORCE_INTRINSICS,
// GLM_FORCE_DEFAULT_ALIGNED_GENTYPES, -Dglm=glm_simd, which renames glm's namespace so that the two objects share no
// inline function, and GLM_LOOP_PREFIX=cxx_math_glm_simd_. Each loop runs n iterations of its work on math_count
// inputs and writes the last iteration's outputs to math_out or math_out_d.
#include "../source/foreign.h"

#include <atomic>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <type_traits>

#ifndef GLM_LOOP_PREFIX
#define GLM_LOOP_PREFIX cxx_math_glm_
#endif

#define PASTE_NOW(a, b) a##b
#define PASTE(a, b) PASTE_NOW(a, b)

/** A float and a double loop of work: GLM_LOOP_PREFIX work and work_d, calling the template work<F> and work<D>. */
#define LOOPS(work)                                                                                                  \
    extern "C" void PASTE(GLM_LOOP_PREFIX, work)(Inputs * in, size_t n) { work<F>(in, n); }                         \
    extern "C" void PASTE(PASTE(GLM_LOOP_PREFIX, work), _d)(Inputs * in, size_t n) { work<D>(in, n); }

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** The float inputs and outputs of Inputs. */
struct F {
    using T = float;

    static const T *matrices(const Inputs *in) { return in->matrices; }
    static const T *affine(const Inputs *in) { return in->affine; }
    static const T *quats(const Inputs *in) { return in->quats; }
    static const T *points(const Inputs *in) { return in->points; }
    static const T *angles(const Inputs *in) { return in->angles; }
    static const T *packed_points(const Inputs *in) { return in->packed_points; }
    static T *out(Inputs *in) { return in->math_out; }
};

/** The double inputs and outputs of Inputs. */
struct D {
    using T = double;

    static const T *matrices(const Inputs *in) { return in->matrices_d; }
    static const T *affine(const Inputs *in) { return in->affine_d; }
    static const T *quats(const Inputs *in) { return in->quats_d; }
    static const T *points(const Inputs *in) { return in->points_d; }
    static const T *angles(const Inputs *in) { return in->angles_d; }
    static const T *packed_points(const Inputs *in) { return in->packed_points_d; }
    static T *out(Inputs *in) { return in->math_out_d; }
};

template <class S> using Mat4 = glm::mat<4, 4, typename S::T>;
template <class S> using Mat3 = glm::mat<3, 3, typename S::T>;
template <class S> using Vec4 = glm::vec<4, typename S::T>;
template <class S> using Vec3 = glm::vec<3, typename S::T>;
template <class S> using Quat = glm::qua<typename S::T>;

/** Input k of an array of 4-lane items as a glm vector. */
template <class S> Vec4<S> vec4_at(const typename S::T *p, size_t k) {
    return Vec4<S>(p[4 * k], p[4 * k + 1], p[4 * k + 2], p[4 * k + 3]);
}

/** Input k of an array of 4-lane items, its first three lanes. */
template <class S> Vec3<S> vec3_at(const typename S::T *p, size_t k) {
    return Vec3<S>(p[4 * k], p[4 * k + 1], p[4 * k + 2]);
}

/** Quaternion k of quats, stored (x, y, z, w): glm's constructor takes w first in every layout. */
template <class S> Quat<S> quat_at(const typename S::T *p, size_t k) {
    return Quat<S>(p[4 * k + 3], p[4 * k], p[4 * k + 1], p[4 * k + 2]);
}

/** Stores a quaternion as (x, y, z, w) at item k of out. */
template <class S> void put_quat(typename S::T *out, size_t k, Quat<S> q) {
    out[4 * k] = q.x;
    out[4 * k + 1] = q.y;
    out[4 * k + 2] = q.z;
    out[4 * k + 3] = q.w;
}

/** Stores a 3-vector at item k of out, a stride of four lanes. */
template <class S> void put_vec3(typename S::T *out, size_t k, Vec3<S> v) {
    out[4 * k] = v.x;
    out[4 * k + 1] = v.y;
    out[4 * k + 2] = v.z;
}

/** Runs n iterations of pass(), one over every input, keeping out and the inputs in each. */
template <class S, class Pass> void each_pass(Inputs *in, size_t n, Pass pass) {
    for (size_t i = 0; i < n; i++) {
        keep(S::out(in));
        keep(S::matrices(in));
        keep(S::affine(in));
        keep(S::quats(in));
        keep(S::points(in));
        keep(S::angles(in));
        keep(S::packed_points(in));
        pass();
    }

    in->result = in->math_count;
}

/** Runs n iterations of body(k, out) for every k below math_count. */
template <class S, class Body> void each(Inputs *in, size_t n, Body body) {
    each_pass<S>(in, n, [in, body]() {
        typename S::T *out = S::out(in);

        for (size_t k = 0; k < in->math_count; k++) {
            body(k, out);
        }
    });
}

/**
 * Runs n iterations of out[k] = body(items[k]) for every k below math_count, with the arrays and the count in locals,
 * as a loop over two arrays has them, so clang may compute several items at once.
 */
template <class S, class Item, class Body> void each_item(Inputs *in, size_t n, const Item *items, Body body) {
    auto *out = reinterpret_cast<std::invoke_result_t<Body, const Item &> *>(S::out(in));
    size_t count = in->math_count;

    each_pass<S>(in, n, [items, out, count, body]() {
        for (size_t k = 0; k < count; k++) {
            out[k] = body(items[k]);
        }
    });
}

/** The products of the first math_count matrices with the next math_count. */
template <class S> void mat4_product(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        const auto *m = reinterpret_cast<const Mat4<S> *>(S::matrices(in));
        reinterpret_cast<Mat4<S> *>(out)[k] = m[k] * m[in->math_count + k];
    });
}

/** The first matrix times every point. */
template <class S> void mat4_transform(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        const auto *m = reinterpret_cast<const Mat4<S> *>(S::matrices(in));
        reinterpret_cast<Vec4<S> *>(out)[k] = m[0] * vec4_at<S>(S::points(in), k);
    });
}

/** The inverse of each of the first math_count matrices. */
template <class S> void mat4_inverse(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        const auto *m = reinterpret_cast<const Mat4<S> *>(S::matrices(in));
        reinterpret_cast<Mat4<S> *>(out)[k] = glm::inverse(m[k]);
    });
}

/** The inverse of each affine matrix. */
template <class S> void mat4_inverse_affine(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        const auto *m = reinterpret_cast<const Mat4<S> *>(S::affine(in));
        reinterpret_cast<Mat4<S> *>(out)[k] = glm::affineInverse(m[k]);
    });
}

/** The transpose of each matrix. */
template <class S> void mat4_transpose(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        const auto *m = reinterpret_cast<const Mat4<S> *>(S::matrices(in));
        reinterpret_cast<Mat4<S> *>(out)[k] = glm::transpose(m[k]);
    });
}

/** The determinant of each matrix. */
template <class S> void mat4_determinant(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        const auto *m = reinterpret_cast<const Mat4<S> *>(S::matrices(in));
        out[k] = glm::determinant(m[k]);
    });
}

/** The inverse of each matrix's upper left 3×3, stored as nine packed elements. */
template <class S> void mat3_inverse(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        const auto *m = reinterpret_cast<const Mat4<S> *>(S::matrices(in));
        Mat3<S> r = glm::inverse(Mat3<S>(m[k]));

        // Element by element: the SIMD configuration pads a mat3's columns to four lanes.
        for (int c = 0; c < 3; c++) {
            for (int e = 0; e < 3; e++) {
                out[9 * k + 3 * c + e] = r[c][e];
            }
        }
    });
}

/** The products of the first math_count quaternions with the next math_count. */
template <class S> void quat_product(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        put_quat<S>(out, k, quat_at<S>(S::quats(in), k) * quat_at<S>(S::quats(in), in->math_count + k));
    });
}

/** Each quaternion's rotation of each point. */
template <class S> void quat_rotate(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        put_vec3<S>(out, k, quat_at<S>(S::quats(in), k) * vec3_at<S>(S::points(in), k));
    });
}

/** Each quaternion's rotation matrix. */
template <class S> void quat_to_mat4(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        reinterpret_cast<Mat4<S> *>(out)[k] = glm::mat4_cast(quat_at<S>(S::quats(in), k));
    });
}

/** The slerp 0.3 of the way from each of the first math_count quaternions to its partner. */
template <class S> void quat_slerp(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        put_quat<S>(out, k, glm::slerp(quat_at<S>(S::quats(in), k), quat_at<S>(S::quats(in), in->math_count + k),
                                       static_cast<typename S::T>(0.3)));
    });
}

/** Each point's (x, y, z) normalized. */
template <class S> void vec3_normalize(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        put_vec3<S>(out, k, glm::normalize(vec3_at<S>(S::points(in), k)));
    });
}

/** The cross product of each point with the point as far from the end. */
template <class S> void vec3_cross(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        Vec3<S> other = vec3_at<S>(S::points(in), in->math_count - 1 - k);
        put_vec3<S>(out, k, glm::cross(vec3_at<S>(S::points(in), k), other));
    });
}

/** The rotation by each angle about each point's (x, y, z), a unit axis. */
template <class S> void rotation(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        reinterpret_cast<Mat4<S> *>(out)[k] =
            glm::rotate(Mat4<S>(1), S::angles(in)[k], vec3_at<S>(S::points(in), k));
    });
}

/** A right-handed view from 5 times each point toward the point as far from the end, y up. */
template <class S> void look_at(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        Vec3<S> eye = vec3_at<S>(S::points(in), k) * static_cast<typename S::T>(5);
        reinterpret_cast<Mat4<S> *>(out)[k] =
            glm::lookAtRH(eye, vec3_at<S>(S::points(in), in->math_count - 1 - k), Vec3<S>(0, 1, 0));
    });
}

/** A right-handed perspective with depth 0 to 1 for each angle as the field of view, 16:9, from 0.1 to 100. */
template <class S> void perspective(Inputs *in, size_t n) {
    using T = typename S::T;

    each<S>(in, n, [in](size_t k, T *out) {
        reinterpret_cast<Mat4<S> *>(out)[k] =
            glm::perspectiveRH_ZO(S::angles(in)[k], static_cast<T>(16) / 9, static_cast<T>(0.1), static_cast<T>(100));
    });
}

/** The sines of the angles, four at a time, then their cosines: math_count of each. */
template <class S> void sincos(Inputs *in, size_t n) {
    each<S>(in, n, [in](size_t k, typename S::T *out) {
        if (k % 4 == 0) {
            Vec4<S> a = vec4_at<S>(S::angles(in), k / 4);
            reinterpret_cast<Vec4<S> *>(out)[k / 4] = glm::sin(a);
            reinterpret_cast<Vec4<S> *>(out + in->math_count)[k / 4] = glm::cos(a);
        }
    });
}

/** The points as an array of glm's own vec3: three lanes each, or four in the SIMD configuration, which pads it. */
template <class S> const Vec3<S> *points_of(const Inputs *in) {
    constexpr bool packed = sizeof(Vec3<S>) == 3 * sizeof(typename S::T);

    return reinterpret_cast<const Vec3<S> *>(packed ? S::packed_points(in) : S::points(in));
}

// The whole-array works' loops: arrays of glm's own vec3 in and out, and a matrix copied to a local first.

/** Each point normalized. */
template <class S> void vec3_normalize_all(Inputs *in, size_t n) {
    each_item<S>(in, n, points_of<S>(in), [](const Vec3<S> &p) { return glm::normalize(p); });
}

/** Each point's length. */
template <class S> void vec3_length_all(Inputs *in, size_t n) {
    each_item<S>(in, n, points_of<S>(in), [](const Vec3<S> &p) { return glm::length(p); });
}

/** The first affine matrix times every point. */
template <class S> void mat4_transform_points(Inputs *in, size_t n) {
    Mat4<S> m = *reinterpret_cast<const Mat4<S> *>(S::affine(in));

    each_item<S>(in, n, points_of<S>(in), [m](const Vec3<S> &p) { return Vec3<S>(m * Vec4<S>(p, 1)); });
}

/** The first affine matrix's upper left 3×3 times every point. */
template <class S> void mat3_transform_all(Inputs *in, size_t n) {
    Mat3<S> m(*reinterpret_cast<const Mat4<S> *>(S::affine(in)));

    each_item<S>(in, n, points_of<S>(in), [m](const Vec3<S> &p) { return m * p; });
}

/** The first matrix times every point, as four lanes. */
template <class S> void mat4_transform_all(Inputs *in, size_t n) {
    Mat4<S> m = *reinterpret_cast<const Mat4<S> *>(S::matrices(in));

    each_item<S>(in, n, reinterpret_cast<const Vec4<S> *>(S::points(in)), [m](const Vec4<S> &p) { return m * p; });
}

/** The first matrix times every affine one. */
template <class S> void mat4_transform_matrices(Inputs *in, size_t n) {
    Mat4<S> m = *reinterpret_cast<const Mat4<S> *>(S::matrices(in));

    each_item<S>(in, n, reinterpret_cast<const Mat4<S> *>(S::affine(in)), [m](const Mat4<S> &a) { return m * a; });
}

/** The matrix that scales by each point, rotates by each quaternion and translates by each point. */
template <class S> void mat4_affine_all(Inputs *in, size_t n) {
    const Vec3<S> *points = points_of<S>(in);
    const typename S::T *quats = S::quats(in);
    auto *out = reinterpret_cast<Mat4<S> *>(S::out(in));
    size_t count = in->math_count;

    each_pass<S>(in, n, [points, quats, out, count]() {
        for (size_t k = 0; k < count; k++) {
            Mat4<S> m = glm::scale(glm::mat4_cast(quat_at<S>(quats, k)), points[k]);
            m[3] = Vec4<S>(points[k], 1);
            out[k] = m;
        }
    });
}

} // namespace

LOOPS(mat4_product)
LOOPS(mat4_transform)
LOOPS(mat4_inverse)
LOOPS(mat4_inverse_affine)
LOOPS(mat4_transpose)
LOOPS(mat4_determinant)
LOOPS(mat3_inverse)
LOOPS(quat_product)
LOOPS(quat_rotate)
LOOPS(quat_to_mat4)
LOOPS(quat_slerp)
LOOPS(vec3_normalize)
LOOPS(vec3_cross)
LOOPS(rotation)
LOOPS(look_at)
LOOPS(perspective)
LOOPS(sincos)
LOOPS(vec3_normalize_all)
LOOPS(vec3_length_all)
LOOPS(mat4_transform_points)
LOOPS(mat3_transform_all)
LOOPS(mat4_transform_all)
LOOPS(mat4_transform_matrices)
LOOPS(mat4_affine_all)
