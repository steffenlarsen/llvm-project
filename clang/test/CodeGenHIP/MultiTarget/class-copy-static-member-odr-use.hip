// Static data members of a class and of a class template copied per target,
// odr-used by device code. Each device defines its own copy's member with its
// own value, whether or not another target's copy's member is used.
//
// REQUIRES: amdgpu-registered-target, x86-registered-target

// RUN: %clang_cc1 -std=c++17 -triple x86_64-unknown-linux-gnu -aux-triple amdgcn-amd-amdhsa \
// RUN:   -x hip -emit-llvm -o %t.host.ll %s \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -std=c++17 -target-cpu gfx90a" \
// RUN:   -multi-target-aux-output=2:%t.gfx90a.bc \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -std=c++17 -target-cpu gfx942" \
// RUN:   -multi-target-aux-output=3:%t.gfx942.bc
// RUN: llvm-dis %t.gfx90a.bc -o - | FileCheck --check-prefix=GFX90A %s
// RUN: llvm-dis %t.gfx942.bc -o - | FileCheck --check-prefix=GFX942 %s

#define __device__ __attribute__((device))
#define __global__ __attribute__((global))

#if defined(__gfx942__)
struct S { static constexpr int val = 900; };
template <class T> struct TS { static constexpr T val[2] = {901, 1}; };
#elif defined(__gfx90a__)
struct S { static constexpr int val = 800; };
template <class T> struct TS { static constexpr T val[2] = {801, 1}; };
#else
struct S { static constexpr int val = 600; };
template <class T> struct TS { static constexpr T val[2] = {601, 1}; };
#endif

extern "C" __global__ void class_member(const int **o) { *o = &S::val; }

__device__ const int *template_member() { return TS<int>::val; }
extern "C" __global__ void template_member_kernel(const int **o) {
  *o = template_member();
}

// GFX90A-DAG: @_ZN1S3valE = linkonce_odr addrspace(4) constant i32 800,
// GFX90A-DAG: @_ZN2TSIiE3valE = linkonce_odr addrspace(4) constant [2 x i32] [i32 801, i32 1],
// GFX942-DAG: @_ZN1S3valE = linkonce_odr addrspace(4) constant i32 900,
// GFX942-DAG: @_ZN2TSIiE3valE = linkonce_odr addrspace(4) constant [2 x i32] [i32 901, i32 1],
