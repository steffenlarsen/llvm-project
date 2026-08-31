//===- TargetMembers.cpp - Each target's counterpart of an entity ---------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Records which declarations are counterparts of one entity for different
// targets where they are made, and answers which counterpart is a target's.
// Copies, merges, class families and specializations are recorded. A
// specialization's entity is its template's with its arguments. A member of a
// class is found in the counterparts of its class, unless recorded itself.
//
//===----------------------------------------------------------------------===//

#include "clang/AST/ASTContext.h"
#include "clang/AST/ASTLambda.h"
#include "clang/AST/Attr.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/MultiTargetContext.h"
#include "clang/Basic/MultiTargetDebugOptions.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/FoldingSet.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/SaveAndRestore.h"
#include "llvm/Support/raw_ostream.h"
#include <set>

using namespace clang;

namespace clang {

/// A union-find over declarations. Each class is an entity, and an entity's
/// derived entities, its specializations or members, are found by the class
/// and a key. When two entities join, so do their derived entities with equal
/// keys.
class TargetMemberTable {
public:
  std::optional<unsigned> lookup(const Decl *D) const {
    auto It = Index.find(D);
    if (It != Index.end())
      return It->second;
    return std::nullopt;
  }

  unsigned node(const Decl *D) {
    auto [It, New] = Index.try_emplace(D, Decls.size());
    if (New) {
      Decls.push_back(D);
      Parent.push_back(It->second);
      MembersOf.emplace_back(1, It->second);
      DerivedOf.emplace_back();
    }
    return It->second;
  }

  unsigned root(unsigned N) const {
    while (Parent[N] != N) {
      Parent[N] = Parent[Parent[N]];
      N = Parent[N];
    }
    return N;
  }

  void unite(unsigned A, unsigned B) {
    SmallVector<std::pair<unsigned, unsigned>, 4> Work{{A, B}};
    while (!Work.empty()) {
      auto [X, Y] = Work.pop_back_val();
      unsigned R = root(X), O = root(Y);
      if (R == O)
        continue;
      if (MembersOf[R].size() < MembersOf[O].size())
        std::swap(R, O);
      Parent[O] = R;
      MembersOf[R].append(MembersOf[O]);
      MembersOf[O].clear();
      // Derived entities with equal keys are one entity now.
      for (uint64_t Key : DerivedOf[O]) {
        auto It = Derived.find({O, Key});
        unsigned Child = It->second;
        Derived.erase(It);
        auto [Existing, New] = Derived.try_emplace({R, Key}, Child);
        if (New)
          DerivedOf[R].push_back(Key);
        else
          Work.push_back({Existing->second, Child});
      }
      DerivedOf[O].clear();
    }
  }

  /// Makes \p Child a member of the entity derived from \p Parent's by \p Key.
  void derive(const Decl *ParentDecl, uint64_t Key, const Decl *Child) {
    unsigned C = node(Child);
    unsigned P = root(node(ParentDecl));
    auto [It, New] = Derived.try_emplace({P, Key}, C);
    if (New)
      DerivedOf[P].push_back(Key);
    else
      unite(It->second, C);
  }

  ArrayRef<unsigned> members(unsigned N) const { return MembersOf[root(N)]; }
  const Decl *decl(unsigned N) const { return Decls[N]; }

  /// The targets each counterpart with no targets of its own was made for.
  llvm::DenseMap<const Decl *, TargetSet> MadeFor;
  /// The choices checkTargetMemberChoice reported, to report each once.
  std::set<std::tuple<const Decl *, unsigned, std::string>> Reported;

private:
  llvm::DenseMap<const Decl *, unsigned> Index;
  SmallVector<const Decl *, 0> Decls;
  mutable SmallVector<unsigned, 0> Parent;
  std::vector<SmallVector<unsigned, 1>> MembersOf;
  std::vector<SmallVector<uint64_t, 0>> DerivedOf;
  llvm::DenseMap<std::pair<unsigned, uint64_t>, unsigned> Derived;
};

} // namespace clang

