// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// DirectXMath's contenders of the float math works (source/math_test.cove), declared in foreign.h. Each loop runs n
// iterations of its work on math_count inputs and writes the last iteration's outputs to math_out. run.py compiles
// this file with NDEBUG, as math_glm.cpp, so DirectXMath's alignment asserts are off, as Cove's release build's are.
#include "../source/foreign.h"

#include <atomic>

// DirectXMath, vendored at tag oct2024 with its LICENSE and a sal.h of empty annotations, unchanged, so its own
// warnings under clang's -Wall -Wextra are silenced, as a system header's are.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#include "third_party/DirectXMath/DirectXMath.h"
#pragma clang diagnostic pop

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** Runs n iterations of pass(), one over every input, keeping math_out and the float inputs in each. */
template <class Pass> void each_pass(Inputs *in, size_t n, Pass pass) {
    for (size_t i = 0; i < n; i++) {
        keep(in->math_out);
        keep(in->matrices);
        keep(in->affine);
        keep(in->quats);
        keep(in->points);
        keep(in->angles);
        keep(in->packed_points);
        pass();
    }

    in->result = in->math_count;
}

/** Runs n iterations of body(k) for every k below math_count. */
template <class Body> void each_float(Inputs *in, size_t n, Body body) {
    each_pass(in, n, [in, body]() {
        for (size_t k = 0; k < in->math_count; k++) {
            body(k);
        }
    });
}

/** Item k of an array of 4×4 matrices: DirectXMath's rows are the stored columns, so it holds the transpose. */
DirectX::XMMATRIX matrix_at(const float *p, size_t k) {
    return DirectX::XMLoadFloat4x4A(reinterpret_cast<const DirectX::XMFLOAT4X4A *>(p) + k);
}

/** Item k of an array of 4-lane items. */
DirectX::XMVECTOR vector_at(const float *p, size_t k) {
    return DirectX::XMLoadFloat4A(reinterpret_cast<const DirectX::XMFLOAT4A *>(p) + k);
}

/** Stores a matrix as item k of in's math_out. */
void put_matrix(Inputs *in, size_t k, DirectX::FXMMATRIX m) {
    DirectX::XMStoreFloat4x4A(reinterpret_cast<DirectX::XMFLOAT4X4A *>(in->math_out) + k, m);
}

/** Stores a vector as item k of in's math_out, four lanes. */
void put_vector(Inputs *in, size_t k, DirectX::FXMVECTOR v) {
    DirectX::XMStoreFloat4A(reinterpret_cast<DirectX::XMFLOAT4A *>(in->math_out) + k, v);
}

/** The points as an array of DirectXMath's packed 3-vector. */
const DirectX::XMFLOAT3 *packed_points(const Inputs *in) {
    return reinterpret_cast<const DirectX::XMFLOAT3 *>(in->packed_points);
}

} // namespace

// DirectXMath's loops of the math works, float only. Its row-vector convention reads a column-major matrix as its
// transpose: (A B)^T = B^T A^T, so a product swaps its operands, and a quaternion product too, whose order
// XMQuaternionMultiply reverses.

extern "C" void cxx_math_dxm_mat4_product(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_matrix(in, k, DirectX::XMMatrixMultiply(matrix_at(in->matrices, in->math_count + k),
                                                    matrix_at(in->matrices, k)));
    });
}

extern "C" void cxx_math_dxm_mat4_transform(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_vector(in, k, DirectX::XMVector4Transform(vector_at(in->points, k), matrix_at(in->matrices, 0)));
    });
}

extern "C" void cxx_math_dxm_mat4_inverse(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_matrix(in, k, DirectX::XMMatrixInverse(nullptr, matrix_at(in->matrices, k)));
    });
}

extern "C" void cxx_math_dxm_mat4_transpose(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) { put_matrix(in, k, DirectX::XMMatrixTranspose(matrix_at(in->matrices, k))); });
}

extern "C" void cxx_math_dxm_mat4_determinant(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        in->math_out[k] = DirectX::XMVectorGetX(DirectX::XMMatrixDeterminant(matrix_at(in->matrices, k)));
    });
}

extern "C" void cxx_math_dxm_quat_product(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_vector(in, k, DirectX::XMQuaternionMultiply(vector_at(in->quats, in->math_count + k),
                                                        vector_at(in->quats, k)));
    });
}

extern "C" void cxx_math_dxm_quat_rotate(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_vector(in, k, DirectX::XMVector3Rotate(vector_at(in->points, k), vector_at(in->quats, k)));
    });
}

extern "C" void cxx_math_dxm_quat_to_mat4(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_matrix(in, k, DirectX::XMMatrixRotationQuaternion(vector_at(in->quats, k)));
    });
}

extern "C" void cxx_math_dxm_quat_slerp(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_vector(in, k, DirectX::XMQuaternionSlerp(vector_at(in->quats, k), vector_at(in->quats, in->math_count + k),
                                                     0.3f));
    });
}

