#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace bmod {

struct BoxBody {
    uint32_t id = 0;
    float half[3] = {0.3f, 0.3f, 0.3f};
    float pos[3] = {0, 0, 0};
    float quat[4] = {0, 0, 0, 1}; // x,y,z,w
};

struct CharacterState {
    float pos[3] = {0, 2.0f, 0};
    float vel[3] = {0, 0, 0};
    bool on_ground = false;
};

class Physics {
public:
    bool init(std::string& err);
    void step(float dt);

    // chão (box gigante) na altura ground_y
    void create_ground(float ground_y);
    void create_mesh(const float* positions, int vertex_count, const uint32_t* indices, int index_count);

    // caixas dinâmicas espalhadas
    void spawn_boxes(int count, float center_x, float center_z, float ground_y);
    const std::vector<BoxBody>& boxes() const { return m_boxes; }

    // player (CharacterVirtual)
    void create_player(float x, float y, float z);
    void move_player(float dt, const float* wish_dir, bool jump);
    const CharacterState& player() const { return m_player; }
    CharacterState& player_mut() { return m_player; }

    // crowbar: raycast curto e impulso no que acertar
    bool crowbar_hit(const float* origin, const float* dir, float max_dist, float impulse);

private:
    struct Impl;
    Impl* m_impl = nullptr;
    std::vector<BoxBody> m_boxes;
    CharacterState m_player;
};

}  // namespace bmod