/// \p T printed so that types that differ only in a defaulted template
/// argument differ, as their manglings do, and copies of a class do not.
static std::string printTargetMemberType(const ASTContext &Ctx, QualType T) {
  PrintingPolicy Policy = Ctx.getPrintingPolicy();
  Policy.SuppressDefaultTemplateArgs = false;
  return T.getCanonicalType().getAsString(Policy);
}

namespace {
/// A member of one copy of a class is paired with its counterpart in another
/// copy by its kind, name, parameter types and which special member it is,
/// and by its position among the members alike in these.
struct MemberKey {
  Decl::Kind Kind;
  DeclarationName Name;
  unsigned Arity = 0;
  unsigned Special = 0;
  unsigned Position = 0;
  const FunctionDecl *Function = nullptr;
  /// Printed only where members alike in everything else must be told apart.
  mutable std::optional<std::string> Params;

  explicit MemberKey(const NamedDecl *D)
      : Kind(D->getKind()), Name(D->getDeclName()) {
    Function = D->getAsFunction();
    if (!Function)
      return;
    Arity = Function->getNumParams() + 1;
    if (const auto *CD = dyn_cast<CXXConstructorDecl>(Function))
      Special = CD->isDefaultConstructor() | CD->isCopyConstructor() << 1 |
                CD->isMoveConstructor() << 2;
    else if (const auto *MD = dyn_cast<CXXMethodDecl>(Function))
      Special = MD->isCopyAssignmentOperator() << 3 |
                MD->isMoveAssignmentOperator() << 4;
  }
  const std::string &params() const {
    if (!Params) {
      Params.emplace();
      if (Function) {
        const ASTContext &Ctx = Function->getASTContext();
        for (const ParmVarDecl *P : Function->parameters())
          *Params += printTargetMemberType(Ctx, P->getType()) + ',';
      }
    }
    return *Params;
  }
  bool isAlike(const NamedDecl *D) const {
    if (D->getKind() != Kind || D->getDeclName() != Name)
      return false;
    MemberKey Other(D);
    return Arity == Other.Arity && Special == Other.Special &&
           (Arity <= 1 || params() == Other.params());
  }
};
} // namespace

/// The key of \p D in its class, or none if it is not a member of one.
static std::optional<MemberKey> getMemberKey(const NamedDecl *D) {
  const auto *Class = dyn_cast<CXXRecordDecl>(D->getDeclContext());
  if (!Class || Class->isLocalClass())
    return std::nullopt;
  // An out-of-line definition is placed by the declaration in the class.
  const NamedDecl *InClass = D;
  for (const Decl *R : D->redecls())
    if (R->getLexicalDeclContext() == Class &&
        R->getTargetVariant() == D->getTargetVariant())
      InClass = cast<NamedDecl>(R);
  MemberKey Key(InClass);
  for (const Decl *M : Class->decls()) {
    if (M == InClass)
      return Key;
    if (const auto *ND = dyn_cast<NamedDecl>(M); ND && Key.isAlike(ND))
      ++Key.Position;
  }
  return std::nullopt;
}

/// The member of \p Class with \p Key.
static const NamedDecl *getMemberByKey(const CXXRecordDecl *Class,
                                       const MemberKey &Key) {
  unsigned Position = 0;
  for (const Decl *M : Class->decls())
    if (const auto *ND = dyn_cast<NamedDecl>(M);
        ND && Key.isAlike(ND) && Position++ == Key.Position)
      return ND;
  return nullptr;
}

/// The key of a specialization with \p Args.
static uint64_t specializationKey(const ASTContext &Ctx,
                                  ArrayRef<TemplateArgument> Args) {
  llvm::FoldingSetNodeID ID;
  for (const TemplateArgument &Arg : Args)
    Arg.Profile(ID, Ctx);
  return uint64_t(ID.computeStableHash()) << 32 | ID.computeHash();
}

/// The node of \p D or of a redeclaration of it for the same targets.
static std::optional<unsigned> lookupMember(const TargetMemberTable &T,
                                            const Decl *D) {
  if (std::optional<unsigned> N = T.lookup(D))
    return N;
  for (const Decl *R : D->redecls())
    if (R != D && R->getTargetVariant() == D->getTargetVariant())
      if (std::optional<unsigned> N = T.lookup(R))
        return N;
  return std::nullopt;
}

