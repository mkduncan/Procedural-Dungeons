#include "islwe/physics/jolt_adapter.hpp"

#include "islwe/core/crypto.hpp"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <tuple>
#include <unordered_map>

namespace islwe::physics {
namespace {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::uint NUM_LAYERS = 2;
} // namespace BroadPhaseLayers

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        map_[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        map_[Layers::MOVING] = BroadPhaseLayers::MOVING;
    }
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return map_[inLayer < Layers::NUM_LAYERS ? inLayer : Layers::NON_MOVING];
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        return (inLayer == BroadPhaseLayers::NON_MOVING) ? "NON_MOVING" : "MOVING";
    }
#endif
private:
    std::array<JPH::BroadPhaseLayer, Layers::NUM_LAYERS> map_{};
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        if (inLayer1 == Layers::NON_MOVING) {
            return inLayer2 == BroadPhaseLayers::MOVING;
        }
        return true;
    }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        if (inObject1 == Layers::NON_MOVING) {
            return inObject2 == Layers::MOVING;
        }
        return true;
    }
};

void jolt_atexit_cleanup() {
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
}

void ensure_jolt_registered() {
    static std::once_flag s_init_once;
    std::call_once(s_init_once, []() {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        std::atexit(jolt_atexit_cleanup);
    });
}

[[nodiscard]] std::int64_t round_i64(double v) noexcept {
    if (!std::isfinite(v)) {
        return 0;
    }
    const double c = std::clamp(v, -4.0e15, 4.0e15);
    return static_cast<std::int64_t>(std::llround(c));
}

[[nodiscard]] WorldPosition world_pos_from_mm(Vec3Mm mm) noexcept {
    const auto res = offset_world_position(WorldPosition{}, mm);
    return res ? *res : WorldPosition{};
}

struct BodyRecord {
    JPH::BodyID body_id;
    ObjectId object_id{};
    std::int64_t mass_g{0};
    std::int64_t volume_mm3{0};
    bool dynamic{false};
};

class DebrisContactListener final : public JPH::ContactListener {
public:
    struct PendingImpact {
        std::uint64_t user_a{0};
        std::uint64_t user_b{0};
        Vec3Mm contact_mm{};
        std::int64_t impulse_mNs{0};
    };

    void clear() { pending_.clear(); }
    [[nodiscard]] const std::vector<PendingImpact>& pending() const noexcept { return pending_; }

    void OnContactAdded(const JPH::Body& inBody1, const JPH::Body& inBody2, const JPH::ContactManifold& inManifold,
                        JPH::ContactSettings& ioSettings) override {
        if (!inBody1.IsDynamic() && !inBody2.IsDynamic()) {
            return;
        }
        const JPH::Vec3 n = inManifold.mWorldSpaceNormal;
        const JPH::Vec3 v1 = inBody1.GetLinearVelocity();
        const JPH::Vec3 v2 = inBody2.GetLinearVelocity();
        const float rel_vn = (v1 - v2).Dot(n);
        if (rel_vn <= 0.0f) {
            return;
        }
        const float inv_m1 = inBody1.IsDynamic() ? inBody1.GetMotionProperties()->GetInverseMass() : 0.0f;
        const float inv_m2 = inBody2.IsDynamic() ? inBody2.GetMotionProperties()->GetInverseMass() : 0.0f;
        const float inv_sum = inv_m1 + inv_m2;
        if (inv_sum <= 0.0f) {
            return;
        }
        const double m_eff_kg = 1.0 / static_cast<double>(inv_sum);
        const double e = static_cast<double>(std::clamp(ioSettings.mCombinedRestitution, 0.0f, 1.0f));
        const double impulse_Ns = (1.0 + e) * static_cast<double>(rel_vn) * m_eff_kg;
        const std::int64_t impulse_mNs = round_i64(impulse_Ns * 1000.0);

        JPH::RVec3 cp = inManifold.mBaseOffset;
        if (!inManifold.mRelativeContactPointsOn1.empty()) {
            cp += JPH::RVec3(inManifold.mRelativeContactPointsOn1[0]);
        }
        const Vec3Mm contact_mm{round_i64(static_cast<double>(cp.GetX()) * 1000.0),
                                round_i64(static_cast<double>(cp.GetY()) * 1000.0),
                                round_i64(static_cast<double>(cp.GetZ()) * 1000.0)};

        const PendingImpact impact{inBody1.GetUserData(), inBody2.GetUserData(), contact_mm, impulse_mNs};
        pending_.push_back(impact);
    }

private:
    std::vector<PendingImpact> pending_;
};

} // namespace

