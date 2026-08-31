//===- MultiTargetContext.h - State of a multi-target compile ---*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// State a compilation for several targets at once keeps beside its AST. That
// is the copies of declarations made for some of the targets, how targets are
// partitioned by what an analysis consumed, specializations keyed by target,
// and the bodies, definitions and default arguments each target uses.
//
// ASTContext owns one only for such a compilation. The targets themselves,
// their numbering and the current target stay with ASTContext, which ordinary
// compiles use too.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_AST_MULTITARGETCONTEXT_H
#define LLVM_CLANG_AST_MULTITARGETCONTEXT_H

#include "clang/AST/ASTContext.h"
#include "clang/AST/TargetSet.h"
#include "llvm/ADT/StringExtras.h"
#include <optional>

namespace clang {

class TargetMemberTable;

class MultiTargetContext {
  friend class ASTContext;
  ASTContext &Ctx;

public:
  explicit MultiTargetContext(ASTContext &Ctx) : Ctx(Ctx) {}
  MultiTargetContext(const MultiTargetContext &) = delete;
  MultiTargetContext &operator=(const MultiTargetContext &) = delete;

  /// The counterparts each target has of an entity, recorded where they are
  /// made.
  bool recordsTargetMembers() const { return Members != nullptr; }
  LLVM_ABI void startRecordingTargetMembers();
  /// Whether -multi-target-verify-members reports where other rules that
  /// pick each target's declaration disagree with the recorded counterparts.
  LLVM_ABI bool verifiesTargetMembers() const;
  /// \p A and \p B are counterparts of one entity.
  void joinTargetMembers(const Decl *A, const Decl *B) {
    if (Members)
      joinTargetMembersImpl(A, B);
  }
  /// \p Spec is a specialization of \p Template, and so a counterpart of the
  /// specializations with \p Args of \p Template's counterparts.
  void noteTargetSpecialization(const Decl *Template,
                                ArrayRef<TemplateArgument> Args,
                                const Decl *Spec) {
    if (Members)
      noteTargetSpecializationImpl(Template, Args, Spec);
  }
  /// \p D, a counterpart made for target \p Variant, is that target's.
  void noteTargetMemberMadeFor(const Decl *D, unsigned Variant) {
    if (Members)
      noteTargetMemberMadeForImpl(D, Variant);
  }
  /// The counterpart of \p D that target \p Variant compiles. Null if
  /// \p D's entity has no other counterpart or none is \p Variant's.
  /// \p Ambiguous is set if several are.
  LLVM_ABI const Decl *getTargetMember(const Decl *D, unsigned Variant,
                                       bool *Ambiguous = nullptr) const;
  /// Whether \p D is target \p Variant's counterpart of its entity, or
  /// none if nothing recorded tells.
  LLVM_ABI std::optional<bool> isTargetMemberFor(const Decl *D,
                                                 unsigned Variant) const;
  /// The counterpart of \p D that is target \p Variant's own, not one
  /// standing in for it. Null if there is none, or several.
  LLVM_ABI const Decl *getOwnTargetMember(const Decl *D,
                                          unsigned Variant) const;
  /// Whether \p A and \p B are one counterpart, a declaration and its
  /// redeclaration.
  LLVM_ABI bool isSameTargetMember(const Decl *A, const Decl *B) const;
  /// The entity \p D is a counterpart of, if it has several, for reports.
  LLVM_ABI const void *getTargetMemberEntity(const Decl *D) const;
  /// Every counterpart of \p D's entity.
  LLVM_ABI void getTargetMembers(const Decl *D,
                                 SmallVectorImpl<const Decl *> &Out) const;
  /// Appends \p Line to the -multi-target-verify-members report.
  LLVM_ABI void reportTargetMembers(StringRef Line) const;
  /// \p D for such a report: kind, name, location, targets and key.
  LLVM_ABI std::string describeTargetMember(const Decl *D) const;
  /// Reports where \p Chosen, what \p What picked as \p Variant's
  /// counterpart of \p D, is not the recorded one.
  LLVM_ABI void checkTargetMemberChoice(StringRef What, const Decl *D,
                                        const Decl *Chosen,
                                        unsigned Variant) const;

private:
  std::shared_ptr<TargetMemberTable> Members;
  LLVM_ABI void joinTargetMembersImpl(const Decl *A, const Decl *B);
  LLVM_ABI void noteTargetSpecializationImpl(const Decl *Template,
                                             ArrayRef<TemplateArgument> Args,
                                             const Decl *Spec);
  LLVM_ABI void noteTargetMemberMadeForImpl(const Decl *D, unsigned Variant);
  /// How strongly \p M, a counterpart of an entity, is target \p Variant's.
  /// 0 if it is not.
  int rankTargetMember(const Decl *M, unsigned Variant) const;
  /// The targets \p M, a counterpart of an entity, is for, if not every
  /// target.
  std::optional<TargetSet> getTargetMemberTargets(const Decl *M) const;
  /// The targets \p M itself is for, not those of what encloses it.
  std::optional<TargetSet> getOwnTargetMemberTargets(const Decl *M) const;
  /// Whether \p M is a specialization, or a member of one, whose arguments
  /// name a local class of a function whose counterpart for target
  /// \p Variant is another.
  bool namesOtherTargetsLocalClass(const Decl *M, unsigned Variant) const;
  mutable unsigned ArgumentClassDepth = 0;

public:
public:
  /// The two fully-resolved CallExprs a CUDA/HIP overload resolution would
  /// have built under CUDAIsDevice == false and == true, for a call whose
  /// resolution depends on the ambient CUDAIsDevice value. Each side is a
  /// complete, independently argument-converted CallExpr rather than just an
  /// alternate callee, because the two candidates may have unrelated
  /// signatures (e.g. `int max(int,int)` vs `float max(float,float)`).
  /// Swapping only the callee would leave wrongly-typed argument conversions
  /// in place. Keyed by the original CallExpr, which CodeGen replaces whole
  /// with the side of the target variant it compiles.
  struct CUDADualSideCall {
    const CallExpr *HostCall;
    const CallExpr *DeviceCall;
  };

private:
  llvm::DenseMap<const CallExpr *, CUDADualSideCall> CUDAAmbiguousCalls;
  SmallVector<std::string, 4> TargetNames;

private:
  /// A copy marked TargetVariantRedundant by merging equivalent variants,
  /// mapped to the copy it was merged into. Code analysed before the merge
  /// can name the redundant copy.
  llvm::DenseMap<const Decl *, const Decl *> TargetMergeSurvivors;

  /// Bodies of a function definition parsed again for some of its targets,
  /// each with the targets it stands for. The definition's own body stands
  /// for the others.
  llvm::DenseMap<const FunctionDecl *,
                 SmallVector<std::pair<TargetSet, Stmt *>, 2>>
      TargetBodies;