static void collectMembers(const TargetMemberTable &T, const Decl *D,
                           SmallVectorImpl<const Decl *> &Out);

/// The members of the counterparts of \p D's class that are \p D's
/// counterparts.
static void collectClassMembers(const TargetMemberTable &T, const Decl *D,
                                SmallVectorImpl<const Decl *> &Out) {
  const auto *ND = dyn_cast<NamedDecl>(D);
  std::optional<MemberKey> Key = ND ? getMemberKey(ND) : std::nullopt;
  if (!Key)
    return;
  SmallVector<const Decl *, 4> Classes;
  collectMembers(T, cast<Decl>(D->getDeclContext()), Classes);
  if (Classes.size() < 2)
    return;
  for (const Decl *C : Classes)
    if (const auto *Class = dyn_cast<CXXRecordDecl>(C))
      if (const NamedDecl *M = getMemberByKey(Class, *Key))
        Out.push_back(M);
}

/// Every counterpart of \p D: those recorded with it, or for a member of a
/// class, the same member of the counterparts of the class.
static void collectMembers(const TargetMemberTable &T, const Decl *D,
                           SmallVectorImpl<const Decl *> &Out) {
  if (std::optional<unsigned> N = lookupMember(T, D)) {
    for (unsigned M : T.members(*N))
      Out.push_back(T.decl(M));
    return;
  }
  collectClassMembers(T, D, Out);
}

bool MultiTargetContext::verifiesTargetMembers() const {
  return Members && !multitarget::VerifyTargetMembers.empty();
}

void MultiTargetContext::startRecordingTargetMembers() {
  if (!Members)
    Members = std::make_shared<TargetMemberTable>();
}

/// Records \p D with the counterparts its class has, if it is not recorded.
static unsigned recordMember(TargetMemberTable &T, const Decl *D) {
  if (std::optional<unsigned> N = lookupMember(T, D))
    return *N;
  SmallVector<const Decl *, 4> Counterparts;
  collectClassMembers(T, D, Counterparts);
  unsigned N = T.node(D);
  for (const Decl *C : Counterparts)
    T.unite(N, T.node(C));
  return N;
}

void MultiTargetContext::joinTargetMembersImpl(const Decl *A, const Decl *B) {
  if (!A || !B || A == B)
    return;
  // Counterparts are for different targets, so declarations for one target
  // joined are overloads or duplicates.
  if (LLVM_UNLIKELY(verifiesTargetMembers())) {
    std::optional<TargetSet> TA = getTargetMemberTargets(A),
                             TB = getTargetMemberTargets(B);
    if (TA && TB && !((*TA & *TB) == TargetSet()) && !isSameTargetMember(A, B))
      reportTargetMembers("join-overlap | " + describeTargetMember(A) + " | " +
                          describeTargetMember(B));
  }
  Members->unite(Members->node(A), Members->node(B));
  // So are the declarations their templates declare.
  if (const auto *TA = dyn_cast<TemplateDecl>(A))
    if (const auto *TB = dyn_cast<TemplateDecl>(B);
        TB && TA->getTemplatedDecl() && TB->getTemplatedDecl())
      Members->unite(Members->node(TA->getTemplatedDecl()),
                     Members->node(TB->getTemplatedDecl()));
  // Members recorded on their own, e.g. member templates with
  // specializations, join their counterparts in the classes joined now.
  for (const Decl *Copy : {A, B})
    if (const auto *Class = dyn_cast<CXXRecordDecl>(Copy))
      for (const Decl *M : Class->decls())
        if (std::optional<unsigned> N = lookupMember(*Members, M)) {
          SmallVector<const Decl *, 4> Counterparts;
          collectClassMembers(*Members, M, Counterparts);
          for (const Decl *C : Counterparts)
            Members->unite(*N, Members->node(C));
        }
}