void sort_physics_semantic_commits(std::vector<PhysicsSemanticCommit>& commits) {
    std::sort(commits.begin(), commits.end(), [](const PhysicsSemanticCommit& lhs, const PhysicsSemanticCommit& rhs) {
        const auto lhs_min = std::min(lhs.a, lhs.b);
        const auto lhs_max = std::max(lhs.a, lhs.b);
        const auto rhs_min = std::min(rhs.a, rhs.b);
        const auto rhs_max = std::max(rhs.a, rhs.b);
        return std::tie(lhs.tick.ticks, lhs.phase, lhs.kind, lhs_min, lhs_max, lhs.contact.macro.x, lhs.contact.macro.y,
                        lhs.contact.macro.z, lhs.contact.cell.x, lhs.contact.cell.y, lhs.contact.cell.z,
                        lhs.contact.local_mm.x, lhs.contact.local_mm.y, lhs.contact.local_mm.z, lhs.local_ordinal) <
               std::tie(rhs.tick.ticks, rhs.phase, rhs.kind, rhs_min, rhs_max, rhs.contact.macro.x, rhs.contact.macro.y,
                        rhs.contact.macro.z, rhs.contact.cell.x, rhs.contact.cell.y, rhs.contact.cell.z,
                        rhs.contact.local_mm.x, rhs.contact.local_mm.y, rhs.contact.local_mm.z, rhs.local_ordinal);
    });
}

std::array<int, 3> jolt_library_version() noexcept {
    return {JPH_VERSION_MAJOR, JPH_VERSION_MINOR, JPH_VERSION_PATCH};
}

struct JoltDebrisWorld::Impl {
    struct InitGuard {
        InitGuard() { ensure_jolt_registered(); }
    } init_guard;
    BPLayerInterfaceImpl bp_interface;
    ObjectVsBroadPhaseLayerFilterImpl obj_vs_bp_filter;
    ObjectLayerPairFilterImpl obj_pair_filter;
    JPH::TempAllocatorMalloc temp_allocator;
    JPH::JobSystemSingleThreaded job_system{JPH::cMaxPhysicsJobs};
    JPH::PhysicsSystem physics_system;
    DebrisContactListener contact_listener;
    std::vector<BodyRecord> bodies;
    std::unordered_map<std::uint64_t, bool> impact_hysteresis_armed;
    std::uint64_t next_ordinal{1u};
    std::int64_t settled_ticks{0};
    std::int64_t last_peak_ke_mJ{0};
    bool talus_baked_emitted{false};

    Impl() {
        constexpr JPH::uint kMaxBodies = 1024u;
        constexpr JPH::uint kNumBodyMutexes = 0u;
        constexpr JPH::uint kMaxBodyPairs = 1024u;
        constexpr JPH::uint kMaxContactConstraints = 1024u;
        physics_system.Init(kMaxBodies, kNumBodyMutexes, kMaxBodyPairs, kMaxContactConstraints, bp_interface,
                            obj_vs_bp_filter, obj_pair_filter);
        JPH::PhysicsSettings settings = physics_system.GetPhysicsSettings();
        settings.mUseLargeIslandSplitter = false;
        physics_system.SetPhysicsSettings(settings);
        physics_system.SetGravity(JPH::Vec3(0.0f, -9.81f, 0.0f));
        physics_system.SetContactListener(&contact_listener);
    }