  /// Device code instantiated for targets that might not compile it, which
  /// did not compile for some, with what each of those reported.
  llvm::DenseMap<
      const FunctionDecl *,
      SmallVector<std::pair<TargetSet, SmallVector<PartialDiagnosticAt, 2>>, 1>>
      FailedTargetInstantiations;

  /// Specializations of one target's copy of a function template, in the
  /// order they were made.
  SmallVector<FunctionDecl *, 0> TargetCopySpecializations;
  /// Declarations re-parsed per target, and the shared ones they were
  /// re-parsed from.
  llvm::DenseSet<const Decl *> ReparseCopies;
  /// Explicit specializations some targets declare and others do not, by
  /// their template, each with the declaration whose targets have it. That is
  /// a member's for a class specialization with an explicitly specialized
  /// member.
  llvm::DenseMap<const Decl *, SmallVector<std::pair<Decl *, const Decl *>, 1>>
      TargetExplicitSpecializations;
  /// Explicit specializations parsed for some targets, as above, until the
  /// alternatives they were parsed in are merged.
  SmallVector<std::tuple<const Decl *, Decl *, const Decl *>, 0>
      PendingTargetExplicitSpecializations;
  /// Every explicit specialization of a class template, by its template. One
  /// no target claims is every target's, also where the template's other
  /// specializations are keyed by target.
  llvm::DenseMap<const Decl *, SmallVector<Decl *, 1>> ExplicitSpecializations;

public:
  /// A copy of a function merged into another before its body was parsed.
  /// Its body is still that of its own targets.
  struct PendingTargetBody {
    Decl *Survivor;
    TargetSet Targets;
    unsigned Variant;
  };

private:
  /// See PendingTargetBody, by the merged copy.
  llvm::DenseMap<const Decl *, PendingTargetBody> PendingTargetBodies;
  /// The targets whose bodies a function has from copies merged into it.
  llvm::DenseMap<const Decl *, TargetSet> MergedBodyTargets;
  /// The target variant of the arm a function with merged bodies came from,
  /// whose own body it keeps.
  llvm::DenseMap<const Decl *, unsigned> MergedBodyOwnVariant;

  /// Records which target variant a class template specialization's pattern
  /// was tagged for. A nested lookup while instantiating one of the
  /// specialization's own members has no enclosing FunctionDecl to consult,
  /// as CurContext is the specialization itself. Visibility checks then walk
  /// CurContext looking for an entry here instead of defaulting to the host
  /// variant.
  llvm::DenseMap<const ClassTemplateSpecializationDecl *, unsigned>
      TargetVariantForSpecialization;

  /// Variables a device compilation would implicitly make __constant__,
  /// recorded instead of adding the attribute when a host-primary multi-target
  /// Sema analyses them. The host must keep treating them as host variables,
  /// while each aux target's CodeGen emits them as a device compilation would.
  llvm::DenseSet<const VarDecl *> ImplicitAuxDeviceConstants;

  /// The target a class template specialization was keyed by when it was
  /// created. It is completed under that target, whichever target first needs
  /// its definition, so its body is the one of the copy its identity belongs
  /// to.
  llvm::DenseMap<const ClassTemplateSpecializationDecl *, unsigned>
      SpecializationKeyVariant;

  /// Target dependence results that are settled, and the declarations under
  /// evaluation, by position on the stack, with whether each one's definition
  /// is complete.
  mutable llvm::DenseMap<const Decl *, unsigned> TargetDependenceCache;
  mutable llvm::DenseMap<const Decl *, unsigned> TargetDependenceIndex;
  mutable SmallVector<std::pair<const Decl *, bool>, 16> TargetDependenceStack;
  mutable unsigned TargetDependenceLowLink = ~0u;
  mutable llvm::SmallPtrSet<const Decl *, 8> TargetDependenceAwaitingDefinition;
  llvm::SmallSetVector<const Decl *, 4> TargetDependenceRecheck;
  llvm::SmallSetVector<const Decl *, 4> TargetDependenceEscalated;
  llvm::SetVector<const Decl *> TemplatesWithUnkeyedSpecializations;
  void noteTargetDependenceEscalation();

  /// Whether a declaration without a tag of its own is a target-divergent
  /// source. Only such declarations need their siblings looked up.
  mutable llvm::DenseMap<const NamedDecl *, bool> UntaggedTargetSourceCache;

  /// See TargetKeySuppressionRAII.
  bool TargetKeysSuppressed = false;

  /// See HostKernelKeyRAII.
  bool KernelsKeyedForHost = false;
  /// See HostViewRAII.
  bool HostViewOfDeviceCode = false;
  /// Told when the AST consumes an input that differs between targets.
  void (*TargetInputHook)(void *, char, unsigned, const Decl *) = nullptr;
  void *TargetInputHookCtx = nullptr;
  unsigned TargetInputsSuspended = 0;

public:
  /// An input consumed while parsing a declaration for one target.
  struct ParseInput {
    char Kind;
    /// Consumed by a member, not by the declaration itself.
    bool FromMember;
    /// A TargetPartition.
    unsigned Targets;
    std::string What;
  };

private:
  /// The inputs each declaration consumed. Only kept when JoinAuditPath is
  /// set.
  llvm::DenseMap<const Decl *, SmallVector<ParseInput, 2>> ParseInputs;
  /// The token class of each declaration. Only kept when JoinAuditPath is set.
  llvm::DenseMap<const Decl *, unsigned> TokenClasses;

  /// Declarations whose targets' copies are never merged.
  llvm::DenseSet<const Decl *> TargetCopiesKeptApart;

  /// Default arguments a target's own copy of a template gives a parameter.
  llvm::DenseMap<std::pair<const NamedDecl *, unsigned>, NamedDecl *>
      TargetDefaultArguments;
  llvm::DenseSet<const TemplateDecl *> TemplatesWithTargetDefaultArguments;

  /// The key each specialization was created with.
  llvm::DenseMap<const Decl *, unsigned> TargetInstantiationKeys;

  /// For a specialization keyed by the canonical device target, the variants
  /// that have a specialization of their own, as a bit mask.
  llvm::DenseMap<const Decl *, uint64_t> TargetInstanceReplacements;

  /// Sema supplies what only it can tell about the target being compiled for.
  unsigned (*InstantiationTargetHook)(void *) = nullptr;
  const FunctionDecl *(*TargetSpecializationMemberHook)(void *,
                                                        const FunctionDecl *,
                                                        unsigned) = nullptr;
  void *InstantiationTargetHookCtx = nullptr;