void MultiTargetContext::noteTargetSpecializationImpl(
    const Decl *Template, ArrayRef<TemplateArgument> Args, const Decl *Spec) {
  unsigned N = recordMember(*Members, Template);
  Members->derive(Members->decl(N), specializationKey(Ctx, Args), Spec);
}

void MultiTargetContext::noteTargetMemberMadeForImpl(const Decl *D,
                                                     unsigned Variant) {
  // One found again for another target is that target's too.
  if (auto It = Members->MadeFor.find(D->getCanonicalDecl());
      It != Members->MadeFor.end())
    It->second.insert(Variant);
  else if (!getTargetMemberTargets(D))
    Members->MadeFor[D->getCanonicalDecl()] = TargetSet::single(Variant);
}

bool MultiTargetContext::isSameTargetMember(const Decl *A,
                                            const Decl *B) const {
  return A == B || (A->getCanonicalDecl() == B->getCanonicalDecl() &&
                    A->getTargetVariant() == B->getTargetVariant());
}

const void *MultiTargetContext::getTargetMemberEntity(const Decl *D) const {
  if (!Members)
    return nullptr;
  SmallVector<const Decl *, 4> All;
  collectMembers(*Members, D, All);
  return All.size() < 2 ? nullptr : *llvm::min_element(All);
}

void MultiTargetContext::getTargetMembers(
    const Decl *D, SmallVectorImpl<const Decl *> &Out) const {
  if (Members)
    collectMembers(*Members, D, Out);
}

/// \p M, or the copy it was merged into. One reverted to every target since
/// is itself again.
static const Decl *getLiveTargetMember(const MultiTargetContext &MT,
                                       const Decl *M) {
  while (M->isRedundantTargetVariant())
    if (const Decl *Survivor = MT.getTargetMergeSurvivor(M))
      M = Survivor;
    else
      break;
  return M;
}

/// The template \p D is a specialization of, if it is one.
static const Decl *getSpecializedTemplate(const Decl *D) {
  if (const auto *FD = dyn_cast<FunctionDecl>(D))
    return FD->getPrimaryTemplate();
  if (const auto *CTSD = dyn_cast<ClassTemplateSpecializationDecl>(D))
    return CTSD->getSpecializedTemplate();
  if (const auto *VTSD = dyn_cast<VarTemplateSpecializationDecl>(D))
    return VTSD->getSpecializedTemplate();
  return nullptr;
}

std::optional<TargetSet>
MultiTargetContext::getOwnTargetMemberTargets(const Decl *M) const {
  if (M->getTargetVariant())
    return M->getTargetSet();
  if (Members)
    if (auto It = Members->MadeFor.find(M->getCanonicalDecl());
        It != Members->MadeFor.end())
      return It->second;
  if (auto It = SpecializationTargets.find(M);
      It != SpecializationTargets.end())
    return It->second;
  return std::nullopt;
}

std::optional<TargetSet>
MultiTargetContext::getTargetMemberTargets(const Decl *M) const {
  if (std::optional<TargetSet> Own = getOwnTargetMemberTargets(M))
    return Own;
  // A specialization of one target's copy of a template, a member of one
  // target's copy of a class or of a specialization recorded for some
  // targets, or a member of a specialization of either, is that target's.
  // What a function encloses, e.g. a lambda of host code a device calls, can
  // be another target's.
  for (const Decl *C = M; C; C = dyn_cast_or_null<Decl>(C->getDeclContext())) {
    if (C != M && isa<FunctionDecl>(C))
      break;
    if (C != M)
      if (auto It = SpecializationTargets.find(C);
          It != SpecializationTargets.end())
        return It->second;
    if (C != M && C->getTargetVariant())
      return C->getTargetSet();
    if (const Decl *Template = getSpecializedTemplate(C);
        Template && Template->getTargetVariant())
      return Template->getTargetSet();
  }
  return std::nullopt;
}