extern "C" void cxx_math_dxm_vec3_normalize(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) { put_vector(in, k, DirectX::XMVector3Normalize(vector_at(in->points, k))); });
}

extern "C" void cxx_math_dxm_vec3_cross(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_vector(in, k, DirectX::XMVector3Cross(vector_at(in->points, k),
                                                  vector_at(in->points, in->math_count - 1 - k)));
    });
}

extern "C" void cxx_math_dxm_rotation(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_matrix(in, k, DirectX::XMMatrixRotationNormal(vector_at(in->points, k), in->angles[k]));
    });
}

extern "C" void cxx_math_dxm_look_at(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        DirectX::XMVECTOR eye = DirectX::XMVectorScale(vector_at(in->points, k), 5);
        put_matrix(in, k, DirectX::XMMatrixLookAtRH(eye, vector_at(in->points, in->math_count - 1 - k),
                                                    DirectX::XMVectorSet(0, 1, 0, 0)));
    });
}

extern "C" void cxx_math_dxm_perspective(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        put_matrix(in, k, DirectX::XMMatrixPerspectiveFovRH(in->angles[k], 16.0f / 9, 0.1f, 100));
    });
}

/** The sines of the angles, four at a time, then their cosines, by sincos(angles, sines, cosines). */
template <class SinCos> void dxm_sincos(Inputs *in, size_t n, SinCos sincos) {
    each_float(in, n, [in, sincos](size_t k) {
        if (k % 4 == 0) {
            DirectX::XMVECTOR s;
            DirectX::XMVECTOR c;
            sincos(&s, &c, vector_at(in->angles, k / 4));
            put_vector(in, k / 4, s);
            DirectX::XMStoreFloat4A(reinterpret_cast<DirectX::XMFLOAT4A *>(in->math_out + in->math_count) + k / 4, c);
        }
    });
}

extern "C" void cxx_math_dxm_sincos(Inputs *in, size_t n) {
    dxm_sincos(in, n, [](DirectX::XMVECTOR *s, DirectX::XMVECTOR *c, DirectX::FXMVECTOR a) {
        DirectX::XMVectorSinCos(s, c, a);
    });
}

extern "C" void cxx_math_dxm_sincos_est(Inputs *in, size_t n) {
    dxm_sincos(in, n, [](DirectX::XMVECTOR *s, DirectX::XMVECTOR *c, DirectX::FXMVECTOR a) {
        DirectX::XMVectorSinCosEst(s, c, a);
    });
}

// The whole-array works: the three transforms of vectors are DirectXMath's own functions over arrays, which take a
// stride.

extern "C" void cxx_math_dxm_vec3_length_all(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        DirectX::XMVECTOR p = DirectX::XMLoadFloat3(&packed_points(in)[k]);
        DirectX::XMStoreFloat(&in->math_out[k], DirectX::XMVector3Length(p));
    });
}

extern "C" void cxx_math_dxm_mat4_transform_points(Inputs *in, size_t n) {
    each_pass(in, n, [in]() {
        DirectX::XMVector3TransformStream(reinterpret_cast<DirectX::XMFLOAT4 *>(in->math_out),
                                          sizeof(DirectX::XMFLOAT4), packed_points(in), sizeof(DirectX::XMFLOAT3),
                                          in->math_count, matrix_at(in->affine, 0));
    });
}

extern "C" void cxx_math_dxm_mat3_transform_all(Inputs *in, size_t n) {
    each_pass(in, n, [in]() {
        DirectX::XMVector3TransformNormalStream(reinterpret_cast<DirectX::XMFLOAT3 *>(in->math_out),
                                                sizeof(DirectX::XMFLOAT3), packed_points(in),
                                                sizeof(DirectX::XMFLOAT3), in->math_count, matrix_at(in->affine, 0));
    });
}

extern "C" void cxx_math_dxm_mat4_transform_all(Inputs *in, size_t n) {
    each_pass(in, n, [in]() {
        DirectX::XMVector4TransformStream(reinterpret_cast<DirectX::XMFLOAT4 *>(in->math_out),
                                          sizeof(DirectX::XMFLOAT4),
                                          reinterpret_cast<const DirectX::XMFLOAT4 *>(in->points),
                                          sizeof(DirectX::XMFLOAT4), in->math_count, matrix_at(in->matrices, 0));
    });
}

extern "C" void cxx_math_dxm_mat4_transform_matrices(Inputs *in, size_t n) {
    DirectX::XMMATRIX m = matrix_at(in->matrices, 0);

    each_float(in, n, [in, m](size_t k) { put_matrix(in, k, DirectX::XMMatrixMultiply(matrix_at(in->affine, k), m)); });
}

extern "C" void cxx_math_dxm_mat4_affine_all(Inputs *in, size_t n) {
    each_float(in, n, [in](size_t k) {
        DirectX::XMVECTOR p = DirectX::XMLoadFloat3(&packed_points(in)[k]);
        put_matrix(in, k, DirectX::XMMatrixAffineTransformation(p, DirectX::XMVectorZero(), vector_at(in->quats, k),
                                                                p));
    });
}
