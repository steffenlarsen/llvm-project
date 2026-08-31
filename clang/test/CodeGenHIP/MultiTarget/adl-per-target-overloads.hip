// Functions found only by argument-dependent lookup, declared differently for
// each device architecture in the namespace of the argument's class. Each kind
// of call that uses argument-dependent lookup finds the overload of the
// target compiling it, and no other target's: a plain call, a call in a
// template instantiated later, binary and unary operators, and the begin and
// end of a range-based for loop.
//
// REQUIRES: amdgpu-registered-target, x86-registered-target

// RUN: %clang_cc1 -std=c++17 -triple x86_64-unknown-linux-gnu -aux-triple amdgcn-amd-amdhsa \
// RUN:   -x hip -emit-llvm -o %t.host.ll %s \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -std=c++17 -target-cpu gfx90a" \
// RUN:   -multi-target-aux-output=2:%t.gfx90a.bc \
// RUN:   "-multi-target-aux-invocation=%{hip_device} %{host_aux_triple} -std=c++17 -target-cpu gfx1100" \
// RUN:   -multi-target-aux-output=3:%t.gfx1100.bc
// RUN: llvm-dis %t.gfx90a.bc -o - | FileCheck --check-prefix=GFX90A %s
// RUN: llvm-dis %t.gfx1100.bc -o - | FileCheck --check-prefix=GFX1100 %s

#define __device__ __attribute__((device))
#define __global__ __attribute__((global))

namespace ns {
struct S {
  int v;
};
struct R {
  int a[2];
};
#if defined(__gfx90a__)
__device__ int f(S s) { return s.v + 900; }
__device__ S operator+(S a, S b) { return {a.v + b.v + 9000}; }
__device__ S operator-(S a) { return {-a.v - 90000}; }
__device__ const int *begin(const R &r) { return r.a; }
__device__ const int *end(const R &r) { return r.a + 1; }
#elif defined(__gfx1100__)
__device__ int f(S s) { return s.v + 1100; }
__device__ S operator+(S a, S b) { return {a.v + b.v + 11000}; }
__device__ S operator-(S a) { return {-a.v - 110000}; }
__device__ const int *begin(const R &r) { return r.a + 1; }
__device__ const int *end(const R &r) { return r.a + 2; }
#else
__device__ int f(S s) { return s.v + 1; }
__device__ S operator+(S a, S b) { return {a.v + b.v + 10}; }
__device__ S operator-(S a) { return {-a.v - 100}; }
__device__ const int *begin(const R &r) { return r.a; }
__device__ const int *end(const R &r) { return r.a + 2; }
#endif
} // namespace ns

template <class T> __device__ int call_f(T t) { return f(t); }

// Each device defines and calls its own overloads, and no other target's.
// GFX90A-LABEL: define {{.*}}@_ZN2ns1fENS_1SE(
// GFX90A: add nsw i32 %{{.*}}, 900
// GFX90A-LABEL: define {{.*}}@_ZN2nsplENS_1SES0_(
// GFX90A: add nsw i32 %{{.*}}, 9000
// GFX90A-LABEL: define {{.*}}@_ZN2nsngENS_1SE(
// GFX90A: sub nsw i32 %{{.*}}, 90000
// GFX90A-LABEL: define {{.*}}@_ZN2ns5beginERKNS_1RE(
// GFX90A-NOT: getelementptr inbounds i32, ptr %{{.*}}, i64 1
// GFX90A-LABEL: define {{.*}}@_ZN2ns3endERKNS_1RE(
// GFX90A: getelementptr inbounds i32, ptr %{{.*}}, i64 1
// GFX90A-LABEL: define {{.*}}@plain(
// GFX90A: call {{.*}}@_ZN2ns1fENS_1SE(
// GFX90A-LABEL: define {{.*}}@from_template(
// GFX90A: call {{.*}}@_Z6call_fIN2ns1SEEiT_(
// GFX90A-LABEL: define {{.*}}@_Z6call_fIN2ns1SEEiT_(
// GFX90A: call {{.*}}@_ZN2ns1fENS_1SE(
// GFX90A-LABEL: define {{.*}}@operators(
// GFX90A: call {{.*}}@_ZN2nsplENS_1SES0_(
// GFX90A: call {{.*}}@_ZN2nsngENS_1SE(
// GFX90A-LABEL: define {{.*}}@range(
// GFX90A: call {{.*}}@_ZN2ns5beginERKNS_1RE(
// GFX90A: call {{.*}}@_ZN2ns3endERKNS_1RE(

// GFX1100-LABEL: define {{.*}}@_ZN2ns1fENS_1SE(
// GFX1100: add nsw i32 %{{.*}}, 1100
// GFX1100-LABEL: define {{.*}}@_ZN2nsplENS_1SES0_(
// GFX1100: add nsw i32 %{{.*}}, 11000
// GFX1100-LABEL: define {{.*}}@_ZN2nsngENS_1SE(
// GFX1100: sub nsw i32 %{{.*}}, 110000
// GFX1100-LABEL: define {{.*}}@_ZN2ns5beginERKNS_1RE(
// GFX1100: getelementptr inbounds i32, ptr %{{.*}}, i64 1
// GFX1100-LABEL: define {{.*}}@_ZN2ns3endERKNS_1RE(
// GFX1100: getelementptr inbounds i32, ptr %{{.*}}, i64 2
// GFX1100-LABEL: define {{.*}}@plain(
// GFX1100: call {{.*}}@_ZN2ns1fENS_1SE(
// GFX1100-LABEL: define {{.*}}@from_template(
// GFX1100: call {{.*}}@_Z6call_fIN2ns1SEEiT_(
// GFX1100-LABEL: define {{.*}}@_Z6call_fIN2ns1SEEiT_(
// GFX1100: call {{.*}}@_ZN2ns1fENS_1SE(
// GFX1100-LABEL: define {{.*}}@operators(
// GFX1100: call {{.*}}@_ZN2nsplENS_1SES0_(
// GFX1100: call {{.*}}@_ZN2nsngENS_1SE(
// GFX1100-LABEL: define {{.*}}@range(
// GFX1100: call {{.*}}@_ZN2ns5beginERKNS_1RE(
// GFX1100: call {{.*}}@_ZN2ns3endERKNS_1RE(

extern "C" __global__ void plain(int *o) { o[0] = f(ns::S{o[1]}); }

extern "C" __global__ void from_template(int *o) {
  o[0] = call_f(ns::S{o[1]});
}

extern "C" __global__ void operators(int *o) {
  ns::S a{o[1]}, b{o[2]};
  o[0] = (a + b).v + (-a).v;
}

extern "C" __global__ void range(int *o) {
  ns::R r{{o[1], o[2]}};
  int sum = 0;
  for (int x : r)
    sum += x;
  o[0] = sum;
}