/// Adds the classes \p Args name to \p Out, and those the arguments of
/// their specializations name.
static void collectArgumentClasses(ArrayRef<TemplateArgument> Args,
                                   SmallVectorImpl<const CXXRecordDecl *> &Out,
                                   unsigned Depth = 0) {
  if (Depth > 4)
    return;
  for (const TemplateArgument &Arg : Args) {
    if (Arg.getKind() == TemplateArgument::Pack) {
      collectArgumentClasses(Arg.pack_elements(), Out, Depth + 1);
      continue;
    }
    if (Arg.getKind() != TemplateArgument::Type)
      continue;
    const Type *T =
        Arg.getAsType().getCanonicalType().getNonReferenceType().getTypePtr();
    while (T->getPointeeOrArrayElementType() != T)
      T = T->getPointeeOrArrayElementType()
              ->getCanonicalTypeInternal()
              .getNonReferenceType()
              .getTypePtr();
    if (const auto *RT = T->getAs<RecordType>())
      if (const auto *RD = dyn_cast<CXXRecordDecl>(RT->getDecl())) {
        Out.push_back(RD);
        if (const auto *CTSD = dyn_cast<ClassTemplateSpecializationDecl>(RD))
          collectArgumentClasses(CTSD->getTemplateArgs().asArray(), Out,
                                 Depth + 1);
      }
  }
}

bool MultiTargetContext::namesOtherTargetsLocalClass(const Decl *M,
                                                     unsigned Variant) const {
  SmallVector<const CXXRecordDecl *, 4> Classes;
  for (const Decl *C = M; C; C = dyn_cast_or_null<Decl>(C->getDeclContext())) {
    if (const auto *FD = dyn_cast<FunctionDecl>(C))
      if (const TemplateArgumentList *Args =
              FD->getTemplateSpecializationArgs())
        collectArgumentClasses(Args->asArray(), Classes);
    if (const auto *CTSD = dyn_cast<ClassTemplateSpecializationDecl>(C))
      collectArgumentClasses(CTSD->getTemplateArgs().asArray(), Classes);
  }
  if (Classes.empty() || ArgumentClassDepth > 8)
    return false;
  llvm::SaveAndRestore Depth(ArgumentClassDepth, ArgumentClassDepth + 1);
  // A local class, e.g. a closure, of a function another target has as its
  // counterpart. Host code's are the host copy's, which every target
  // compiles under the same name.
  for (const CXXRecordDecl *RD : Classes) {
    const auto *Fn =
        dyn_cast_or_null<FunctionDecl>(RD->getParentFunctionOrMethod());
    const FunctionDecl *Code = Fn;
    while (Code && isLambdaCallOperator(Code))
      Code = dyn_cast_or_null<FunctionDecl>(
          cast<CXXRecordDecl>(Code->getDeclContext())
              ->getParentFunctionOrMethod());
    if (!Code ||
        (!Code->hasAttr<CUDADeviceAttr>() && !Code->hasAttr<CUDAGlobalAttr>()))
      continue;
    if (const Decl *Own = getTargetMember(Fn, Variant);
        Own && !isSameTargetMember(Own, Fn))
      return true;
  }
  return false;
}