  mutable llvm::DenseMap<const NamedDecl *, unsigned>
      TargetDivergentLayoutCache;
  mutable llvm::DenseMap<const RecordDecl *, unsigned> RecordShapeCache;
  mutable llvm::DenseMap<const CXXRecordDecl *, size_t>
      RecordDeclarationShapeCache;
  /// Declarations analysed once for every target although what they consumed
  /// differs, with the targets that tells apart and the declaration kept
  /// shared.
  llvm::DenseMap<const Decl *, std::pair<unsigned, const Decl *>> KeptShared;
  /// The classes standing for others in a mangled name's substitutions.
  mutable llvm::DenseMap<const CXXRecordDecl *, const CXXRecordDecl *>
      ManglingEquivalents;
  mutable llvm::StringMap<const CXXRecordDecl *> ManglingEquivalentByShape;
  mutable llvm::DenseMap<const Type *, QualType> ManglingEquivalentTypes;

  /// Each target partition seen, as the class of each target variant (index
  /// Variant - 1), classes numbered in order of appearance.
  mutable SmallVector<SmallVector<uint8_t, 8>, 8> TargetPartitions;
  mutable llvm::StringMap<unsigned> TargetPartitionIndex;
  /// For a specialization of a copy standing for several targets, the target
  /// it is for.
  llvm::DenseMap<const Decl *, TargetSet> SpecializationTargets;
  /// For a specialization of a template keyed by target, the target it was
  /// made for, which its identity keeps wherever it is looked up from.
  llvm::DenseMap<const Decl *, unsigned> TemplateTargetKeys;

  /// The definitions of a member function per target, indexed by target
  /// variant.
  struct TargetMemberDefinitions {
    unsigned Dependence = 0;
    SmallVector<const FunctionDecl *, 4> ByVariant;
  };
  mutable llvm::DenseMap<const FunctionDecl *, TargetMemberDefinitions>
      TargetMemberDefinitionsCache;
  const TargetMemberDefinitions *
  getTargetMemberDefinitions(const FunctionDecl *FD) const;

  /// Side-table storage for Decl::TargetVariant (bits 0-5) and
  /// TargetVariantIsReparseOrigin (bit 6), keeping both off Decl's own
  /// bitfields. Only populated for a Decl that has actually been tagged.
  /// Ordinary compiles insert nothing since tagging only happens behind
  /// AllowTargetVariantDecls.
  llvm::DenseMap<const Decl *, uint8_t> DeclTargetVariantStorage;

  /// For a declaration that is a copy for several targets (bit 7 of its
  /// DeclTargetVariantStorage entry), the targets. Its TargetVariant is the
  /// first of them.
  llvm::DenseMap<const Decl *, TargetSet> DeclTargetSets;

public:
  /// Record that \p CallE's resolution was ambient-dependent. An HD-context
  /// caller's overload pick would differ between CUDAIsDevice == false and
  /// == true. See CUDAAmbiguousCalls.
  void setCUDADualSideCall(const CallExpr *CallE, const CallExpr *HostCall,
                           const CallExpr *DeviceCall) {
    CUDAAmbiguousCalls[CallE] = {HostCall, DeviceCall};
  }

  /// Look up \p CallE's ambient-dependent dual-side resolution, if any.
  /// Returns null in the common case where no ambiguity was recorded.
  const CUDADualSideCall *getCUDADualSideCall(const CallExpr *CallE) const {
    auto It = CUDAAmbiguousCalls.find(CallE);
    return It == CUDAAmbiguousCalls.end() ? nullptr : &It->second;
  }

  /// See ReparseCopies.
  void noteReparseCopy(const Decl *D) { ReparseCopies.insert(D); }
  bool isReparseCopy(const Decl *D) const { return ReparseCopies.count(D); }

  /// See PendingTargetBody.
  void notePendingTargetBody(const Decl *Copy, Decl *Survivor,
                             TargetSet Targets, unsigned Variant,
                             unsigned SurvivorVariant) {
    PendingTargetBodies[Copy] = {Survivor, Targets, Variant};
    MergedBodyTargets[Survivor] = MergedBodyTargets.lookup(Survivor) | Targets;
    MergedBodyOwnVariant[Survivor] = SurvivorVariant;
  }
  /// See MergedBodyOwnVariant, or 0 if \p Survivor has no merged bodies.
  unsigned getMergedBodyOwnVariant(const Decl *Survivor) const {
    return MergedBodyOwnVariant.lookup(Survivor);
  }
  std::optional<PendingTargetBody> takePendingTargetBody(const Decl *Copy) {
    auto It = PendingTargetBodies.find(Copy);
    if (It == PendingTargetBodies.end())
      return std::nullopt;
    PendingTargetBody Pending = It->second;
    PendingTargetBodies.erase(It);
    return Pending;
  }
  /// See MergedBodyTargets.
  TargetSet getMergedBodyTargets(const Decl *Survivor) const {
    return MergedBodyTargets.lookup(Survivor);
  }

  /// See ExplicitSpecializations.
  void noteExplicitSpecialization(const Decl *Template, Decl *Spec) {
    ExplicitSpecializations[Template->getCanonicalDecl()].push_back(Spec);
  }
  ArrayRef<Decl *> getExplicitSpecializations(const Decl *Template) const {
    auto It = ExplicitSpecializations.find(Template->getCanonicalDecl());
    return It == ExplicitSpecializations.end() ? ArrayRef<Decl *>()
                                               : ArrayRef<Decl *>(It->second);
  }

  /// See PendingTargetExplicitSpecializations.
  void noteTargetExplicitSpecialization(const Decl *Template, Decl *Spec,
                                        const Decl *Tagged) {
    PendingTargetExplicitSpecializations.push_back(
        {Template->getCanonicalDecl(), Spec, Tagged});
  }
  /// Keeps those of the pending explicit specializations some targets lack,
  /// once the alternatives they were parsed in are merged.
  LLVM_ABI void resolveTargetExplicitSpecializations();
  /// Whether some target has an explicit specialization of \p Template that
  /// others do not, which makes its specializations each target's own.
  LLVM_ABI bool hasTargetExplicitSpecializations(const Decl *Template) const;
  /// The explicit specialization of \p Template for \p Args that \p Variant
  /// has where only some targets have it, or null.
  LLVM_ABI Decl *
  getTargetExplicitSpecialization(const Decl *Template,
                                  ArrayRef<TemplateArgument> Args,
                                  unsigned Variant) const;

  /// See TargetCopySpecializations.
  void noteTargetCopySpecialization(FunctionDecl *Spec) {
    TargetCopySpecializations.push_back(Spec);
  }
  ArrayRef<FunctionDecl *> getTargetCopySpecializations() const {
    return TargetCopySpecializations;
  }

