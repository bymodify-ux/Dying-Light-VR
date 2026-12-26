// skeleton_logic_test.cpp - checks for skeleton_logic.h (J3) against the GENERATED skeleton_table.inc (the real game rows).
#include "../ovr2xr/skeleton_logic.h"
#include <cstdio>

using namespace skel;
static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main()
{
    // ---- the table itself: every joint names bones of its archetype, every mass share sums to the archetype's mass ----
    for (const Arch& a : kArchs) {
        float sum = 0.0f;
        for (const Bone& b : kBones) { if (std::strcmp(b.arch, a.id) == 0) { sum += b.massKg; } }
        CHECK(std::fabs(sum - a.massKg) < 0.05f);
        CHECK(BoneCount(&a) > 0);
        for (const Joint& j : kJoints) {
            if (std::strcmp(j.arch, a.id) != 0) { continue; }
            CHECK(BoneOf(&a, j.parent) != nullptr);
            CHECK(BoneOf(&a, j.child) != nullptr);
            CHECK(IEq(j.type, "ball") || IEq(j.type, "hinge"));
        }
    }
    for (const ClassRow& c : kClasses) { CHECK(ArchByFile(c.ragdoll) != nullptr); }

    // ---- the standard zombie: 14 bodies, 90 kg, 13 joints, a hinge knee ----
    const Arch* ai = ArchByFile("ragdoll_ai.phx");
    CHECK(ai && ai->massKg == 90.0f && BoneCount(ai) == 14 && JointCount(ai) == 13);
    CHECK(ai == DefaultArch());
    CHECK(BoneAt(ai, 0) && IEq(BoneAt(ai, 0)->name, "pelvis"));        // B1: script order (the body build order)
    CHECK(BoneAt(ai, 13) && IEq(BoneAt(ai, 13)->name, "r_calf"));
    CHECK(BoneAt(ai, 14) == nullptr && BoneAt(ai, -1) == nullptr && BoneAt(nullptr, 0) == nullptr);
    // b1.1: whole and dismembered ragdolls by their body masses (the test-35 log's own numbers)
    {
        const float whole[14] = { 8.2f, 8.2f, 8.2f, 5.5f, 8.2f, 8.2f, 5.5f, 5.5f, 2.7f, 2.7f, 8.2f, 8.2f, 5.5f, 5.5f };
        int boneOf[32], missing = -9;
        bool amb = false;
        const Arch* a = ArchByBodies(whole, 14, boneOf, &missing, &amb);
        CHECK(a && a->massKg == 90.0f && missing == 0);
        CHECK(amb);   // several 90 kg 14-bone types: the class map decides
        bool ident = true;
        for (int i = 0; i < 14; ++i) { ident = ident && boneOf[i] == i; }
        CHECK(ident);
        CHECK(MatchSubseq(ai, whole, 14, boneOf) == 1);   // whole: one assignment only
        const float cut[12] = { 8.2f, 8.2f, 8.2f, 5.5f, 8.2f, 8.2f, 5.5f, 2.7f, 8.2f, 8.2f, 5.5f, 5.5f };   // a forearm + a hand gone
        a = ArchByBodies(cut, 12, boneOf, &missing, &amb);
        CHECK(a && a->massKg == 90.0f && missing == 2 && amb);
        CHECK(MatchSubseq(ai, cut, 12, boneOf) == 2);      // left or right: geometry decides
        CHECK(boneOf[0] == 0 && boneOf[5] == 5 && boneOf[11] == 13);
        CHECK(IEq(BoneAt(ai, boneOf[7])->name, "l_hand") || IEq(BoneAt(ai, boneOf[7])->name, "r_hand"));
        const float head[1] = { 5.5f };
        CHECK(MatchSubseq(ai, head, 1, boneOf) == 2);      // a lone 5.5 kg body could be many bones
        const float wrong[3] = { 8.2f, 30.0f, 8.2f };
        CHECK(ArchByBodies(wrong, 3, boneOf, &missing, &amb) == nullptr && missing == -1);
        const float armored140[1] = { 0.0f };
        CHECK(ArchByBodies(armored140, 0, boneOf, &missing, &amb) == nullptr);
        CHECK(MassFits(8.18f, 8.2f) && !MassFits(7.5f, 8.2f) && MassFits(2.6f, 2.73f));
    }
    const Joint* knee = JointOf(ai, "l_thigh", "l_calf");
    CHECK(knee && IEq(knee->type, "hinge") && knee->stops[1] > 0.4f);
    CHECK(BoneOf(ai, "HEAD") && IEq(BoneOf(ai, "head")->shape, "sphere"));
    CHECK(ArchByFile("DATA/odephysics/ragdoll/RAGDOLL_AI.PHX") == ai);   // a path, any case
    CHECK(ArchByFile("nope.phx") == nullptr && ArchByFile(nullptr) == nullptr);

    // ---- the class map (gamedll slot 274) ----
    bool known = false;
    CHECK(ArchForClass(".?AVArmoredLogicModule@@", &known) == ArchByFile("ragdoll_ai_armored.phx") && known);
    CHECK(ArchForClass("SpitterLogicModule", &known) == ArchByFile("ragdoll_ai_spitter.phx") && known);
    CHECK(ArchForClass("zombie", &known) == ai && known);
    CHECK(ArchForClass("VolatileLogicModule", &known) == ai && !known);   // not mapped: the default, flagged
    CHECK(ArchByFile("ragdoll_ai_armored.phx")->massKg == 140.0f);
    CHECK(ArchByFile("ragdoll_ai_ram.phx")->massKg == 150.0f);

    // ---- the partial arms: the engine's physical arm on a standing character ----
    for (int side = 0; side < 2; ++side) {
        const Arch* p = PartialArm(side);
        CHECK(p && p->partial && p->animOthers && p->maxLifeS < 0.0f);
        CHECK(BoneCount(p) == 4 && JointCount(p) == 3);
        CHECK(BoneOf(p, "spine3") != nullptr);
        bool fixed = false;
        for (const Fix& f : kFixes) { if (std::strcmp(f.arch, p->id) == 0 && IEq(f.bone, "spine3")) { fixed = true; } }
        CHECK(fixed);
    }
    CHECK(BoneOf(PartialArm(0), "r_forearm") && BoneOf(PartialArm(1), "l_forearm"));

    // ---- what a live ragdoll shows -> the archetype ----
    bool amb = false;
    CHECK(ArchByRagdoll(14, 150.0f, &amb) == ArchByFile("ragdoll_ai_ram.phx") && !amb);
    CHECK(ArchByRagdoll(14, 141.0f, &amb) == ArchByFile("ragdoll_ai_armored.phx") && !amb);
    const Arch* a90 = ArchByRagdoll(14, 90.0f, &amb);
    CHECK(a90 && a90->massKg == 90.0f && amb);   // ai / spitter / hellraid / longlasting all fit
    CHECK(ArchByRagdoll(9, 90.0f, &amb) == ArchByFile("ragdoll_ai_very_simple.phx"));
    CHECK(ArchByRagdoll(3, 10.0f, &amb) == nullptr);   // limbs are not whole-body archetypes

    // ---- the walk capsules ----
    bool walkAi = false;
    for (const Walk& w : kWalks) { if (IEq(w.file, "walk_ai.phx")) { walkAi = w.massKg == 100.0f && w.stairM > 0.4f; } }
    CHECK(walkAi);

    std::printf("skeleton_logic: %d/%d checks passed (%d archetypes, %d bones, %d joints, %d classes)\n", g_n - g_fail, g_n,
                static_cast<int>(sizeof(kArchs) / sizeof(kArchs[0])), static_cast<int>(sizeof(kBones) / sizeof(kBones[0])),
                static_cast<int>(sizeof(kJoints) / sizeof(kJoints[0])), static_cast<int>(sizeof(kClasses) / sizeof(kClasses[0])));
    return g_fail ? 1 : 0;
}
