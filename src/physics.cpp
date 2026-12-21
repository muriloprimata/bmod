#include "physics.h"

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>

using namespace JPH;
namespace bmod {

using namespace JPH;
#include <cmath>

using namespace JPH;

namespace {
namespace Layers {
    static constexpr ObjectLayer NON_MOVING = 0;
    static constexpr ObjectLayer MOVING = 1;
    static constexpr ObjectLayer NUM_LAYERS = 2;
}
namespace BPLayers {
    static constexpr BroadPhaseLayer NON_MOVING(0);
    static constexpr BroadPhaseLayer MOVING(1);
    static constexpr uint NUM_LAYERS(2);
}
class BPLayerInterfaceImpl final : public BroadPhaseLayerInterface {
public:
    uint GetNumBroadPhaseLayers() const override { return BPLayers::NUM_LAYERS; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer inLayer) const override {
        return inLayer == Layers::MOVING ? BPLayers::MOVING : BPLayers::NON_MOVING;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(BroadPhaseLayer) const override { return "layer"; }
#endif
};
class ObjectVsBroadPhaseLayerFilterImpl final : public ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(ObjectLayer inLayer1, BroadPhaseLayer inLayer2) const override {
        return inLayer1 == Layers::MOVING;
    }
};
class ObjectLayerPairFilterImpl final : public ObjectLayerPairFilter {
public:
    bool ShouldCollide(ObjectLayer inObject1, ObjectLayer inObject2) const override {
        return (inObject1 == Layers::MOVING && inObject2 == Layers::MOVING) || (inObject1 == Layers::MOVING && inObject2 == Layers::NON_MOVING) || (inObject1 == Layers::NON_MOVING && inObject2 == Layers::MOVING);
    }
};
static BPLayerInterfaceImpl g_bp;
static ObjectVsBroadPhaseLayerFilterImpl g_objVsBp;
static ObjectLayerPairFilterImpl g_objPair;
}  // namespace

class EmptyContactListener final : public CharacterContactListener {
public:
    void OnAdjustBodyVelocity(const CharacterVirtual*, const Body&, Vec3&, Vec3&) override {}
};


class AllBroadPhaseFilter final : public BroadPhaseLayerFilter {
public:
    bool ShouldCollide(BroadPhaseLayer) const override { return true; }
};
static AllBroadPhaseFilter g_allBpFilter;

class AllObjectLayerFilter final : public ObjectLayerFilter {
public:
    bool ShouldCollide(ObjectLayer) const override { return true; }
};
static AllObjectLayerFilter g_allObjFilter;

struct Physics::Impl {
    TempAllocatorImpl* temp = nullptr;
    JobSystemSingleThreaded* jobs = nullptr;
    PhysicsSystem system;
    BodyInterface* bi = nullptr;
    Ref<CharacterVirtual> character;
    Ref<Shape> char_shape;
};

bool Physics::init(std::string& err) {
    RegisterDefaultAllocator();
    Factory::sInstance = new Factory();
    RegisterTypes();
    m_impl = new Impl();
    m_impl->temp = new TempAllocatorImpl(10 * 1024 * 1024);
    // m_impl->jobs = new JobSystemSingleThreaded(cMaxPhysicsJobs);
    m_impl->system.Init(2048, 0, 2048, 2048, g_bp, g_objVsBp, g_objPair);
    m_impl->bi = &m_impl->system.GetBodyInterface();
    err.clear();
    return true;
}

void Physics::step(float dt) {
    if (!m_impl) return;
    if (dt > 0.05f) dt = 0.05f;
    m_impl->system.Update(dt, 1, m_impl->temp, nullptr);
    for (auto& b : m_boxes) {
        BodyID id(b.id);
        RVec3 p = m_impl->bi->GetPosition(id);
        Quat q = m_impl->bi->GetRotation(id);
        b.pos[0] = (float)p.GetX(); b.pos[1] = (float)p.GetY(); b.pos[2] = (float)p.GetZ();
        b.quat[0] = q.GetX(); b.quat[1] = q.GetY(); b.quat[2] = q.GetZ(); b.quat[3] = q.GetW();
    }
}

void Physics::create_ground(float ground_y) {
    if (!m_impl) return;
    BodyCreationSettings bcs(
        new BoxShape(Vec3(200.0f, 0.5f, 200.0f)),
        RVec3(0, ground_y - 0.5f, 0),
        Quat::sIdentity(),
        EMotionType::Static,
        Layers::NON_MOVING);
    m_impl->bi->CreateAndAddBody(bcs, EActivation::DontActivate);
}

void Physics::spawn_boxes(int count, float cx, float cz, float ground_y) {
    if (!m_impl) return;
    for (int i = 0; i < count; i++) {
        float ox = ((i * 37) % 17 - 8) * 0.7f;
        float oz = ((i * 53) % 19 - 9) * 0.7f;
        float oy = 2.0f + (i % 5) * 0.8f;
        BodyCreationSettings bcs(
            new BoxShape(Vec3(0.3f, 0.3f, 0.3f)),
            RVec3(cx + ox, ground_y + oy, cz + oz),
            Quat::sIdentity(),
            EMotionType::Dynamic,
            Layers::MOVING);
        bcs.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia;
        bcs.mMassPropertiesOverride.mMass = 5.0f;
        BodyID id = m_impl->bi->CreateAndAddBody(bcs, EActivation::Activate);
        BoxBody b;
        b.id = id.GetIndexAndSequenceNumber();
        m_boxes.push_back(b);
    }
}

void Physics::create_player(float x, float y, float z) {
    if (!m_impl) return;
    float half_h = 0.6f, radius = 0.3f;
    m_impl->char_shape = new CapsuleShape(half_h, radius);
    Ref<CharacterVirtualSettings> settings = new CharacterVirtualSettings();
    settings->mMaxSlopeAngle = 0.785398f;
    settings->mShape = m_impl->char_shape;
    settings->mSupportingVolume = Plane(Vec3::sAxisY(), -radius);
    settings->mMass = 80.0f;
    settings->mMaxStrength = 500.0f;
    m_impl->character = new CharacterVirtual(settings, RVec3(x, y, z), Quat::sIdentity(), 0, &m_impl->system);
    m_player.pos[0] = x; m_player.pos[1] = y; m_player.pos[2] = z;
}

void Physics::move_player(float dt, const float* wish_dir, bool jump) {
    if (!m_impl || !m_impl->character) return;
    CharacterVirtual* ch = m_impl->character;
    Vec3 v = ch->GetLinearVelocity();
    Vec3 wish(wish_dir[0], 0, wish_dir[2]);
    float speed = 5.0f;
    if (wish.LengthSq() > 0.0001f) {
        wish = wish.Normalized() * speed;
        v.SetX(wish.GetX()); v.SetZ(wish.GetZ());
    }
    else { v.SetX(0); v.SetZ(0); }
    if (jump && m_player.on_ground) v.SetY(5.0f);
    ch->SetLinearVelocity(v);

    
    CharacterVirtual::ExtendedUpdateSettings ext;
    ext.mStickToFloorStepDown = Vec3(0, -0.5f, 0);
    ext.mWalkStairsStepUp = Vec3(0, 0.3f, 0);
    ch->ExtendedUpdate(dt, Vec3(0, -9.81f, 0), ext, g_allBpFilter, g_allObjFilter, BodyFilter(), ShapeFilter(), *m_impl->temp);

    RVec3 p = ch->GetPosition();
    m_player.pos[0] = (float)p.GetX(); m_player.pos[1] = (float)p.GetY(); m_player.pos[2] = (float)p.GetZ();
    Vec3 cv = ch->GetLinearVelocity();
    m_player.vel[0] = cv.GetX(); m_player.vel[1] = cv.GetY(); m_player.vel[2] = cv.GetZ();
    m_player.on_ground = ch->GetGroundState() == CharacterVirtual::EGroundState::OnGround;
}

void Physics::create_mesh(const float* positions, int vertex_count, const uint32_t* indices, int index_count) {
    if (!m_impl) return;
    VertexList verts;
    verts.reserve(vertex_count);
    for (int i = 0; i < vertex_count; i++) {
        verts.push_back(Vec3(positions[i*3], positions[i*3+1], positions[i*3+2]));
    }
    IndexedTriangleList tris;
    tris.reserve(index_count / 3);
    for (int i = 0; i < index_count; i += 3) {
        tris.push_back(IndexedTriangle(indices[i], indices[i+1], indices[i+2]));
    }
    MeshShapeSettings settings(verts, tris);
    settings.mPerTriangleUserData = false;
    ShapeResult result = settings.Create();
    if (result.IsValid()) {
        BodyCreationSettings bcs(result.Get(), RVec3(0, 0, 0), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
        m_impl->bi->CreateAndAddBody(bcs, EActivation::DontActivate);
    }
}

void Physics::create_mesh(const float* positions, int vertex_count, const uint32_t* indices, int index_count) {
    if (!m_impl) return;
    VertexList verts;
    verts.reserve(vertex_count);
    for (int i = 0; i < vertex_count; i++) {
        verts.push_back(Vec3(positions[i*3], positions[i*3+1], positions[i*3+2]));
    }
    IndexedTriangleList tris;
    tris.reserve(index_count / 3);
    for (int i = 0; i < index_count; i += 3) {
        tris.push_back(IndexedTriangle(indices[i], indices[i+1], indices[i+2]));
    }
    MeshShapeSettings settings(verts, tris);
    settings.mPerTriangleUserData = false;
    ShapeResult result = settings.Create();
    if (result.IsValid()) {
        BodyCreationSettings bcs(result.Get(), RVec3(0, 0, 0), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
        m_impl->bi->CreateAndAddBody(bcs, EActivation::DontActivate);
    }
}

bool Physics::crowbar_hit(const float* origin, const float* dir, float max_dist, float impulse) {
    if (!m_impl) return false;
    RRayCast ray(RVec3(origin[0], origin[1], origin[2]), Vec3(dir[0], dir[1], dir[2]) * max_dist);
    RayCastResult hit;
    if (!m_impl->system.GetNarrowPhaseQuery().CastRay(ray, hit)) return false;
    BodyID id = hit.mBodyID;
    Vec3 imp(dir[0] * impulse, dir[1] * impulse + 1.0f, dir[2] * impulse);
    if (m_impl->bi->GetMotionType(id) == EMotionType::Dynamic) m_impl->bi->AddImpulse(id, imp);
    return true;
}
}  // namespace bmod