    ~Impl() {
        auto& bi = physics_system.GetBodyInterface();
        for (const auto& rec : bodies) {
            if (!rec.body_id.IsInvalid()) {
                bi.RemoveBody(rec.body_id);
                bi.DestroyBody(rec.body_id);
            }
        }
    }
};

JoltDebrisWorld::JoltDebrisWorld() : impl_(std::make_unique<Impl>()) {}
JoltDebrisWorld::~JoltDebrisWorld() = default;
JoltDebrisWorld::JoltDebrisWorld(JoltDebrisWorld&&) noexcept = default;
JoltDebrisWorld& JoltDebrisWorld::operator=(JoltDebrisWorld&&) noexcept = default;

void JoltDebrisWorld::add_static_box_mm(ObjectId terrain_id, AabbMm aabb_mm) {
    const ScopedDeterministicFp fp_guard;
    const std::int64_t dx = aabb_mm.max.x - aabb_mm.min.x;
    const std::int64_t dy = aabb_mm.max.y - aabb_mm.min.y;
    const std::int64_t dz = aabb_mm.max.z - aabb_mm.min.z;
    if (dx <= 0 || dy <= 0 || dz <= 0) {
        return;
    }
    const float hx = static_cast<float>(static_cast<double>(dx) * 0.0005);
    const float hy = static_cast<float>(static_cast<double>(dy) * 0.0005);
    const float hz = static_cast<float>(static_cast<double>(dz) * 0.0005);
    const float cx = static_cast<float>(static_cast<double>(aabb_mm.min.x + aabb_mm.max.x) * 0.0005);
    const float cy = static_cast<float>(static_cast<double>(aabb_mm.min.y + aabb_mm.max.y) * 0.0005);
    const float cz = static_cast<float>(static_cast<double>(aabb_mm.min.z + aabb_mm.max.z) * 0.0005);

    const float convex_r = std::min(JPH::cDefaultConvexRadius, std::min(hx, std::min(hy, hz)) * 0.25f);
    JPH::BoxShapeSettings box_settings(JPH::Vec3(hx, hy, hz), convex_r);
    box_settings.SetEmbedded();
    const JPH::ShapeSettings::ShapeResult shape_res = box_settings.Create();
    if (!shape_res.IsValid()) {
        return;
    }

    JPH::BodyCreationSettings bcs(shape_res.Get(), JPH::RVec3(cx, cy, cz), JPH::Quat::sIdentity(),
                                  JPH::EMotionType::Static, Layers::NON_MOVING);
    bcs.mFriction = 0.70f;
    bcs.mRestitution = 0.05f;
    const std::size_t idx = impl_->bodies.size();
    bcs.mUserData = static_cast<std::uint64_t>(idx);
    const JPH::BodyID bid =
        impl_->physics_system.GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
    if (!bid.IsInvalid()) {
        const BodyRecord rec{bid, terrain_id, 0, 0, false};
        impl_->bodies.push_back(rec);
    }
}