  /// Names target \p Variant in AST dumps.
  void setTargetName(unsigned Variant, StringRef Name) {
    if (TargetNames.size() <= Variant)
      TargetNames.resize(Variant + 1);
    TargetNames[Variant] = Name.str();
  }
  /// What target \p Variant is called in AST dumps.
  std::string getTargetName(unsigned Variant) const {
    return Variant < TargetNames.size() && !TargetNames[Variant].empty()
               ? TargetNames[Variant]
               : std::to_string(Variant);
  }
  /// The names of \p Targets, for AST dumps.
  SmallVector<std::string, 4> getTargetNames(TargetSet Targets) const {
    SmallVector<std::string, 4> Names;
    unsigned Last =
        TargetNames.empty() ? TargetSet::MaxVariant : TargetNames.size() - 1;
    for (unsigned V = 1; V <= Last; ++V)
      if (Targets.contains(V))
        Names.push_back(getTargetName(V));
    return Names;
  }
  /// \p Targets as `{name,...}`, for AST dumps.
  std::string describeTargets(TargetSet Targets) const {
    return "{" + llvm::join(getTargetNames(Targets), ",") + "}";
  }

  /// Record that \p Redundant was merged into \p Survivor. See
  /// TargetMergeSurvivors.
  void setTargetMergeSurvivor(const Decl *Redundant, const Decl *Survivor) {
    TargetMergeSurvivors[Redundant] = Survivor;
  }

  /// The copy \p D was merged into, if it was.
  const Decl *getTargetMergeSurvivor(const Decl *D) const {
    return TargetMergeSurvivors.lookup(D);
  }

  /// See TargetBodies.
  void addTargetBody(const FunctionDecl *Definition, TargetSet Targets,
                     Stmt *Body) {
    TargetBodies[Definition].push_back({Targets, Body});
  }
  ArrayRef<std::pair<TargetSet, Stmt *>>
  getTargetBodies(const FunctionDecl *Definition) const {
    auto It = TargetBodies.find(Definition);
    return It == TargetBodies.end()
               ? ArrayRef<std::pair<TargetSet, Stmt *>>()
               : ArrayRef<std::pair<TargetSet, Stmt *>>(It->second);
  }
  /// See FailedTargetInstantiations.
  const decltype(FailedTargetInstantiations) &
  getFailedTargetInstantiations() const {
    return FailedTargetInstantiations;
  }
  /// See FailedTargetInstantiations.
  void addFailedTargetInstantiation(const FunctionDecl *FD, TargetSet Targets,
                                    ArrayRef<PartialDiagnosticAt> Diags) {
    FailedTargetInstantiations[FD].push_back(
        {Targets, SmallVector<PartialDiagnosticAt, 2>(Diags)});
  }
  /// What instantiating \p FD for \p Variant reported, if it did not
  /// compile for it.
  ArrayRef<PartialDiagnosticAt>
  getFailedTargetInstantiation(const FunctionDecl *FD, unsigned Variant) const {
    if (LLVM_LIKELY(FailedTargetInstantiations.empty()))
      return {};
    auto It = FailedTargetInstantiations.find(FD);
    if (It == FailedTargetInstantiations.end())
      return {};
    for (const auto &[Targets, Diags] : It->second)
      if (Targets.contains(Variant))
        return Diags;
    return {};
  }
  /// The body \p Definition has for \p Variant. That is its own, or one
  /// parsed again for targets including \p Variant.
  Stmt *getBodyForTarget(const FunctionDecl *Definition,
                         unsigned Variant) const {
    if (LLVM_LIKELY(TargetBodies.empty()))
      return Definition->getBody();
    for (const auto &[Targets, Body] : getTargetBodies(Definition))
      if (Targets.contains(Variant))
        return Body;
    return Definition->getBody();
  }


  /// Record that \p CTSD was instantiated from a pattern tagged for target
  /// variant \p Variant. See TargetVariantForSpecialization. A no-op if
  /// \p Variant is 0, an untagged pattern.
  void
  setTargetVariantForSpecialization(const ClassTemplateSpecializationDecl *CTSD,
                                    unsigned Variant) {
    if (Variant)
      TargetVariantForSpecialization[CTSD] = Variant;
  }

  /// Look up which target variant \p CTSD's pattern was tagged for, if any.
  /// Returns 0 for an untagged, ordinary specialization.
  unsigned getTargetVariantForSpecialization(
      const ClassTemplateSpecializationDecl *CTSD) const {
    auto It = TargetVariantForSpecialization.find(CTSD);
    return It == TargetVariantForSpecialization.end() ? 0 : It->second;
  }

  /// How a declaration's meaning depends on the target it is compiled for, in
  /// a multi-target compilation. It may not depend on it at all, depend only
  /// on host versus device (TDK_Side, e.g. a constexpr function whose body
  /// tests __HIP_DEVICE_COMPILE__), or also on the device architecture
  /// (TDK_Arch, e.g. one reading a macro naming the processor). A template
  /// depends on the target if anything its definition names, including
  /// default arguments, other templates and constexpr functions it can
  /// evaluate, does. Calls evaluated at run time are not followed, as each
  /// target's CodeGen resolves them by name.
  enum TargetDependenceKind : uint8_t {
    TDK_None = 0,
    TDK_Side = 1,
    TDK_Arch = 2
  };
  LLVM_ABI TargetDependenceKind getTargetDependence(const Decl *D) const;

  using TargetPartition = clang::TargetPartition;
  LLVM_ABI TargetPartition getTargetPartition(const Decl *D) const;
  LLVM_ABI TargetPartition getLayoutTargetPartition(const NamedDecl *D) const;
  LLVM_ABI TargetPartition
  getMemberTargetPartition(const FunctionDecl *FD) const;
  LLVM_ABI TargetPartition
  getDefaultArgumentTargetPartition(const TemplateDecl *TD) const;

  LLVM_ABI TargetDependenceKind
  getTargetDependenceKind(TargetPartition P) const;
  /// The partition that tells apart what either of \p A and \p B does.
  LLVM_ABI TargetPartition refineTargetPartition(TargetPartition A,
                                                 TargetPartition B) const;
  /// The partition telling targets apart by their answers, as given by
  /// \p Answer or compared by \p Same.
  LLVM_ABI TargetPartition partitionTargetsByAnswer(
      llvm::function_ref<llvm::hash_code(unsigned Variant)> Answer) const;
  LLVM_ABI TargetPartition partitionTargetsBy(
      llvm::function_ref<bool(unsigned A, unsigned B)> Same) const;
  /// \p P if it tells apart what \p Kind says, else the coarsest partition
  /// that does. That is every target alike, the host apart from the devices,
  /// or every target apart.
  LLVM_ABI TargetPartition reconcileTargetPartition(
      TargetPartition P, TargetDependenceKind Kind) const;
  LLVM_ABI bool isFinestTargetPartition(TargetPartition P) const;
  /// Whether \p P tells targets \p A and \p B apart.
  LLVM_ABI bool separatesTargets(TargetPartition P, unsigned A,
                                 unsigned B) const;
  /// The body a constant expression calling \p Definition evaluates, where
  /// it was parsed again for some targets. That is the body of the target the
  /// code is compiled for, or null if that is its own. Notes the use.
  LLVM_ABI Stmt *getTargetBodyForEvaluation(const FunctionDecl *Definition,
                                            bool InConstantContext) const;
  /// The targets \p P does not tell apart from \p Variant.
  LLVM_ABI TargetSet getTargetClass(TargetPartition P, unsigned Variant) const;

