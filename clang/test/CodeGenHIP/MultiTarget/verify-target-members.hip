// -multi-target-verify-members records which declarations are one entity's
// counterparts for different targets, and reports where the rules that pick a
// target's declaration disagree with the counterpart recorded as its. Here
// they agree.
//
// REQUIRES: amdgpu-registered-target, x86-registered-target

// RUN: rm -f %t.txt
// RUN: %clang_cc1 -std=c++17 -triple x86_64-unknown-linux-gnu \
// RUN:   -aux-triple amdgcn-amd-amdhsa -x hip -emit-llvm -o %t.host.ll %s \
// RUN:   -mllvm -multi-target-verify-members=%t.txt \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -std=c++17 -target-cpu gfx90a" \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -std=c++17 -target-cpu gfx1100" \
// RUN:   -multi-target-aux-output=2:%t.gfx90a.bc -multi-target-aux-output=3:%t.gfx1100.bc
// RUN: FileCheck %s < %t.txt \
// RUN:   --implicit-check-not=mismatch --implicit-check-not=ambiguous \
// RUN:   --implicit-check-not=tie

#define __device__ __attribute__((device))
#define __global__ __attribute__((global))

// A class each target defines its own way.
#if defined(__gfx90a__)
struct Cfg { int a; long b; __device__ int get() const { return a + (int)b; } };
#else
struct Cfg { int a; __device__ int get() const { return a; } };
#endif
__attribute__((device, used)) int use_cfg() { Cfg c{1}; return c.get(); }

// A kernel template with a copy for the host and one the devices share,
// explicitly instantiated for each device.
__device__ inline int shuffle(int v, int width = 64) {
#if defined(__HIP_DEVICE_COMPILE__)
  return __builtin_amdgcn_ds_bpermute(width << 2, v);
#else
  return v;
#endif
}
template <bool Reduce, int Width> __global__ void kern(int *p) {
  if constexpr (Reduce)
    p[0] = shuffle(p[0], Width);
}
template __global__ void kern<true, 64>(int *);

// Arms that agree, merged into one declaration.
#if defined(__gfx90a__)
__device__ int same(int x) { return x + 1; }
#else
__device__ int same(int x) { return x + 1; }
#endif
__attribute__((device, used)) int use_same() { return same(1); }

// Each target's module defines symbols that counterparts could define too,
// and no two of them could define one.
// CHECK-DAG: summary v1 claims={{[1-9][0-9]*}} bodies={{[1-9][0-9]*}} ties=0
// CHECK-DAG: summary v2 claims={{[1-9][0-9]*}} bodies={{[1-9][0-9]*}} ties=0
// CHECK-DAG: summary v3 claims={{[1-9][0-9]*}} bodies={{[1-9][0-9]*}} ties=0