std::int32_t JoltDebrisWorld::add_dynamic_shard(const JoltShardDesc& desc) {
    const ScopedDeterministicFp fp_guard;
    if (desc.mesh.vertices.size() < 4u || desc.mesh.volume_mm3 <= 0) {
        return -1;
    }
    const double cx_mm = static_cast<double>(desc.mesh.centroid_mm.x);
    const double cy_mm = static_cast<double>(desc.mesh.centroid_mm.y);
    const double cz_mm = static_cast<double>(desc.mesh.centroid_mm.z);

    JPH::Array<JPH::Vec3> local_pts;
    local_pts.reserve(desc.mesh.vertices.size());
    for (const auto& v : desc.mesh.vertices) {
        local_pts.emplace_back(static_cast<float>((v.x_mm - cx_mm) * 0.001),
                               static_cast<float>((v.y_mm - cy_mm) * 0.001),
                               static_cast<float>((v.z_mm - cz_mm) * 0.001));
    }

    JPH::ShapeRefC shape;
    JPH::ConvexHullShapeSettings hull_settings(local_pts, 0.01f);
    hull_settings.SetEmbedded();
    const JPH::ShapeSettings::ShapeResult hull_res = hull_settings.Create();
    if (hull_res.IsValid()) {
        shape = hull_res.Get();
    } else {
        const float hx = std::max(
            0.025f,
            static_cast<float>(static_cast<double>(desc.mesh.bounds_mm.max.x - desc.mesh.bounds_mm.min.x) * 0.0005));
        const float hy = std::max(
            0.025f,
            static_cast<float>(static_cast<double>(desc.mesh.bounds_mm.max.y - desc.mesh.bounds_mm.min.y) * 0.0005));
        const float hz = std::max(
            0.025f,
            static_cast<float>(static_cast<double>(desc.mesh.bounds_mm.max.z - desc.mesh.bounds_mm.min.z) * 0.0005));
        JPH::BoxShapeSettings fallback_box(JPH::Vec3(hx, hy, hz), 0.005f);
        fallback_box.SetEmbedded();
        const JPH::ShapeSettings::ShapeResult box_res = fallback_box.Create();
        if (!box_res.IsValid()) {
            return -1;
        }
        shape = box_res.Get();
    }

    const std::int32_t clamped_density = std::max<std::int32_t>(desc.density_kg_m3, 100);
    // volume_mm3 * density_kg_m3 / 1e6 = mass in grams (1 m^3 = 1e9 mm^3, 1 kg = 1000 g => * 1e-6).
    const double mass_g_d = (static_cast<double>(desc.mesh.volume_mm3) * static_cast<double>(clamped_density)) * 1.0e-6;
    const std::int64_t mass_g = std::max<std::int64_t>(10, round_i64(mass_g_d));
    const float mass_kg = static_cast<float>(static_cast<double>(mass_g) * 0.001);

    JPH::BodyCreationSettings bcs(shape,
                                  JPH::RVec3(static_cast<float>(cx_mm * 0.001), static_cast<float>(cy_mm * 0.001),
                                             static_cast<float>(cz_mm * 0.001)),
                                  JPH::Quat::sIdentity(), JPH::EMotionType::Dynamic, Layers::MOVING);
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = mass_kg;
    bcs.mFriction = std::clamp(desc.friction, 0.0f, 1.0f);
    bcs.mRestitution = std::clamp(desc.restitution, 0.0f, 1.0f);
    bcs.mLinearDamping = 0.08f;
    bcs.mAngularDamping = 0.12f;
    bcs.mLinearVelocity = JPH::Vec3(static_cast<float>(static_cast<double>(desc.initial_vel_mm_s.x) * 0.001),
                                    static_cast<float>(static_cast<double>(desc.initial_vel_mm_s.y) * 0.001),
                                    static_cast<float>(static_cast<double>(desc.initial_vel_mm_s.z) * 0.001));

    const std::size_t idx = impl_->bodies.size();
    bcs.mUserData = static_cast<std::uint64_t>(idx);
    const JPH::BodyID bid = impl_->physics_system.GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::Activate);
    if (bid.IsInvalid()) {
        return -1;
    }
    const BodyRecord rec{bid, desc.object_id, mass_g, desc.mesh.volume_mm3, true};
    impl_->bodies.push_back(rec);
    impl_->settled_ticks = 0;
    impl_->talus_baked_emitted = false;
    return static_cast<std::int32_t>(idx);
}