  /// The target a specialization of \p Template requested by \p Variant is
  /// made for. That is \p Variant, or the first target of \p Template where it
  /// is a copy standing for several targets that \p Variant is not among.
  /// Every target has its own, as a specialization names types keyed by
  /// target.
  LLVM_ABI unsigned getSpecializationTarget(const Decl *Template,
                                            unsigned Variant) const;
  /// The targets of \p Template, a copy standing for several, that a
  /// specialization keyed \p Key stands for. A key that tells only the host
  /// from the devices stands for every device of the copy.
  LLVM_ABI TargetSet getInstantiationKeyTargets(const Decl *Template,
                                                unsigned Key) const;
  /// Which targets' copies of \p RD, a class copied per target, declare the
  /// same bases and members, and initialize their fields alike.
  LLVM_ABI TargetPartition getRecordShapePartition(const RecordDecl *RD) const;
  /// A hash of what \p RD, a class definition, declares, its static members'
  /// initializers included.
  LLVM_ABI size_t getRecordDeclarationShape(const CXXRecordDecl *RD) const;
  /// Notes that \p D was analysed once for every target although what it
  /// consumed differs between the targets \p P tells apart. \p D is \p Root,
  /// kept shared, or a declaration naming it.
  void noteKeptShared(const Decl *D, TargetPartition P, const Decl *Root) {
    auto &[Kept, KeptRoot] = KeptShared[D->getCanonicalDecl()];
    Kept = refineTargetPartition(Kept, P);
    if (!KeptRoot)
      KeptRoot = Root;
  }
  bool hasKeptShared() const { return !KeptShared.empty(); }
  /// The targets told apart by what \p D, kept shared, consumed, and the
  /// declaration kept shared, or 0 and null.
  std::pair<TargetPartition, const Decl *> getKeptShared(const Decl *D) const {
    return KeptShared.lookup(D->getCanonicalDecl());
  }
  /// Calls \p Found for each declaration kept shared that \p D is, is in, or
  /// was instantiated from.
  LLVM_ABI void forEachKeptSharedPart(
      const Decl *D,
      llvm::function_ref<void(const Decl *Part, TargetPartition, const Decl *)>
          Found) const;
  /// The class standing for \p RD in a mangled name's substitutions. Targets'
  /// specializations of the same template with the same arguments, and
  /// classes declared in them, mangle alike and are one entity to the other
  /// targets' compilations.
  /// Gated on the compilation, as each target's code generation sees its own
  /// language options.
  const CXXRecordDecl *getManglingEquivalent(const CXXRecordDecl *RD) const {
    return LLVM_LIKELY(!Ctx.MultiTargetCompile) ? RD
                                                : getManglingEquivalentImpl(RD);
  }
  /// \p T with each class in it replaced by its mangling equivalent.
  QualType getManglingEquivalent(QualType T) const {
    return LLVM_LIKELY(!Ctx.MultiTargetCompile) ? T
                                                : getManglingEquivalentImpl(T);
  }
  /// Which targets see copies of \p CTD that declare the same things, member
  /// bodies aside, which each target compiles its own of. Member initializers
  /// count.
  LLVM_ABI TargetPartition
  getClassTemplateShapePartition(const ClassTemplateDecl *CTD) const;
  /// Which targets the default template arguments of \p TD tell apart, by
  /// what they name and by their own copies.
  LLVM_ABI TargetPartition
  getDefaultArgumentDependence(const TemplateDecl *TD) const;
  void setSpecializationTargets(const Decl *Spec, TargetSet Targets) {
    SpecializationTargets[Spec] = Targets;
  }
  /// The targets recorded for \p D or the specialization enclosing it, if
  /// any.
  LLVM_ABI std::optional<TargetSet>
  getRecordedSpecializationTargets(const Decl *D) const;
  /// \p Targets, narrowed to those recorded for \p D, if any.
  TargetSet narrowToSpecializationTargets(const Decl *D,
                                          TargetSet Targets) const {
    if (std::optional<TargetSet> Recorded =
            getRecordedSpecializationTargets(D))
      if (!((Targets & *Recorded) == TargetSet()))
        return Targets & *Recorded;
    return Targets;
  }
  /// The targets of \p D, a member instantiated for target \p Variant. They
  /// are those of the copy of the class it is a member of, if that is
  /// \p Variant's.
  LLVM_ABI TargetSet getMemberInstantiationTargets(const Decl *D,
                                                   unsigned Variant) const;

private:
  TargetPartition internTargetPartition(ArrayRef<uint8_t> ClassOf) const;

public:

  /// How the layout of \p D, one target's copy of a class or class template,
  /// depends on the target.
  LLVM_ABI TargetDependenceKind
  getLayoutTargetDependence(const NamedDecl *D) const;

  /// \p D, a function or class, is now defined. A result computed while it
  /// had no definition is stale, as is everything that depended on it.
  LLVM_ABI void noteTargetDependenceDefinition(const Decl *D);

  /// Settles the target dependence deferred until a class's inline member
  /// functions had been parsed.
  LLVM_ABI void recheckTargetDependence();

  /// A specialization of \p Template was made without a target key.
  LLVM_ABI void noteUnkeyedSpecialization(const Decl *Template);

  /// Templates found to depend on the target only after some of their
  /// specializations were made without a key.
  bool hasTargetDependenceEscalations() const {
    return !TargetDependenceEscalated.empty();
  }
  llvm::SmallVector<const Decl *, 4> takeTargetDependenceEscalations() {
    auto Result = TargetDependenceEscalated.takeVector();
    return llvm::SmallVector<const Decl *, 4>(Result.begin(), Result.end());
  }

  /// Whether \p ND is one target's copy of a function, variable or
  /// enumerator whose tokens differ between targets, and which can be
  /// evaluated at compile time. Such declarations are the source of every
  /// target dependence.
  LLVM_ABI bool isTargetDivergentSource(const NamedDecl *ND) const;

  /// Every target's copy of \p ND, \p ND included. These are the declarations
  /// parsed from the same tokens, or from the other arms of the #if it is in,
  /// and for a member of a class whose definition differs between targets,
  /// the same member of each target's copy of the class.
  LLVM_ABI void
  getTargetCopies(const NamedDecl *ND,
                  SmallVectorImpl<const NamedDecl *> &Copies) const;
  /// \p ND's copy for \p Variant, or null if it has none.
  LLVM_ABI const NamedDecl *getCopyFor(const NamedDecl *ND,
                                       unsigned Variant) const;

