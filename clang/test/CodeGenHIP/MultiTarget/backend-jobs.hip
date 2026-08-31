// The device targets' backends run in processes of their own, up to
// -multi-target-backend-jobs at once, and write the same bitcode as when they
// run one after another.
//
// REQUIRES: amdgpu-registered-target, x86-registered-target
// UNSUPPORTED: system-windows

// RUN: rm -rf %t && mkdir -p %t/serial %t/jobs
// RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -aux-triple amdgcn-amd-amdhsa \
// RUN:   -x hip -O2 -emit-llvm-bc -o %t/serial/host.bc %s \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -O2 -target-cpu gfx90a" \
// RUN:   -multi-target-aux-output=2:%t/serial/gfx90a.bc \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -O2 -target-cpu gfx942" \
// RUN:   -multi-target-aux-output=3:%t/serial/gfx942.bc \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -O2 -target-cpu gfx1100" \
// RUN:   -multi-target-aux-output=4:%t/serial/gfx1100.bc
// RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -aux-triple amdgcn-amd-amdhsa \
// RUN:   -x hip -O2 -emit-llvm-bc -o %t/jobs/host.bc %s -multi-target-backend-jobs=2 \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -O2 -target-cpu gfx90a" \
// RUN:   -multi-target-aux-output=2:%t/jobs/gfx90a.bc \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -O2 -target-cpu gfx942" \
// RUN:   -multi-target-aux-output=3:%t/jobs/gfx942.bc \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -O2 -target-cpu gfx1100" \
// RUN:   -multi-target-aux-output=4:%t/jobs/gfx1100.bc
// RUN: cmp %t/serial/gfx90a.bc %t/jobs/gfx90a.bc
// RUN: cmp %t/serial/gfx942.bc %t/jobs/gfx942.bc
// RUN: cmp %t/serial/gfx1100.bc %t/jobs/gfx1100.bc
// RUN: llvm-dis %t/jobs/gfx90a.bc -o - | FileCheck --check-prefix=GFX90A %s
// RUN: llvm-dis %t/jobs/gfx1100.bc -o - | FileCheck --check-prefix=GFX1100 %s

#define __device__ __attribute__((device))
#define __global__ __attribute__((global))

__device__ int width() {
#if defined(__gfx1100__)
  return 32;
#else
  return 64;
#endif
}

// GFX90A-LABEL: define {{.*}}@k(
// GFX90A: store i32 64,
// GFX1100-LABEL: define {{.*}}@k(
// GFX1100: store i32 32,
extern "C" __global__ void k(int *p) { *p = width(); }