void JoltDebrisWorld::apply_blast_impulse_mm(Vec3Mm origin_mm, std::int64_t radius_mm, std::int64_t peak_impulse_mNs) {
    const ScopedDeterministicFp fp_guard;
    if (radius_mm <= 0 || peak_impulse_mNs <= 0) {
        return;
    }
    auto& bi = impl_->physics_system.GetBodyInterface();
    const double ox = static_cast<double>(origin_mm.x) * 0.001;
    const double oy = static_cast<double>(origin_mm.y) * 0.001;
    const double oz = static_cast<double>(origin_mm.z) * 0.001;
    const double rad_m = static_cast<double>(radius_mm) * 0.001;
    const double peak_Ns = static_cast<double>(peak_impulse_mNs) * 0.001;

    for (const auto& rec : impl_->bodies) {
        if (!rec.dynamic) {
            continue;
        }
        const JPH::RVec3 p = bi.GetCenterOfMassPosition(rec.body_id);
        const double dx = static_cast<double>(p.GetX()) - ox;
        const double dy = static_cast<double>(p.GetY()) - oy;
        const double dz = static_cast<double>(p.GetZ()) - oz;
        const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist >= rad_m) {
            continue;
        }
        const double falloff = 1.0 - (dist / rad_m);
        const double mag = peak_Ns * falloff;
        const double inv_d = (dist > 1.0e-4) ? (1.0 / dist) : 0.0;
        const float ix = static_cast<float>((dist > 1.0e-4 ? dx * inv_d : 0.0) * mag);
        const float iy = static_cast<float>((dist > 1.0e-4 ? dy * inv_d : 1.0) * mag);
        const float iz = static_cast<float>((dist > 1.0e-4 ? dz * inv_d : 0.0) * mag);
        bi.ActivateBody(rec.body_id);
        bi.AddImpulse(rec.body_id, JPH::Vec3(ix, iy, iz));
    }
    impl_->settled_ticks = 0;
    impl_->talus_baked_emitted = false;
}

bool JoltDebrisWorld::apply_linear_impulse_mNs(ObjectId object_id, Vec3Mm impulse_mNs) {
    const ScopedDeterministicFp fp_guard;
    for (const auto& rec : impl_->bodies) {
        if (!rec.dynamic || rec.object_id != object_id) {
            continue;
        }
        if (impulse_mNs.x != 0 || impulse_mNs.y != 0 || impulse_mNs.z != 0) {
            auto& bi = impl_->physics_system.GetBodyInterface();
            const float ix = static_cast<float>(static_cast<double>(impulse_mNs.x) * 0.001);
            const float iy = static_cast<float>(static_cast<double>(impulse_mNs.y) * 0.001);
            const float iz = static_cast<float>(static_cast<double>(impulse_mNs.z) * 0.001);
            bi.ActivateBody(rec.body_id);
            bi.AddImpulse(rec.body_id, JPH::Vec3(ix, iy, iz));
            impl_->settled_ticks = 0;
            impl_->talus_baked_emitted = false;
        }
        return true;
    }
    return false;
}

