// A non-template device function whose signature names a specialization of a
// class template that differs between device architectures, and calls a member
// function of it. Each device compiles the function and the member with its
// own specialization, not only the device that leads its parse.
//
// REQUIRES: amdgpu-registered-target, x86-registered-target

// RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -aux-triple amdgcn-amd-amdhsa \
// RUN:   -x hip -emit-llvm -o %t.host.ll %s \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -target-cpu gfx90a" \
// RUN:   -multi-target-aux-output=2:%t.gfx90a.bc \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -target-cpu gfx1100" \
// RUN:   -multi-target-aux-output=3:%t.gfx1100.bc
// RUN: llvm-dis %t.gfx90a.bc -o - | FileCheck --check-prefix=GFX90A %s
// RUN: llvm-dis %t.gfx1100.bc -o - | FileCheck --check-prefix=GFX1100 %s

#define __device__ __attribute__((device))
#define __global__ __attribute__((global))

template <int I, class T> struct tile {
#if defined(__gfx90a__)
  T x[I];
#elif defined(__gfx1100__)
  T x[I * 2];
#else
  T x[I + 1];
#endif
  __device__ int size() const { return sizeof(x); }
};

// GFX90A-LABEL: define {{.*}}@_Z3mmaR4tileILi16EiERKS_ILi8EiE(
// GFX90A: call {{.*}}@_ZNK4tileILi16EiE4sizeEv(
// GFX90A: ret i32 96
// GFX1100-LABEL: define {{.*}}@_Z3mmaR4tileILi16EiERKS_ILi8EiE(
// GFX1100: call {{.*}}@_ZNK4tileILi16EiE4sizeEv(
// GFX1100: ret i32 192
__device__ int mma(tile<16, int> &D, const tile<8, int> &A) {
  D.x[0] = A.x[0] + D.size();
  return sizeof(D) + sizeof(A);
}

// GFX90A-LABEL: define {{.*}}@_ZNK4tileILi16EiE4sizeEv(
// GFX90A: ret i32 64
// GFX1100-LABEL: define {{.*}}@_ZNK4tileILi16EiE4sizeEv(
// GFX1100: ret i32 128

// GFX90A-LABEL: define {{.*}}@k(
// GFX90A: call {{.*}}@_Z3mmaR4tileILi16EiERKS_ILi8EiE(
// GFX1100-LABEL: define {{.*}}@k(
// GFX1100: call {{.*}}@_Z3mmaR4tileILi16EiERKS_ILi8EiE(
extern "C" __global__ void k(int *p) {
  tile<16, int> C;
  tile<8, int> A{};
  p[0] = mma(C, A);
}