  /// Whether \p D is one target's copy of a function that the device
  /// architectures do not all have alike. One has no copy, or a copy of
  /// another type or for another CUDA target. Overload resolution can then
  /// pick differently per architecture.
  LLVM_ABI bool isArchDivergentFunction(const NamedDecl *D) const;

  /// Whether \p D is one target's copy of a class, or of a class template,
  /// whose fields or bases differ between targets, so that its layout does too.
  LLVM_ABI bool hasTargetDivergentLayout(const NamedDecl *D) const;
  LLVM_ABI bool hasSameTargetLayout(QualType A, QualType B,
                                    unsigned Depth = 0) const;

  /// For \p FD, a member function of a class copied per target, whether the
  /// same member of the targets' copies of the class is defined differently.
  /// Code naming the class names one copy for every target, so a constant
  /// expression calling the member depends on the target it is evaluated for.
  LLVM_ABI TargetDependenceKind
  getMemberTargetDependence(const FunctionDecl *FD) const;

  /// The definition a constant expression calling \p FD, defined by
  /// \p Definition, evaluates. That is the definition of the same member of
  /// the copy of the class for the target the code is compiled for, or of that
  /// target's specialization of a class template copied per target. It is
  /// null if that is \p Definition. The use is an input of the code evaluating
  /// it if \p InConstantContext, i.e. unless the evaluation is speculative.
  LLVM_ABI const FunctionDecl *
  getTargetDefinitionForEvaluation(const FunctionDecl *FD,
                                   const FunctionDecl *Definition,
                                   bool InConstantContext) const;
  LLVM_ABI const FunctionDecl *
  getTargetDefinitionForEvaluationImpl(const FunctionDecl *FD,
                                       const FunctionDecl *Definition,
                                       bool InConstantContext) const;

  /// The variable a constant expression reading \p VD, a static member of one
  /// target's copy of a class, evaluates. That is the same member of the copy
  /// for the target the code is compiled for, or null if that is \p VD.
  LLVM_ABI const VarDecl *
  getTargetVariableForEvaluation(const VarDecl *VD,
                                 bool InConstantContext) const;
  LLVM_ABI const VarDecl *
  getTargetVariableForEvaluationImpl(const VarDecl *VD,
                                     bool InConstantContext) const;

  /// Sema supplies the target the code currently being analysed or
  /// instantiated is compiled for. The AST cannot tell on its own, e.g.
  /// whether the enclosing function is device-only.
  void setInstantiationTargetHook(unsigned (*Hook)(void *), void *HookCtx) {
    InstantiationTargetHook = Hook;
    InstantiationTargetHookCtx = HookCtx;
  }
  /// \p Hook gives, for a member of a specialization of a class template
  /// copied per target, the definition of the same member of the
  /// specialization made for a given target.
  void setTargetSpecializationMemberHook(
      const FunctionDecl *(*Hook)(void *, const FunctionDecl *, unsigned)) {
    TargetSpecializationMemberHook = Hook;
  }
  unsigned getInstantiationTarget() const {
    if (InstantiationTargetHook)
      return InstantiationTargetHook(InstantiationTargetHookCtx);
    return std::max(Ctx.CurrentTargetVariant, 1u);
  }

  /// The key a specialization of \p Template requested now gets, or 0 if
  /// its specializations are shared by every target. The key is the host's
  /// (1), the devices' (the canonical device variant) when only the host
  /// differs, or one device architecture's when they differ among themselves.
  /// \p Args, if given, are the specialization's, whose classes can make it
  /// differ between architectures where the template itself does not.
  LLVM_ABI unsigned
  computeTargetInstantiationKey(const Decl *Template,
                                ArrayRef<TemplateArgument> Args = {}) const;

  /// The dependence of \p Template's specialization with \p Args. It is the
  /// template's, or architectures where an argument names a class
  /// specialization keyed by architecture.
  LLVM_ABI TargetDependenceKind getSpecializationTargetDependence(
      const Decl *Template, ArrayRef<TemplateArgument> Args) const;

  /// Whether specializations of \p Template are keyed by target at all.
  LLVM_ABI bool hasTargetInstantiationKeys(const Decl *Template) const;


  /// Passed as a profiling key, selects the specializations created without
  /// one. Those are explicit specializations, which every target shares.
  static constexpr unsigned UnkeyedTarget = ~0u;

  /// An explicit specialization is written once for every target, so it is
  /// not keyed, and neither is the specialization its declaration redeclares.
  class TargetKeySuppressionRAII {
    ASTContext &Ctx;
    bool Saved;

  public:
    explicit TargetKeySuppressionRAII(ASTContext &Ctx)
        : Ctx(Ctx), Saved(Ctx.getMultiTarget().TargetKeysSuppressed) {
      Ctx.getMultiTarget().TargetKeysSuppressed = true;
    }
    ~TargetKeySuppressionRAII() {
      Ctx.getMultiTarget().TargetKeysSuppressed = Saved;
    }
  };

  /// A kernel's specialization is keyed by the canonical device target, even
  /// where host code names it. While this is alive, one named by host code is
  /// keyed by the host instead, giving the host's own view of its signature.
  class HostKernelKeyRAII {
    ASTContext &Ctx;
    bool Saved;

  public:
    explicit HostKernelKeyRAII(ASTContext &Ctx)
        : Ctx(Ctx), Saved(Ctx.getMultiTarget().KernelsKeyedForHost) {
      Ctx.getMultiTarget().KernelsKeyedForHost = true;
    }
    ~HostKernelKeyRAII() { Ctx.getMultiTarget().KernelsKeyedForHost = Saved; }
  };
  bool areKernelsKeyedForHost() const { return KernelsKeyedForHost; }

  /// The host compilation of the regular pipeline analyses device code too,
  /// as the host sees it. While this is alive with \p Enable set, device code
  /// is instantiated that way. Device-only templates are then keyed by the
  /// host like any other.
  class HostViewRAII {
    ASTContext &Ctx;
    bool Saved;

  public:
    HostViewRAII(ASTContext &Ctx, bool Enable)
        : Ctx(Ctx), Saved(Ctx.getMultiTarget().HostViewOfDeviceCode) {
      Ctx.getMultiTarget().HostViewOfDeviceCode = Enable;
    }
    ~HostViewRAII() { Ctx.getMultiTarget().HostViewOfDeviceCode = Saved; }
  };
  bool isHostViewOfDeviceCode() const { return HostViewOfDeviceCode; }