void JoltDebrisWorld::step(WorldTime now_tick, std::uint8_t sim_phase, std::int32_t dt_ticks,
                           std::vector<PhysicsSemanticCommit>& out_commits) {
    const ScopedDeterministicFp fp_guard;
    if (dt_ticks <= 0) {
        return;
    }
    impl_->contact_listener.clear();
    const float dt_s = static_cast<float>(static_cast<double>(dt_ticks) / 120000.0);
    const int substeps = std::clamp(static_cast<int>(std::ceil(dt_s / (1.0f / 60.0f))), 1, 8);
    impl_->physics_system.Update(dt_s, substeps, &impl_->temp_allocator, &impl_->job_system);

    // Convert quantized impact impulses into PhysicsSemanticCommit records with 2,000 mNs hysteresis (§9.3.2).
    for (const auto& imp : impl_->contact_listener.pending()) {
        if (imp.user_a >= impl_->bodies.size() || imp.user_b >= impl_->bodies.size()) {
            continue;
        }
        const std::uint64_t lo = std::min(imp.user_a, imp.user_b);
        const std::uint64_t hi = std::max(imp.user_a, imp.user_b);
        const std::uint64_t pair_key = (lo << 32u) | (hi & 0xFFFFFFFFull);
        auto& armed = impl_->impact_hysteresis_armed[pair_key];
        if (!armed && imp.impulse_mNs < kImpactDamageImpulseMinMNs) {
            continue;
        }
        if (armed && imp.impulse_mNs < (kImpactDamageImpulseMinMNs - kImpactDamageHysteresisMNs)) {
            armed = false;
            continue;
        }
        if (imp.impulse_mNs >= kImpactDamageImpulseMinMNs) {
            armed = true;
            PhysicsSemanticCommit c{};
            c.tick = now_tick;
            c.phase = sim_phase;
            c.kind = SemanticEventKind::ImpactDamage;
            c.a = impl_->bodies[static_cast<std::size_t>(imp.user_a)].object_id;
            c.b = impl_->bodies[static_cast<std::size_t>(imp.user_b)].object_id;
            c.contact = world_pos_from_mm(imp.contact_mm);
            c.impulse_mNs = imp.impulse_mNs;
            // Damage magnitude scales linearly above threshold in Q16.16 (1.0 HP per 10,000 mN*s excess).
            const std::int64_t excess =
                std::clamp<std::int64_t>(imp.impulse_mNs - kImpactDamageImpulseMinMNs, 0, 1'000'000'000);
            c.magnitude_q16 = static_cast<std::int32_t>(
                std::min<std::int64_t>(0x7FFFFFFF, (excess * std::int64_t{65536}) / std::int64_t{10000}));
            c.local_ordinal = impl_->next_ordinal++;
            out_commits.push_back(c);
        }
    }

    // Track peak shard kinetic energy for §9.3.2 DebrisTalusBake (< 50 mJ for 60,000 consecutive ticks).
    auto& bi = impl_->physics_system.GetBodyInterface();
    std::int64_t peak_ke_mJ = 0;
    std::size_t dyn_count = 0;
    std::int64_t total_vol_mm3 = 0;
    Vec3Mm sum_pos_mm{};
    ObjectId first_dyn_id{};

    for (const auto& rec : impl_->bodies) {
        if (!rec.dynamic) {
            continue;
        }
        if (dyn_count == 0u) {
            first_dyn_id = rec.object_id;
        }
        ++dyn_count;
        total_vol_mm3 += rec.volume_mm3;
        const JPH::RVec3 p = bi.GetCenterOfMassPosition(rec.body_id);
        sum_pos_mm.x += round_i64(static_cast<double>(p.GetX()) * 1000.0);
        sum_pos_mm.y += round_i64(static_cast<double>(p.GetY()) * 1000.0);
        sum_pos_mm.z += round_i64(static_cast<double>(p.GetZ()) * 1000.0);
        const JPH::Vec3 v = bi.GetLinearVelocity(rec.body_id);
        const double v2 = static_cast<double>(v.LengthSq());
        // KE = 0.5 * m_kg * v^2 J = 0.5 * m_g * v^2 mJ.
        const std::int64_t ke_mJ = round_i64(0.5 * static_cast<double>(rec.mass_g) * v2);
        peak_ke_mJ = std::max<std::int64_t>(peak_ke_mJ, ke_mJ);
    }

    impl_->last_peak_ke_mJ = peak_ke_mJ;
    if (dyn_count > 0u && peak_ke_mJ < kTalusSettleEnergyMaxMJ) {
        impl_->settled_ticks += dt_ticks;
        if (!impl_->talus_baked_emitted && impl_->settled_ticks >= kTalusSettleTicksMin) {
            impl_->talus_baked_emitted = true;
            const Vec3Mm avg_pos{sum_pos_mm.x / static_cast<std::int64_t>(dyn_count),
                                 sum_pos_mm.y / static_cast<std::int64_t>(dyn_count),
                                 sum_pos_mm.z / static_cast<std::int64_t>(dyn_count)};
            PhysicsSemanticCommit bake{};
            bake.tick = now_tick;
            bake.phase = sim_phase;
            bake.kind = SemanticEventKind::DebrisTalusBake;
            bake.a = first_dyn_id;
            bake.b = first_dyn_id;
            bake.contact = world_pos_from_mm(avg_pos);
            bake.impulse_mNs = 0;
            // Store total settled shard volume in mL (1 mL = 1,000 mm^3).
            bake.magnitude_q16 =
                static_cast<std::int32_t>(std::min<std::int64_t>(0x7FFFFFFF, total_vol_mm3 / std::int64_t{1000}));
            bake.local_ordinal = impl_->next_ordinal++;
            out_commits.push_back(bake);
        }
    } else {
        impl_->settled_ticks = 0;
    }

    sort_physics_semantic_commits(out_commits);
}

std::vector<JoltShardState> JoltDebrisWorld::snapshot_shards() const {
    const ScopedDeterministicFp fp_guard;
    std::vector<JoltShardState> out;
    const auto& bi = impl_->physics_system.GetBodyInterface();
    for (const auto& rec : impl_->bodies) {
        if (!rec.dynamic) {
            continue;
        }
        const JPH::RVec3 p = bi.GetCenterOfMassPosition(rec.body_id);
        const JPH::Vec3 v = bi.GetLinearVelocity(rec.body_id);
        const double v2 = static_cast<double>(v.LengthSq());
        JoltShardState st{};
        st.object_id = rec.object_id;
        st.pos_mm =
            Vec3Mm{round_i64(static_cast<double>(p.GetX()) * 1000.0), round_i64(static_cast<double>(p.GetY()) * 1000.0),
                   round_i64(static_cast<double>(p.GetZ()) * 1000.0)};
        st.vel_mm_s =
            Vec3Mm{round_i64(static_cast<double>(v.GetX()) * 1000.0), round_i64(static_cast<double>(v.GetY()) * 1000.0),
                   round_i64(static_cast<double>(v.GetZ()) * 1000.0)};
        st.mass_g = rec.mass_g;
        st.volume_mm3 = rec.volume_mm3;
        st.kinetic_energy_mJ = round_i64(0.5 * static_cast<double>(rec.mass_g) * v2);
        st.sleeping = !bi.IsActive(rec.body_id);
        out.push_back(st);
    }
    return out;
}

std::int64_t JoltDebrisWorld::peak_kinetic_energy_mJ() const noexcept {
    return impl_->last_peak_ke_mJ;
}
std::int64_t JoltDebrisWorld::settled_ticks() const noexcept {
    return impl_->settled_ticks;
}
bool JoltDebrisWorld::ready_for_talus_bake() const noexcept {
    return impl_->settled_ticks >= kTalusSettleTicksMin;
}

std::size_t JoltDebrisWorld::dynamic_shard_count() const noexcept {
    std::size_t count = 0;
    for (const auto& rec : impl_->bodies) {
        if (rec.dynamic) {
            ++count;
        }
    }
    return count;
}

Blake3Hash JoltDebrisWorld::compute_state_hash() const {
    const auto shards = snapshot_shards();
    std::vector<std::uint8_t> buf;
    buf.reserve(16u + shards.size() * 64u);
    auto push_i64 = [&](std::int64_t v) {
        const auto u = static_cast<std::uint64_t>(v);
        for (int s = 0; s < 64; s += 8) {
            buf.push_back(static_cast<std::uint8_t>((u >> s) & 0xFFu));
        }
    };
    push_i64(static_cast<std::int64_t>(shards.size()));
    push_i64(impl_->settled_ticks);
    for (const auto& st : shards) {
        push_i64(static_cast<std::int64_t>(st.object_id.hi));
        push_i64(static_cast<std::int64_t>(st.object_id.lo));
        push_i64(st.pos_mm.x);
        push_i64(st.pos_mm.y);
        push_i64(st.pos_mm.z);
        push_i64(st.vel_mm_s.x);
        push_i64(st.vel_mm_s.y);
        push_i64(st.vel_mm_s.z);
        push_i64(st.mass_g);
        push_i64(st.kinetic_energy_mJ);
    }
    return blake3_hash(buf);
}

} // namespace islwe::physics