int MultiTargetContext::rankTargetMember(const Decl *M,
                                         unsigned Variant) const {
  if (M->isRedundantTargetVariant())
    return 0;
  // An explicit specialization only some targets declare is theirs, and the
  // others have the template's.
  {
    const Decl *Template = nullptr;
    ArrayRef<TemplateArgument> Args;
    bool Explicit = false;
    if (const auto *FD = dyn_cast<FunctionDecl>(M);
        FD && FD->getPrimaryTemplate()) {
      Template = FD->getPrimaryTemplate();
      Args = FD->getTemplateSpecializationArgs()->asArray();
      Explicit =
          FD->getTemplateSpecializationKind() == TSK_ExplicitSpecialization;
    } else if (const auto *CTSD =
                   dyn_cast<ClassTemplateSpecializationDecl>(M)) {
      Template = CTSD->getSpecializedTemplate();
      Args = CTSD->getTemplateArgs().asArray();
      Explicit = CTSD->isExplicitSpecialization();
    }
    if (Template && hasTargetExplicitSpecializations(Template)) {
      if (const Decl *Own =
              getTargetExplicitSpecialization(Template, Args, Variant))
        return isSameTargetMember(Own, M) ? 2 : 0;
      if (Explicit)
        return 0;
    }
  }
  // A class of a family still being parsed for one target is that target's.
  if (const auto *TD = dyn_cast<TagDecl>(M); TD && !TD->getTargetVariant())
    if (const TagDecl *Rep = TargetFamilyOf.lookup(TD->getCanonicalDecl()))
      if (auto It = TargetFamilies.find(Rep); It != TargetFamilies.end())
        for (const TargetFamilyMember &FM : It->second)
          if (FM.Variant && FM.D->getCanonicalDecl() == TD->getCanonicalDecl())
            return FM.Variant == Variant ? 2 : 0;
  // Its own targets exclude the others. Its own key makes it the key's
  // target's, whatever targets the class or template it is in has.
  if (std::optional<TargetSet> Own = getOwnTargetMemberTargets(M);
      Own && !Own->contains(Variant))
    return 0;
  // One keyed by the target itself is its own, its arguments made for it.
  unsigned OwnKey = getTemplateTargetKey(M->getCanonicalDecl());
  if (!OwnKey)
    OwnKey = getSpecializationKey(M);
  if (OwnKey == Variant)
    return 3;
  std::optional<TargetSet> Targets = getTargetMemberTargets(M);
  if (Targets && !Targets->contains(Variant))
    return 0;
  if (namesOtherTargetsLocalClass(M, Variant))
    return 0;
  // A specialization of a template keyed by target, or a member of one, is
  // its target's only.
  for (const Decl *C = M; C; C = dyn_cast_or_null<Decl>(C->getDeclContext()))
    if (unsigned Key = getTemplateTargetKey(C->getCanonicalDecl()))
      return Key == Variant ? 3 : 0;
  // One keyed by the canonical device also stands for the targets that have
  // none of their own.
  unsigned Key = getSpecializationKey(M);
  if (!Key)
    Key = getEffectiveTargetInstantiationKey(M);
  if (Key == Variant)
    return 3;
  if (Key) {
    if (getEffectiveTargetInstantiationKey(M))
      return getTargetInstantiationTargets(M).contains(Variant) ? 1 : 0;
    return Key == Ctx.getCanonicalDeviceVariant() ? 1 : 0;
  }
  return Targets ? 2 : 1;
}

const Decl *MultiTargetContext::getTargetMember(const Decl *D, unsigned Variant,
                                                bool *Ambiguous) const {
  if (Ambiguous)
    *Ambiguous = false;
  if (!Members)
    return nullptr;
  SmallVector<const Decl *, 4> All;
  collectMembers(*Members, D, All);
  if (All.size() < 2)
    return nullptr;
  // The counterparts the target has most strongly. Of several, the one in
  // the enclosing class or template most strongly the target's.
  SmallVector<const Decl *, 4> Best;
  int BestLevel = 0;
  for (const Decl *Recorded : All) {
    const Decl *M = getLiveTargetMember(*this, Recorded);
    int L = rankTargetMember(M, Variant);
    if (!L || L < BestLevel)
      continue;
    if (L > BestLevel)
      Best.clear();
    BestLevel = L;
    if (llvm::none_of(Best,
                      [&](const Decl *B) { return isSameTargetMember(B, M); }))
      Best.push_back(M);
  }
  if (Best.size() > 1) {
    auto Enclosing = [&](const Decl *M) {
      SmallVector<int, 4> Levels;
      for (const Decl *C = dyn_cast_or_null<Decl>(M->getDeclContext());
           C && isa<CXXRecordDecl>(C);
           C = dyn_cast_or_null<Decl>(C->getDeclContext())) {
        Levels.push_back(rankTargetMember(C, Variant));
        if (const Decl *Template = getSpecializedTemplate(C))
          Levels.push_back(rankTargetMember(Template, Variant));
      }
      if (const Decl *Template = getSpecializedTemplate(M))
        Levels.insert(Levels.begin(), rankTargetMember(Template, Variant));
      return Levels;
    };
    SmallVector<std::pair<SmallVector<int, 4>, const Decl *>, 4> Ranked;
    for (const Decl *M : Best)
      Ranked.push_back({Enclosing(M), M});
    llvm::stable_sort(
        Ranked, [](const auto &A, const auto &B) { return A.first > B.first; });
    Best.assign({Ranked[0].second});
    if (Ranked[0].first == Ranked[1].first)
      Best.push_back(Ranked[1].second);
  }
  bool Several = Best.size() > 1;
  if (Ambiguous)
    *Ambiguous = Several;
  return Best.empty() ? nullptr : Best.front();
}