  /// While a function template is specialized for a call from device-only
  /// code, the device that code is compiled for, or 0.
  unsigned DeviceCallerTarget = 0;
  void setHostViewOfDeviceCode(bool V) { HostViewOfDeviceCode = V; }

  /// Set while the primary target's code is generated, which no target scope
  /// marks.
  bool GeneratingPrimaryCode = false;

  /// Sema's hook for -mllvm -multi-target-audit, told when the AST consumes
  /// an input that differs between targets, e.g. constant evaluation of a
  /// per-target definition.
  void setTargetInputHook(void (*Hook)(void *, char, TargetPartition,
                                       const Decl *),
                          void *HookCtx) {
    TargetInputHook = Hook;
    TargetInputHookCtx = HookCtx;
  }
  /// \p Targets tells which targets get which answer.
  void recordTargetInput(char Kind, TargetPartition Targets,
                         const Decl *D) const {
    if (LLVM_UNLIKELY(TargetInputHook) && !TargetInputsSuspended)
      TargetInputHook(TargetInputHookCtx, Kind, Targets, D);
  }
  bool areTargetInputsSuspended() const { return TargetInputsSuspended; }
  bool isRecordingTargetInputs() const {
    return TargetInputHook && !TargetInputsSuspended;
  }

  /// For -mllvm -multi-target-audit-joins, where each merge of targets' copies
  /// reports whether the audit would have allowed it. Empty if not auditing.
  std::string JoinAuditPath;
  /// Whether the inputs consumed while parsing for one target are recorded
  /// as what would tell apart the targets of a group parsed once, or for
  /// JoinAuditPath.
  bool RecordGroupInputs = false;
  /// While set, TargetTagLog collects every declaration whose target tag is
  /// set, in order.
  bool LogTargetTags = false;
  std::vector<const Decl *> TargetTagLog;

  /// The definitions of a class, one per target, that are one type. Each
  /// target's code names the family's type and sees its own definition.
  /// \p Member, defined for \p Variant, joins the family of \p Existing.
  LLVM_ABI void addToTargetFamily(TagDecl *Member, unsigned Variant,
                                  const TagDecl *Existing);
  /// The declaration whose type every member of \p D's family has, or null
  /// if \p D is in no family.
  const TagDecl *getTargetFamilyRepresentative(const TagDecl *D) const {
    return TargetFamilyOf.lookup(D);
  }
  /// \p D's family's member for the target being analysed or emitted, or
  /// \p D if that target has none.
  LLVM_ABI TagDecl *getTargetFamilyDecl(TagDecl *D) const;
  /// \p D's family's member for \p Variant, or \p D if it has none.
  LLVM_ABI TagDecl *getTargetFamilyDeclFor(TagDecl *D, unsigned Variant) const;
  LLVM_ABI TagDecl *getTargetFamilyDeclForImpl(TagDecl *D,
                                               unsigned Variant) const;
  /// Notes \p T, a type of \p D, so it resolves to each target's member once
  /// \p D joins a family.
  LLVM_ABI void noteTagType(const TagDecl *D, const TagType *T);
  /// Parsing \p D for one target, or instantiating it, consumed an input of
  /// kind \p Kind (see Sema's TargetInputRecorder) telling \p Targets apart, or
  /// one of its members did if \p FromMember.
  LLVM_ABI void noteParseInput(const Decl *D, char Kind,
                               TargetPartition Targets, StringRef What,
                               bool FromMember);
  /// \p D was parsed as a unit, whatever it consumed.
  void noteParseUnit(const Decl *D) { ParseInputs[D]; }
  /// \p D was parsed for one target from tokens that are the same as those of
  /// every other copy in \p Class. The class is the first target whose tokens
  /// they were, or ReparseTokenClass for a declaration re-parsed per target.
  void noteTokenClass(const Decl *D, unsigned Class) {
    TokenClasses[D] = Class;
  }
  static constexpr unsigned ReparseTokenClass = ~0u;
  /// The token class of \p D, or of what it was instantiated from or is
  /// declared in, or 0 if unknown.
  LLVM_ABI unsigned getTokenClass(const Decl *D) const;
  /// What parsing \p D, or the declaration enclosing it that was parsed as a
  /// unit, consumed.
  LLVM_ABI SmallVector<ParseInput, 4> getParseInputList(const Decl *D) const;
  /// The targets those inputs tell apart.
  LLVM_ABI TargetPartition getParseInputs(const Decl *D) const;

  /// What the consumer (CodeGen) evaluates while it handles declarations is
  /// not an input of the code being analysed.
  class TargetInputSuspension {
    MultiTargetContext *MT;

  public:
    TargetInputSuspension(ASTContext &Ctx)
        : MT(Ctx.hasMultiTarget() ? &Ctx.getMultiTarget() : nullptr) {
      if (MT)
        ++MT->TargetInputsSuspended;
    }
    ~TargetInputSuspension() {
      if (MT)
        --MT->TargetInputsSuspended;
    }
  };

  /// \p D, one target's copy of a declaration re-parsed for each target,
  /// differs from the others in a way comparing them cannot see, so they are
  /// never merged.
  LLVM_ABI void keepTargetCopiesApart(const Decl *D);

  /// The template parameter whose default argument \p Param, of \p Template,
  /// has for target \p Variant. It is one of the target's own copy of the
  /// template, merged into \p Template though its default differs, e.g. one a
  /// macro gives each target a value of its own for. It is null if the
  /// default is Param's own.
  LLVM_ABI void setTargetDefaultArgument(const TemplateDecl *Template,
                                         const NamedDecl *Param,
                                         unsigned Variant, NamedDecl *Other);
  LLVM_ABI NamedDecl *getTargetDefaultArgument(const NamedDecl *Param,
                                               unsigned Variant) const;

  /// How \p TD's default arguments depend on the target.
  LLVM_ABI TargetDependenceKind
  getDefaultArgumentTargetDependence(const TemplateDecl *TD) const;
  bool areTargetCopiesKeptApart(const Decl *D) const {
    for (; D; D = dyn_cast_or_null<Decl>(D->getDeclContext()))
      if (TargetCopiesKeptApart.contains(D))
        return true;
    return false;
  }

  /// The key a specialization was created with, or 0. It is stored rather
  /// than recomputed, as the specialization's identity must not depend on
  /// where it is looked up from.
  unsigned getTargetInstantiationKey(const Decl *D) const {
    auto It = TargetInstantiationKeys.find(D);
    return It == TargetInstantiationKeys.end() ? 0 : It->second;
  }
  void setTargetInstantiationKey(const Decl *D, unsigned Key) {
    TargetInstantiationKeys[D] = Key;
  }
  /// Keys \p Spec, a specialization of a template keyed by target, by
  /// \p Key, whose target's only it is.
  void setTemplateTargetKey(const Decl *Spec, unsigned Key) {
    TemplateTargetKeys[Spec] = Key;
    SpecializationTargets[Spec] = TargetSet::single(Key);
  }
  /// The key \p Spec has from its template being keyed by target, or 0.
  unsigned getTemplateTargetKey(const Decl *Spec) const {
    auto It = TemplateTargetKeys.find(Spec);
    return It == TemplateTargetKeys.end() ? 0 : It->second;
  }
  /// Drops the key \p Spec has from its template being keyed by target,
  /// once the template no longer is.
  void dropTemplateTargetKey(const Decl *Spec) {
    if (TemplateTargetKeys.erase(Spec))
      SpecializationTargets.erase(Spec);
  }

  /// The target \p D, a specialization keyed by target, is for. That is the
  /// key it was made with, or for a class specialization the target ambient
  /// when it was made. 0 if it is not keyed.
  LLVM_ABI unsigned getSpecializationKey(const Decl *D) const;
  /// The target \p CTSD is keyed by if that is the target ambient when it
  /// was made rather than its arguments, else 0.
  LLVM_ABI unsigned getAmbientSpecializationKey(
      const ClassTemplateSpecializationDecl *CTSD) const;

  /// The key of \p D or of the innermost keyed specialization enclosing it,
  /// which \p Keyed is set to if given.
  LLVM_ABI unsigned
  getEffectiveTargetInstantiationKey(const Decl *D,
                                     const Decl **Keyed = nullptr) const;

  /// Whether \p D, a specialization keyed by target, is the one every device
  /// shares, its template differing only between the host and the devices.
  LLVM_ABI bool isSharedByDevices(const Decl *D) const;

  /// A specialization keyed by the canonical device variant is shared by
  /// every target that has no specialization of its own. \p Variant has one.
  void markTargetInstanceReplaced(const Decl *D, unsigned Variant) {
    TargetInstanceReplacements[D] |= uint64_t(1) << Variant;
  }

  /// The targets \p D, a specialization keyed by target or a member of one,
  /// is for. That is its key's target or, keyed by the canonical device,
  /// every target without a specialization of its own. Every target if \p D
  /// is not keyed.
  LLVM_ABI TargetSet getTargetInstantiationTargets(const Decl *D) const;

  /// See SpecializationKeyVariant.
  void setSpecializationKeyVariant(const ClassTemplateSpecializationDecl *CTSD,
                                   unsigned Variant) {
    SpecializationKeyVariant[CTSD] = Variant;
  }
  unsigned getSpecializationKeyVariant(
      const ClassTemplateSpecializationDecl *CTSD) const {
    auto It = SpecializationKeyVariant.find(CTSD);
    return It == SpecializationKeyVariant.end() ? 0 : It->second;
  }

  /// See ImplicitAuxDeviceConstants.
  void setImplicitAuxDeviceConstant(const VarDecl *VD) {
    ImplicitAuxDeviceConstants.insert(VD);
  }
  bool isImplicitAuxDeviceConstant(const VarDecl *VD) const {
    return ImplicitAuxDeviceConstants.contains(VD);
  }

  /// Get and set \p D's TargetVariant (bits 0-5) and
  /// TargetVariantIsReparseOrigin (bit 6), backed by DeclTargetVariantStorage
  /// instead of a Decl-object bitfield.
  static constexpr uint8_t DeclTargetVariantMask = 0x3f;
  static constexpr uint8_t DeclTargetVariantReparseOriginBit = 0x40;
  static constexpr uint8_t DeclTargetVariantSetBit = 0x80;
  static_assert(Decl::TargetVariantRedundant <= DeclTargetVariantMask);
  unsigned getDeclTargetVariant(const Decl *D) const {
    auto It = DeclTargetVariantStorage.find(D);
    return It == DeclTargetVariantStorage.end()
               ? 0
               : (It->second & DeclTargetVariantMask);
  }
  void setDeclTargetVariant(const Decl *D, unsigned V) {
    assert(V <= Decl::TargetVariantRedundant && "variant out of range");
    if (LLVM_UNLIKELY(LogTargetTags))
      TargetTagLog.push_back(D);
    uint8_t &Byte = DeclTargetVariantStorage[D];
    if (Byte & DeclTargetVariantSetBit)
      DeclTargetSets.erase(D);
    Byte = (Byte & ~(DeclTargetVariantMask | DeclTargetVariantSetBit)) |
           (V & DeclTargetVariantMask);
  }
  void setDeclTargetSet(const Decl *D, TargetSet Targets) {
    if (LLVM_UNLIKELY(LogTargetTags))
      TargetTagLog.push_back(D);
    uint8_t &Byte = DeclTargetVariantStorage[D];
    Byte = (Byte & ~DeclTargetVariantMask) | DeclTargetVariantSetBit |
           Targets.first();
    DeclTargetSets[D] = Targets;
  }
  TargetSet getDeclTargetSet(const Decl *D) const {
    auto It = DeclTargetVariantStorage.find(D);
    unsigned V = It == DeclTargetVariantStorage.end()
                     ? 0
                     : (It->second & DeclTargetVariantMask);
    if (!V)
      return TargetSet::all();
    if (V == Decl::TargetVariantRedundant)
      return TargetSet();
    if (It->second & DeclTargetVariantSetBit)
      return DeclTargetSets.lookup(D);
    return TargetSet::single(V);
  }
  bool getDeclTargetVariantIsReparseOrigin(const Decl *D) const {
    auto It = DeclTargetVariantStorage.find(D);
    return It != DeclTargetVariantStorage.end() &&
           (It->second & DeclTargetVariantReparseOriginBit);
  }
  void setDeclTargetVariantIsReparseOrigin(const Decl *D, bool V) {
    uint8_t &Byte = DeclTargetVariantStorage[D];
    if (V)
      Byte |= DeclTargetVariantReparseOriginBit;
    else
      Byte &= ~DeclTargetVariantReparseOriginBit;
  }

private:
  LLVM_ABI const CXXRecordDecl *
  getManglingEquivalentImpl(const CXXRecordDecl *RD) const;
  LLVM_ABI QualType getManglingEquivalentImpl(QualType T) const;

  /// Each family member's representative and each family's members, and the
  /// types of each tag, by canonical declaration.
  struct TargetFamilyMember {
    TagDecl *D;
    unsigned Variant;
  };
  llvm::DenseMap<const TagDecl *, const TagDecl *> TargetFamilyOf;
  llvm::DenseMap<const TagDecl *, SmallVector<TargetFamilyMember, 4>>
      TargetFamilies;
  llvm::DenseMap<const TagDecl *, SmallVector<const TagType *, 2>> TagTypesOf;
};

} // namespace clang

#endif // LLVM_CLANG_AST_MULTITARGETCONTEXT_H