std::optional<bool>
MultiTargetContext::isTargetMemberFor(const Decl *D, unsigned Variant) const {
  if (!Members)
    return std::nullopt;
  if (getTargetMemberEntity(D)) {
    const Decl *M = getTargetMember(D, Variant);
    return M && isSameTargetMember(M, D);
  }
  // A specialization over a closure of another target's function has no
  // counterparts of its own, as each closure is a type of its own.
  if (namesOtherTargetsLocalClass(D, Variant))
    return false;
  return std::nullopt;
}

const Decl *MultiTargetContext::getOwnTargetMember(const Decl *D,
                                                   unsigned Variant) const {
  bool Ambiguous = false;
  const Decl *M = getTargetMember(D, Variant, &Ambiguous);
  if (!M || Ambiguous || rankTargetMember(M, Variant) < 2)
    return nullptr;
  return M;
}

void MultiTargetContext::reportTargetMembers(StringRef Line) const {
  std::error_code EC;
  llvm::raw_fd_ostream OS(multitarget::VerifyTargetMembers, EC,
                          llvm::sys::fs::OF_Append | llvm::sys::fs::OF_Text);
  if (!EC)
    OS << Line << '\n';
}

std::string MultiTargetContext::describeTargetMember(const Decl *D) const {
  std::string S;
  llvm::raw_string_ostream OS(S);
  OS << D->getDeclKindName() << ' ';
  if (const auto *ND = dyn_cast<NamedDecl>(D))
    ND->getNameForDiagnostic(OS, Ctx.getPrintingPolicy(), /*Qualified=*/true);
  OS << " @" << D->getLocation().printToString(Ctx.getSourceManager())
     << " tag=";
  if (D->isRedundantTargetVariant())
    OS << "redundant";
  else if (!D->getTargetVariant())
    OS << "shared";
  else
    for (unsigned V : Ctx.getTargetVariants())
      if (D->isCopyFor(V))
        OS << V << ',';
  OS << " key=" << getEffectiveTargetInstantiationKey(D) << '/'
     << getSpecializationKey(D);
  if (const auto *FD = dyn_cast<FunctionDecl>(D))
    OS << " type=" << printTargetMemberType(Ctx, FD->getType());
  if (std::optional<TargetSet> Targets = getTargetMemberTargets(D)) {
    OS << " targets=";
    for (unsigned V : Ctx.getTargetVariants())
      if (Targets->contains(V))
        OS << V << ',';
  }
  if (Members) {
    OS << " ranks=";
    for (unsigned V : Ctx.getTargetVariants())
      OS << rankTargetMember(getLiveTargetMember(*this, D), V) << ',';
  }
  OS << " ptr=" << (const void *)D
     << " canon=" << (const void *)D->getCanonicalDecl();
  return S;
}

void MultiTargetContext::checkTargetMemberChoice(StringRef What, const Decl *D,
                                                 const Decl *Chosen,
                                                 unsigned Variant) const {
  // A using declaration's shadow stands for what the using declaration
  // introduces.
  if (const auto *Shadow = dyn_cast_or_null<UsingShadowDecl>(D))
    D = Shadow->getIntroducer();
  if (const auto *Shadow = dyn_cast_or_null<UsingShadowDecl>(Chosen))
    Chosen = Shadow->getIntroducer();
  if (!D || !Chosen || !getTargetMemberEntity(D) ||
      !Members->Reported.insert(std::make_tuple(D, Variant, What.str())).second)
    return;
  bool Ambiguous = false;
  const Decl *M = getTargetMember(D, Variant, &Ambiguous);
  auto Same = [&](const Decl *A, const Decl *B) {
    if (isSameTargetMember(A, B))
      return true;
    const auto *FA = dyn_cast<FunctionDecl>(A);
    const auto *FB = dyn_cast<FunctionDecl>(B);
    return FA && FB && FA->getDefinition() &&
           isSameTargetMember(FA->getDefinition(), FB);
  };
  // No counterpart is the target's, and the rule kept what it was given.
  if (!M && Same(D, Chosen))
    return;
  // A merged copy stands for the copy it was merged into. Counterparts
  // equally the target's are all right to pick, but several being so is
  // reported, as no single one is the target's.
  const Decl *LiveChosen = getLiveTargetMember(*this, Chosen);
  bool Agrees = M && Same(M, LiveChosen);
  if (M && !Agrees && Ambiguous) {
    SmallVector<const Decl *, 4> All;
    collectMembers(*Members, D, All);
    Agrees =
        llvm::any_of(All,
                     [&](const Decl *R) {
                       return Same(getLiveTargetMember(*this, R), LiveChosen);
                     }) &&
        rankTargetMember(LiveChosen, Variant) == rankTargetMember(M, Variant);
  }
  if (Agrees && !Ambiguous)
    return;
  reportTargetMembers(
      (Twine(What) + (Agrees ? "-tie v" : "-mismatch v") + Twine(Variant) +
       " | " + describeTargetMember(D) +
       " | chosen=" + describeTargetMember(Chosen) +
       " | member=" + (M ? describeTargetMember(M) : std::string("none")))
          .str());
}

const FunctionDecl *MultiTargetContext::getTargetDefinitionForEvaluation(
    const FunctionDecl *FD, const FunctionDecl *Definition,
    bool InConstantContext) const {
  const FunctionDecl *Own =
      getTargetDefinitionForEvaluationImpl(FD, Definition, InConstantContext);
  if (!Definition)
    return Own;
  unsigned Target = std::max(getInstantiationTarget(), 1u);
  if (LLVM_UNLIKELY(verifiesTargetMembers()))
    checkTargetMemberChoice("evaluation", FD, Own ? Own : Definition, Target);
  // Where the code evaluated is another target's, the target evaluates its
  // own counterpart's definition, if one is recorded and defined. Results are
  // kept per declaration, so only code whose target is known is redirected.
  if (Own)
    if (const auto *M =
            dyn_cast_or_null<FunctionDecl>(getTargetMember(FD, Target)))
      if (const FunctionDecl *MDef = M->getDefinition())
        return isSameTargetMember(MDef, Definition) ? nullptr : MDef;
  return Own;
}

const VarDecl *MultiTargetContext::getTargetVariableForEvaluation(
    const VarDecl *VD, bool InConstantContext) const {
  const VarDecl *Own =
      getTargetVariableForEvaluationImpl(VD, InConstantContext);
  unsigned Target = std::max(getInstantiationTarget(), 1u);
  if (LLVM_UNLIKELY(verifiesTargetMembers()))
    checkTargetMemberChoice("variable", VD, Own ? Own : VD, Target);
  // Where the code evaluated is another target's, the target evaluates its
  // own counterpart, if one is recorded with its initializer, which a
  // specialization's static member has only once something used it. Results
  // are kept per declaration, so only code whose target is known is
  // redirected.
  if (Own)
    if (const auto *M = dyn_cast_or_null<VarDecl>(getTargetMember(VD, Target));
        M && (isSameTargetMember(M, VD) || M->getAnyInitializer()))
      return isSameTargetMember(M, VD) ? nullptr : M;
  return Own;
}

TagDecl *MultiTargetContext::getTargetFamilyDeclFor(TagDecl *D,
                                                    unsigned Variant) const {
  TagDecl *Member = getTargetFamilyDeclForImpl(D, Variant);
  if (LLVM_UNLIKELY(verifiesTargetMembers()) && Variant)
    checkTargetMemberChoice("family", D, Member, Variant);
  return Member;
}
